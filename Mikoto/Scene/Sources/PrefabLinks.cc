//    Copyright 2026 ケイト
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <map>
#include <string_view>
#include <utility>

#include <ankerl/unordered_dense.h>

#include <glm/glm.hpp>

#include <nlohmann/json.hpp>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Filesystem/SavedPath.hh>

#include <Logging/Logger.hh>

#include <Material/Utility.hh>

#include <Scene/ActorMaterialFiles.hh>
#include <Scene/Component.hh>
#include <Scene/PrefabLinks.hh>
#include <Scene/SerializationHelpers.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    using namespace mikoto::core;

    using IdMap = ActorIds;
    using Json = nlohmann::json;

    // Keys of records.
    static constexpr cstr kLinkKey{ "Prefab" };
    static constexpr cstr kInstanceKey{ "PrefabInstanceComponent" };
    static constexpr cstr kChildrenKey{ "Children" };
    static constexpr cstr kParentKey{ "PrefabParent" };
    static constexpr cstr kMaterialsKey{ "Materials" };
    static constexpr cstr kMaterialKey{ "MaterialComponent" };
    static constexpr cstr kMaterialNumberKey{ "Reference" };
    static constexpr cstr kTagKey{ "TagComponent" };
    static constexpr cstr kTransformKey{ "TransformComponent" };
    static constexpr cstr kMatrixKey{ "Local Transform" };
    static constexpr cstr kFieldsKey{ "Fields" };
    static constexpr cstr kListIdKey{ "Id" }; // of a behaviour

    // The root in a list of changes, whatever its id in the file is.
    static constexpr u64 kRoot{ 0 };

    // Ids are random numbers, so any as large that equals one of them means that actor. Smaller ones are looked at by key.
    static constexpr u64 kSmallestRandomID{ 65'536 };

    // Numbers that went through a file and back.
    static constexpr double kRelativeTolerance{ 1e-5 };
    static constexpr double kAbsoluteTolerance{ 1e-6 };
    static constexpr float kMatrixTolerance{ 1e-4f };

    // ---------------------------------------------------------------- Small things

    auto MakePrefabActorID( const u64 root, const u64 fileID ) -> u64 {
        // https://prng.di.unimi.it/splitmix64.c
        auto mixed{ root * 0x9E3779B97F4A7C15ull + fileID };
        mixed = ( mixed ^ ( mixed >> 30u ) ) * 0xBF58476D1CE4E5B9ull;
        mixed = ( mixed ^ ( mixed >> 27u ) ) * 0x94D049BB133111EBull;
        mixed ^= mixed >> 31u;

        // As wide as the ids of all actors ( math::random::Guid ).
        const auto id{ static_cast<u32>( mixed ) };
        return id != 0 ? id : 1;
    }

    MKT_NODISCARD static auto GetID( const yaml::Node &record ) -> u64 {
        return record["ID"].as<u64>( 0 );
    }

    MKT_NODISCARD static auto HasItems( const yaml::Node &node ) -> bool {
        return node && node.IsSequence() && node.size() > 0;
    }

    template<typename Visit>
    static auto ForEachChild( const yaml::Node &record, Visit &&visit ) -> void {
        if ( const auto children{ record[kChildrenKey] }; HasItems( children ) ) {
            for ( const auto &child: children ) {
                visit( yaml::Node{ child } );
            }
        }
    }

    // Calls visit( record, parent's id ) for an actor and all below it.
    template<typename Visit>
    static auto ForEachRecord( const yaml::Node &record, const u64 parent, Visit &&visit ) -> void {
        visit( yaml::Node{ record }, parent );
        ForEachChild( record, [&]( const yaml::Node &child ) { ForEachRecord( child, GetID( record ), visit ); } );
    }

    MKT_NODISCARD static auto IsComponentKey( const std::string_view key ) -> bool {
        return key != "ID" && key != "Type" && key != kChildrenKey && key != kParentKey && key != kLinkKey;
    }

    MKT_NODISCARD static auto FindId( const IdMap &ids, const u64 id ) -> u64 {
        const auto found{ ids.find( id ) };
        return found == ids.end() ? id : found->second;
    }

    MKT_NODISCARD static auto Normalize( const std::string_view path ) -> std::string {
        const auto text{ std::filesystem::u8path( path.begin(), path.end() ).lexically_normal().generic_u8string() };
        return { text.begin(), text.end() };
    }

    // ---------------------------------------------------------------- References to actors

    // What is a number of something else.
    MKT_NODISCARD static auto IsIdentity( const std::string_view key ) -> bool {
        return key == "ID" || key == "AnimatorID" || key == kListIdKey;
    }

    MKT_NODISCARD static auto IsReference( const std::string_view key ) -> bool {
        return key.ends_with( "EntityID" ) || key.ends_with( "ActorID" ) || key == "ColliderEntities" || key == "Members" ||
               key == "Output" || key == "Mixer" || key == "Actor";
    }

    static auto MapFields( Json &value, const std::function<u64( u64 )> &find, bool &hasChanged ) -> void {
        if ( value.is_number_unsigned() ) {
            const auto id{ value.get<u64>() };

            if ( const auto mapped{ id >= kSmallestRandomID ? find( id ) : id }; mapped != id && mapped != 0 ) {
                value = mapped;
                hasChanged = true;
            }
        }
        else if ( value.is_structured() ) {
            for ( auto &item: value ) {
                MapFields( item, find, hasChanged );
            }
        }
    }

    auto MapFieldReferences( const std::string_view fields, const std::function<u64( u64 )> &find ) -> eastl::optional<std::string> {
        // Most have no number that long.
        usize digits{};
        const bool canHaveIds{ std::any_of( fields.begin(), fields.end(), [&digits]( const char letter ) {
            digits = letter >= '0' && letter <= '9' ? digits + 1 : 0;
            return digits >= 5;
        } ) };

        if ( !canHaveIds ) {
            return {};
        }

        auto values = Json::parse( fields, nullptr, false );
        bool hasChanged{};

        if ( values.is_structured() ) {
            MapFields( values, find, hasChanged );
        }

        return hasChanged ? eastl::optional<std::string>{ values.dump() } : eastl::nullopt;
    }

    static auto MapReferences( yaml::Node node, const IdMap &ids, const std::string_view key = {} ) -> void {
        if ( node.IsScalar() ) {
            if ( key == kFieldsKey ) {
                if ( const auto mapped{ MapFieldReferences( node.Scalar(), [&ids]( const u64 id ) { return FindId( ids, id ); } ) } ) {
                    node = *mapped;
                }
            }
            else if ( const auto id{ node.as<u64>( 0 ) }; id != 0 && !IsIdentity( key ) && ( id >= kSmallestRandomID || IsReference( key ) ) ) {
                if ( const auto found{ ids.find( id ) }; found != ids.end() ) {
                    node = found->second;
                }
            }
        }
        else if ( node.IsSequence() ) {
            for ( const auto &item: node ) {
                MapReferences( yaml::Node{ item }, ids, key );
            }
        }
        else if ( node.IsMap() ) {
            for ( const auto &entry: node ) {
                // Each actor is asked for by itself.
                if ( entry.first.Scalar() != kChildrenKey ) {
                    MapReferences( entry.second, ids, entry.first.Scalar() );
                }
            }
        }
    }

    // ---------------------------------------------------------------- Materials

    auto GetMaterialFiles( const yaml::Node &document, const filesystem::Path &file ) -> std::vector<std::string> {
        std::vector<std::string> files{};

        if ( const auto materials{ document[kMaterialsKey] }; HasItems( materials ) ) {
            const auto directory{ std::filesystem::absolute( file.GetPathTyped<std::filesystem::path>() ).parent_path() };

            for ( const auto &material: materials ) {
                const auto path{ filesystem::ResolveSavedPath( material["MaterialPath"].as<std::string>( "" ), directory ).lexically_normal().generic_u8string() };
                files.emplace_back( path.begin(), path.end() );
            }
        }

        return files;
    }

    auto GetMaterialFiles( const ActorArchive &archive, const filesystem::Path &owner ) -> std::vector<std::string> {
        auto files{ GetMaterialFiles( archive.mDocument, owner ) };
        const auto materials{ archive.mDocument[kMaterialsKey] };

        for ( usize index{}; index < files.size(); ++index ) {
            const auto text{ materials[index]["MaterialPath"].as<std::string>( "" ) };

            if ( !text.starts_with( ActorMaterialFiles::kRetainedPrefix ) ) {
                continue;
            }

            const auto place{ std::stoull( text.substr( ActorMaterialFiles::kRetainedPrefix.size() ) ) };

            if ( place < archive.mMaterials.size() && archive.mMaterials[place] ) {
                files[index] = Normalize( material::GetMaterialSavePath( *archive.mMaterials[place], owner ).ToAbsolute().GetC_Str() );
            }
        }

        return files;
    }

    // The numbers of a record's material, or of what differs in it.
    static auto MapMaterial( yaml::Node components, const std::function<u32( u32 )> &find ) -> void {
        const yaml::Node &view{ components };

        if ( const auto material{ view[kMaterialKey] }; material && material.IsMap() && material[kMaterialNumberKey] ) {
            components[kMaterialKey][kMaterialNumberKey] = find( material[kMaterialNumberKey].as<u32>( 0 ) );
        }
    }

    // ---------------------------------------------------------------- Comparing

    // Two values of the same component. What belongs to the prefab is in the ids and materials of its file.
    struct Comparison {
        const IdMap &mIds;
        const std::vector<std::string> &mPrefabMaterials;
        const std::vector<std::string> &mMaterials;
    };

    // One thing that is different.
    struct Difference {
        std::vector<std::string> mPath{};
        yaml::Node mValue{};
        yaml::Node mPrefabValue{};
        bool mIsRemoved{};
    };

    using Differences = std::vector<Difference>;

    MKT_NODISCARD static auto ReadNumber( const std::string &text, double &value ) -> bool {
        if ( text.empty() || !( ( text.front() >= '0' && text.front() <= '9' ) || text.front() == '-' || text.front() == '.' ) ) {
            return false;
        }

        char *end{};
        value = std::strtod( text.c_str(), &end );
        return end == text.c_str() + text.size() && std::isfinite( value );
    }

    MKT_NODISCARD static auto IsSameNumber( const double left, const double right ) -> bool {
        return std::abs( left - right ) <= std::max( kAbsoluteTolerance, kRelativeTolerance * std::max( std::abs( left ), std::abs( right ) ) );
    }

    MKT_NODISCARD static auto IsSameScalar( const Comparison &comparison, const std::string_view key, const yaml::Node &prefab, const yaml::Node &value ) -> bool {
        const auto &left{ prefab.Scalar() };
        const auto &right{ value.Scalar() };

        if ( key == kMaterialNumberKey ) {
            const auto first{ prefab.as<usize>( 0 ) };
            const auto second{ value.as<usize>( 0 ) };
            return first < comparison.mPrefabMaterials.size() && second < comparison.mMaterials.size() && comparison.mPrefabMaterials[first] == comparison.mMaterials[second];
        }

        if ( left == right ) {
            return true;
        }

        if ( World::IsAssetPathKey( { key.data(), key.size() } ) ) {
            return Normalize( left ) == Normalize( right );
        }

        double first{};
        double second{};

        if ( !ReadNumber( left, first ) || !ReadNumber( right, second ) ) {
            return false;
        }

        const auto isWhole{ []( const std::string &text ) { return text.find_first_of( ".eE" ) == std::string::npos; } };

        if ( isWhole( left ) && isWhole( right ) ) {
            const auto id{ prefab.as<u64>( 0 ) };
            return id != 0 && FindId( comparison.mIds, id ) == value.as<u64>( 0 );
        }

        return IsSameNumber( first, second );
    }

    static auto Compare( const Comparison &comparison, const std::vector<std::string> &path, const yaml::Node &prefab, const yaml::Node &value, Differences &differences ) -> void;

    MKT_NODISCARD static auto Extend( std::vector<std::string> path, std::string key ) -> std::vector<std::string> {
        path.push_back( std::move( key ) );
        return path;
    }

    // A behaviour's fields, which are JSON in one text.
    static auto CompareFields( const Comparison &comparison, const std::vector<std::string> &path, const yaml::Node &prefab, const yaml::Node &value, Differences &differences ) -> void {
        const auto mapped{ MapFieldReferences( prefab.Scalar(), [&comparison]( const u64 id ) { return FindId( comparison.mIds, id ); } ) };
        const auto before = Json::parse( mapped ? *mapped : prefab.Scalar(), nullptr, false );
        const auto after = Json::parse( value.Scalar(), nullptr, false );

        if ( !before.is_object() || !after.is_object() ) {
            if ( before != after ) {
                differences.push_back( { .mPath = path, .mValue = value, .mPrefabValue = prefab } );
            }

            return;
        }

        for ( const auto &[name, field]: after.items() ) {
            const auto found{ before.find( name ) };

            if ( found == before.end() || *found != field ) {
                differences.push_back( {
                    .mPath = Extend( path, name ),
                    .mValue = yaml::Node{ field.dump() },
                    .mPrefabValue = found == before.end() ? yaml::Node{} : yaml::Node{ found->dump() },
                } );
            }
        }

        for ( const auto &[name, field]: before.items() ) {
            if ( !after.contains( name ) ) {
                differences.push_back( { .mPath = Extend( path, name ), .mPrefabValue = yaml::Node{ field.dump() }, .mIsRemoved = true } );
            }
        }
    }

    // Lists of values are one value. Lists of things, such as behaviours, are compared thing by thing.
    static auto CompareLists( const Comparison &comparison, const std::vector<std::string> &path, const yaml::Node &prefab, const yaml::Node &value, Differences &differences ) -> void {
        const auto isMap{ []( const yaml::Node &item ) { return item.IsMap(); } };
        const auto hasId{ []( const yaml::Node &item ) { return item.IsMap() && item[kListIdKey]; } };
        const std::vector<yaml::Node> before( prefab.begin(), prefab.end() );
        const std::vector<yaml::Node> after( value.begin(), value.end() );
        const bool haveIds{ std::all_of( before.begin(), before.end(), hasId ) && std::all_of( after.begin(), after.end(), hasId ) };
        const bool areMaps{ std::all_of( before.begin(), before.end(), isMap ) && std::all_of( after.begin(), after.end(), isMap ) };

        if ( !before.empty() && haveIds ) {
            const auto find{ []( const std::vector<yaml::Node> &items, const std::string &id ) {
                return std::find_if( items.begin(), items.end(), [&id]( const yaml::Node &item ) { return item[kListIdKey].Scalar() == id; } );
            } };

            for ( const auto &item: after ) {
                const auto &id{ item[kListIdKey].Scalar() };

                if ( const auto found{ find( before, id ) }; found != before.end() ) {
                    Compare( comparison, Extend( path, id ), *found, item, differences );
                }
                else {
                    differences.push_back( { .mPath = Extend( path, id ), .mValue = item } );
                }
            }

            for ( const auto &item: before ) {
                if ( find( after, item[kListIdKey].Scalar() ) == after.end() ) {
                    differences.push_back( { .mPath = Extend( path, item[kListIdKey].Scalar() ), .mPrefabValue = item, .mIsRemoved = true } );
                }
            }

            return;
        }

        if ( before.size() == after.size() && !before.empty() && areMaps ) {
            for ( usize index{}; index < before.size(); ++index ) {
                Compare( comparison, Extend( path, std::to_string( index ) ), before[index], after[index], differences );
            }

            return;
        }

        Differences inside{};
        bool isSame{ before.size() == after.size() };

        for ( usize index{}; index < before.size() && isSame; ++index ) {
            // The values of a list are called like the list.
            Compare( comparison, path, before[index], after[index], inside );
            isSame = inside.empty();
        }

        if ( !isSame ) {
            differences.push_back( { .mPath = path, .mValue = value, .mPrefabValue = prefab } );
        }
    }

    static auto Compare( const Comparison &comparison, const std::vector<std::string> &path, const yaml::Node &prefab, const yaml::Node &value, Differences &differences ) -> void {
        const auto &key{ path.back() };

        if ( prefab.IsMap() && value.IsMap() ) {
            for ( const auto &entry: value ) {
                const auto &name{ entry.first.Scalar() };
                const auto before{ prefab[name] };
                const auto inside{ Extend( path, name ) };

                // An animator of its own, for each time the prefab is placed.
                if ( path.size() == 1 && ( name == "AnimatorID" || ( name == "ID" && key == "AnimatorComponent" ) ) && before ) {
                    continue;
                }

                if ( before ) {
                    Compare( comparison, inside, before, entry.second, differences );
                }
                else {
                    differences.push_back( { .mPath = inside, .mValue = entry.second } );
                }
            }

            for ( const auto &entry: prefab ) {
                if ( !value[entry.first.Scalar()] ) {
                    differences.push_back( { .mPath = Extend( path, entry.first.Scalar() ), .mPrefabValue = entry.second, .mIsRemoved = true } );
                }
            }
        }
        else if ( prefab.IsSequence() && value.IsSequence() ) {
            CompareLists( comparison, path, prefab, value, differences );
        }
        else if ( prefab.IsScalar() && value.IsScalar() && key == kFieldsKey ) {
            CompareFields( comparison, path, prefab, value, differences );
        }
        else if ( !( prefab.IsNull() && value.IsNull() ) && !( prefab.IsScalar() && value.IsScalar() && IsSameScalar( comparison, key, prefab, value ) ) ) {
            differences.push_back( { .mPath = path, .mValue = value, .mPrefabValue = prefab } );
        }
    }

    // ---- Transforms

    struct Pose {
        double3 mPosition{};
        float3 mRotation{};
        float3 mScale{ 1.0f };
        bool mIsSheared{}; /**< position, rotation and scale aren't all of it */
    };

    MKT_NODISCARD static auto IsSameMatrix( const float4x4 &left, const float4x4 &right ) -> bool {
        for ( int column{}; column < 4; ++column ) {
            const auto size{ std::max( 1.0f, glm::length( left[column] ) ) };

            if ( glm::length( left[column] - right[column] ) > kMatrixTolerance * size ) {
                return false;
            }
        }

        return true;
    }

    MKT_NODISCARD static auto MakeTransform( const Pose &pose ) -> TransformComponent {
        TransformComponent transform{};
        transform.SetTranslation( pose.mPosition );
        transform.SetRotation( pose.mRotation );
        transform.SetScale( pose.mScale );
        return transform;
    }

    MKT_NODISCARD static auto ReadPose( const yaml::Node &transform ) -> Pose {
        Pose pose{
            .mPosition = transform["Position"].as<double3>( double3{ 0.0 } ),
            .mRotation = transform["Rotation"].as<float3>( float3{ 0.0f } ),
            .mScale = transform["Scale"].as<float3>( float3{ 1.0f } ),
        };

        if ( const auto matrix{ transform[kMatrixKey] } ) {
            pose.mIsSheared = !IsSameMatrix( matrix.as<float4x4>(), MakeTransform( pose ).GetTransform() );
        }

        return pose;
    }

    // The root's own place is no difference: every one has another.
    static auto CompareTransforms( const yaml::Node &prefab, const yaml::Node &value, Differences &differences ) -> void {
        const auto before{ ReadPose( prefab ) };
        const auto after{ ReadPose( value ) };
        const auto add{ [&]( const cstr name ) {
            differences.push_back( { .mPath = { kTransformKey, name }, .mValue = value[name], .mPrefabValue = prefab[name] } );
        } };

        if ( before.mIsSheared || after.mIsSheared ) {
            if ( before.mIsSheared != after.mIsSheared || !IsSameMatrix( prefab[kMatrixKey].as<float4x4>( float4x4{ 1.0f } ), value[kMatrixKey].as<float4x4>( float4x4{ 1.0f } ) ) ) {
                for ( const auto *name: { "Position", "Rotation", "Scale", kMatrixKey } ) {
                    add( name );
                }
            }
        }
        else {
            const auto isSame{ []( const auto &left, const auto &right ) {
                return IsSameNumber( left.x, right.x ) && IsSameNumber( left.y, right.y ) && IsSameNumber( left.z, right.z );
            } };

            if ( !isSame( before.mPosition, after.mPosition ) ) {
                add( "Position" );
            }

            // Many angles are the same rotation.
            if ( !isSame( before.mRotation, after.mRotation ) && !IsSameMatrix( MakeTransform( { .mRotation = before.mRotation } ).GetTransform(), MakeTransform( { .mRotation = after.mRotation } ).GetTransform() ) ) {
                add( "Rotation" );
            }

            if ( !isSame( before.mScale, after.mScale ) ) {
                add( "Scale" );
            }
        }

        if ( value["Uniform Scale"].as<bool>( false ) != prefab["Uniform Scale"].as<bool>( false ) ) {
            add( "Uniform Scale" );
        }
    }

    // ---------------------------------------------------------------- What differs in an actor

    struct ActorDifferences {
        Differences mValues{};
        std::vector<std::pair<std::string, yaml::Node>> mAdded{};
        std::vector<std::pair<std::string, yaml::Node>> mRemoved{};
    };

    MKT_NODISCARD static auto CompareActors( const Comparison &comparison, const yaml::Node &prefab, const yaml::Node &record, const bool isRoot ) -> ActorDifferences {
        ActorDifferences result{};

        // A prefab that was made from another one remembers that in its file, not here.
        const auto isCompared{ [isRoot]( const std::string &key ) { return IsComponentKey( key ) && !( isRoot && key == kInstanceKey ); } };

        for ( const auto &entry: record ) {
            const auto &key{ entry.first.Scalar() };

            if ( !isCompared( key ) ) {
                continue;
            }

            if ( const auto before{ prefab[key] }; !before ) {
                result.mAdded.emplace_back( key, entry.second );
            }
            else if ( key == kTransformKey ) {
                CompareTransforms( before, entry.second, result.mValues );
            }
            else {
                Compare( comparison, { key }, before, entry.second, result.mValues );
            }
        }

        for ( const auto &entry: prefab ) {
            if ( const auto &key{ entry.first.Scalar() }; isCompared( key ) && !record[key] ) {
                result.mRemoved.emplace_back( key, entry.second );
            }
        }

        return result;
    }

    // ---------------------------------------------------------------- An actor's record and its prefab

    struct ActorPair {
        yaml::Node mPrefab{};
        yaml::Node mRecord{};
        u64 mFileID{};
        ActorDifferences mDifferences{};
    };

    struct AddedActor {
        yaml::Node mRecord{};
        u64 mParent{}; /**< in the file, or kRoot */
    };

    // Everything that differs between a linked prefab in a world and its file.
    struct InstanceDifferences {
        PrefabFileHandle mPrefab{};
        IdMap mWorldIds{}; /**< by the ids of the file */
        std::vector<ActorPair> mActors{};
        std::vector<AddedActor> mAdded{};
        std::vector<yaml::Node> mRemoved{}; /**< the prefab's records, without those below another one */
    };

    MKT_NODISCARD static auto ReadWorldIds( const yaml::Node &instance ) -> IdMap {
        IdMap ids{};

        for ( const auto &pair: instance["Actors"] ) {
            ids.emplace( pair[0].as<u64>(), pair[1].as<u64>() );
        }

        return ids;
    }

    MKT_NODISCARD static auto CompareWith( const PrefabFileHandle &prefab, const yaml::Node &record, const std::vector<std::string> &materials ) -> InstanceDifferences {
        InstanceDifferences result{ .mPrefab = prefab, .mWorldIds = ReadWorldIds( record[kInstanceKey] ) };
        result.mWorldIds[prefab->mRootID] = GetID( record );

        struct FileActor {
            yaml::Node mRecord{};
            u64 mParent{};
        };

        std::map<u64, FileActor> fileActors{};
        ForEachRecord( prefab->mRoot, 0, [&]( const yaml::Node &actor, const u64 parent ) { fileActors[GetID( actor )] = { .mRecord = actor, .mParent = parent }; } );

        IdMap fileIds{};

        for ( const auto &[file, world]: result.mWorldIds ) {
            if ( world != 0 && fileActors.contains( file ) ) {
                fileIds.emplace( world, file );
            }
        }

        const Comparison comparison{ .mIds = result.mWorldIds, .mPrefabMaterials = prefab->mMaterials, .mMaterials = materials };
        ankerl::unordered_dense::set<u64> present{};

        // An actor that was moved below another one is as good as a new one.
        const auto visit{ [&]( auto &&self, const yaml::Node &actor, const u64 parent ) -> void {
            const bool isRoot{ GetID( actor ) == GetID( record ) };
            const auto found{ fileIds.find( GetID( actor ) ) };

            if ( found == fileIds.end() || ( !isRoot && fileActors[found->second].mParent != parent ) ) {
                result.mAdded.push_back( { .mRecord = actor, .mParent = parent == prefab->mRootID ? kRoot : parent } );
                return;
            }

            const auto &file{ fileActors[found->second].mRecord };
            present.insert( found->second );
            result.mActors.push_back( { .mPrefab = file, .mRecord = actor, .mFileID = found->second, .mDifferences = CompareActors( comparison, file, actor, isRoot ) } );
            ForEachChild( actor, [&]( const yaml::Node &child ) { self( self, child, found->second ); } );
        } };

        visit( visit, record, 0 );

        for ( const auto &[id, actor]: fileActors ) {
            if ( !present.contains( id ) && present.contains( actor.mParent ) ) {
                result.mRemoved.push_back( actor.mRecord );
            }
        }

        return result;
    }

    MKT_NODISCARD static auto IsLinked( const yaml::Node &record ) -> bool {
        const auto instance{ record[kInstanceKey] };
        return instance && instance.IsMap() && instance["Linked"].as<bool>( false );
    }

    // What every placed prefab has for itself.
    MKT_NODISCARD static auto IsOwn( const u64 fileID, const PrefabFile &prefab, const std::vector<std::string> &path ) -> bool {
        return fileID == prefab.mRootID && path.size() == 2 &&
               ( ( path[0] == kTagKey && path[1] == "Name" ) || ( path[0] == kTransformKey && ( path[1] == "Position" || path[1] == "Rotation" ) ) );
    }

    MKT_NODISCARD static auto CompareInstance( const yaml::Node &record, const std::vector<std::string> &materials ) -> InstanceDifferences {
        const auto instance{ record[kInstanceKey] };
        const filesystem::Path path{ instance["PrefabPath"].as<std::string>().c_str() };
        const auto prefab{ PrefabFiles::Get().Find( path, instance["Revision"].as<u32>( 0 ) ) };
        auto differences{ CompareWith( prefab, record, materials ) };

        // A file can say the same in another way than the world does: a direction that isn't a unit vector, or a value that
        // an older editor didn't know.
        const bool hasOtherValues{ std::any_of( differences.mActors.begin(), differences.mActors.end(), [&prefab]( const ActorPair &actor ) {
            return std::any_of( actor.mDifferences.mValues.begin(), actor.mDifferences.mValues.end(), [&]( const Difference &difference ) { return !IsOwn( actor.mFileID, *prefab, difference.mPath ); } );
        } ) };

        if ( hasOtherValues ) {
            return CompareWith( PrefabFiles::Get().GetAsWritten( prefab ), record, materials );
        }

        return differences;
    }

    // ---------------------------------------------------------------- Writing

    MKT_NODISCARD static auto JoinPath( const std::vector<std::string> &path ) -> std::string {
        std::string text{};

        for ( const auto &name: path ) {
            text += text.empty() ? name : "/" + name;
        }

        return text;
    }

    MKT_NODISCARD static auto SplitPath( const std::string_view text ) -> std::vector<std::string> {
        std::vector<std::string> path{};

        for ( usize begin{}; begin <= text.size(); ) {
            const auto end{ std::min( text.find( '/', begin ), text.size() ) };
            path.emplace_back( text.substr( begin, end - begin ) );
            begin = end + 1;
        }

        return path;
    }

    static auto SetAt( yaml::Node node, const std::vector<std::string> &path, const yaml::Node &value ) -> void {
        for ( usize index{}; index + 1 < path.size(); ++index ) {
            node.reset( node[path[index]] );
        }

        node[path.back()] = yaml::Clone( value );
    }

    // Angles come back from a matrix as 0 or as -0. An untouched scene is saved as it was.
    MKT_NODISCARD static auto WithoutNegativeZeros( const yaml::Node &numbers ) -> yaml::Node {
        auto result{ yaml::Clone( numbers ) };

        for ( yaml::Node number: result ) {
            if ( number.IsScalar() && number.Scalar() == "-0" ) {
                number = "0";
            }
        }

        return result;
    }

    MKT_NODISCARD static auto CollapseBelow( const yaml::Node &record, const std::vector<std::string> &materials ) -> yaml::Node {
        auto result{ yaml::Node{ yaml::NodeType::eMap } };

        for ( const auto &entry: record ) {
            if ( entry.first.Scalar() != kChildrenKey ) {
                result[entry.first.Scalar()] = entry.second;
            }
        }

        yaml::Node children{ yaml::NodeType::eSequence };
        ForEachChild( record, [&]( const yaml::Node &child ) { children.push_back( CollapsePrefabs( child, materials ) ); } );
        result[kChildrenKey] = children;
        return result;
    }

    auto CollapsePrefabs( const yaml::Node &record, const std::vector<std::string> &materials ) -> yaml::Node {
        if ( !IsLinked( record ) ) {
            return CollapseBelow( record, materials );
        }

        // Its file was missing, so nothing could change.
        if ( const auto text{ record[kInstanceKey]["Missing"] } ) {
            return YamlParser::Parse( text.as<std::string>() );
        }

        const auto differences{ CompareInstance( record, materials ) };
        const auto &prefab{ *differences.mPrefab };
        const auto root{ GetID( record ) };

        yaml::Node link{ yaml::NodeType::eMap };
        link["PrefabPath"] = record[kInstanceKey]["PrefabPath"].as<std::string>();
        link["Name"] = record[kInstanceKey]["Name"].as<std::string>( "Prefab" );

        std::map<u64, u64> ids{};

        for ( const auto &actor: differences.mActors ) {
            if ( const auto id{ GetID( actor.mRecord ) }; actor.mFileID != prefab.mRootID && id != MakePrefabActorID( root, actor.mFileID ) ) {
                ids.emplace( actor.mFileID, id );
            }
        }

        for ( const auto &[file, world]: ids ) {
            yaml::Node pair{ yaml::NodeType::eSequence };
            pair.SetStyle( yaml::NodeStyle::eFlow );
            pair.push_back( file );
            pair.push_back( world );
            link["Actors"].push_back( pair );
        }

        for ( const auto &actor: differences.mRemoved ) {
            link["Removed"].push_back( GetID( actor ) );
        }

        for ( const auto &actor: differences.mActors ) {
            const bool isRoot{ actor.mFileID == prefab.mRootID };
            const auto &[values, added, removed]{ actor.mDifferences };

            if ( !isRoot && values.empty() && added.empty() && removed.empty() ) {
                continue;
            }

            yaml::Node change{ yaml::NodeType::eMap };
            change["Actor"] = isRoot ? kRoot : actor.mFileID;

            if ( isRoot ) {
                SetAt( change, { "Values", kTagKey, "Name" }, actor.mRecord[kTagKey]["Name"] );
                SetAt( change, { "Values", kTransformKey, "Position" }, WithoutNegativeZeros( actor.mRecord[kTransformKey]["Position"] ) );
                SetAt( change, { "Values", kTransformKey, "Rotation" }, WithoutNegativeZeros( actor.mRecord[kTransformKey]["Rotation"] ) );
            }

            for ( const auto &value: values ) {
                if ( value.mIsRemoved ) {
                    change["Without"].push_back( JoinPath( value.mPath ) );
                }
                else {
                    auto path{ value.mPath };
                    path.insert( path.begin(), "Values" );
                    SetAt( change, path, value.mValue );
                }
            }

            for ( const auto &[key, component]: added ) {
                change["Components"][key] = yaml::Clone( component );
            }

            for ( const auto &[key, component]: removed ) {
                change["Without"].push_back( key );
            }

            link["Changes"].push_back( change );
        }

        yaml::Node result{ yaml::NodeType::eMap };
        result["Type"] = record["Type"].as<int>( 0 );
        result["ID"] = root;
        result[kLinkKey] = link;
        yaml::Node children{ yaml::NodeType::eSequence };

        for ( const auto &added: differences.mAdded ) {
            auto child{ CollapsePrefabs( added.mRecord, materials ) };

            if ( added.mParent != kRoot ) {
                child[kParentKey] = added.mParent;
            }

            children.push_back( child );
        }

        result[kChildrenKey] = children;
        return result;
    }

    // ---------------------------------------------------------------- Putting changes in place

    static auto Merge( yaml::Node target, const yaml::Node &changes ) -> void;

    static auto MergeFields( yaml::Node target, const yaml::Node &changes ) -> void {
        auto fields = Json::parse( target.Scalar(), nullptr, false );

        if ( !fields.is_object() ) {
            fields = Json::object();
        }

        for ( const auto &entry: changes ) {
            if ( auto value = Json::parse( entry.second.Scalar(), nullptr, false ); !value.is_discarded() ) {
                fields[entry.first.Scalar()] = std::move( value );
            }
        }

        target = fields.dump();
    }

    // A thing of a list by its id, or by its place. Empty for one that isn't there any more.
    MKT_NODISCARD static auto FindItem( const yaml::Node &list, const std::string &name ) -> eastl::optional<yaml::Node> {
        usize place{};
        const auto [end, error]{ std::from_chars( name.data(), name.data() + name.size(), place ) };
        const bool isPlace{ error == std::errc{} && end == name.data() + name.size() };
        usize index{};

        for ( const auto &item: list ) {
            const auto id{ item.IsMap() ? item[kListIdKey] : yaml::Node{} };

            if ( id && !id.IsNull() ? id.Scalar() == name : isPlace && index == place ) {
                return yaml::Node{ item };
            }

            ++index;
        }

        return {};
    }

    MKT_NODISCARD static auto FindFreeId( const yaml::Node &list ) -> u64 {
        u64 id{};

        for ( const auto &item: list ) {
            id = std::max( id, item[kListIdKey].as<u64>( 0 ) );
        }

        return id + 1;
    }

    static auto Merge( yaml::Node target, const yaml::Node &changes ) -> void {
        for ( const auto &entry: changes ) {
            const auto &name{ entry.first.Scalar() };
            const auto &value{ entry.second };

            if ( target.IsSequence() ) {
                // One that was added is whole. The prefab may have another one with its id by now.
                if ( value.IsMap() && value[kListIdKey] ) {
                    auto item{ yaml::Clone( value ) };

                    if ( FindItem( target, name ) ) {
                        item[kListIdKey] = FindFreeId( target );
                    }

                    target.push_back( item );
                }
                else if ( auto item{ FindItem( target, name ) } ) {
                    Merge( *item, value );
                }

                continue;
            }

            const yaml::Node &view{ target };
            const auto before{ view[name] };

            if ( before && value.IsMap() && ( before.IsMap() || before.IsSequence() ) ) {
                Merge( before, value );
            }
            else if ( before && value.IsMap() && name == kFieldsKey && before.IsScalar() ) {
                MergeFields( before, value );
            }
            else {
                target[name] = yaml::Clone( value );
            }
        }
    }

    static auto RemoveAt( yaml::Node target, const std::vector<std::string> &path ) -> void {
        for ( usize index{}; index + 1 < path.size(); ++index ) {
            const yaml::Node view{ target };

            if ( view.IsSequence() ) {
                const auto item{ FindItem( view, path[index] ) };

                if ( !item ) {
                    return;
                }

                target.reset( *item );
            }
            else if ( const auto inside{ std::as_const( view )[path[index]] }; inside && inside.IsScalar() && path[index] == kFieldsKey ) {
                auto fields = Json::parse( inside.Scalar(), nullptr, false );

                if ( fields.is_object() && fields.erase( path.back() ) > 0 ) {
                    target[path[index]] = fields.dump();
                }

                return;
            }
            else if ( inside ) {
                target.reset( inside );
            }
            else {
                return;
            }
        }

        if ( target.IsMap() ) {
            ( void )target.remove( path.back() );
        }
        else if ( target.IsSequence() && FindItem( target, path.back() ) ) {
            // There is no way to take one out of a list but to make another.
            const auto gone{ *FindItem( target, path.back() ) };
            yaml::Node kept{ yaml::NodeType::eSequence };

            for ( const auto &item: target ) {
                if ( item[kListIdKey].Scalar() != gone[kListIdKey].Scalar() ) {
                    kept.push_back( yaml::Clone( item ) );
                }
            }

            target = kept;
        }
    }

    // A change to a component that the prefab has no longer means nothing any more.
    static auto ApplyChange( yaml::Node record, const yaml::Node &change ) -> void {
        const yaml::Node &view{ record };

        for ( const auto &entry: change["Values"] ) {
            const auto component{ view[entry.first.Scalar()] };

            if ( !component || component.IsScalar() ) {
                continue;
            }

            // The matrix would win against the values that were changed.
            if ( entry.first.Scalar() == kTransformKey && !entry.second[kMatrixKey] ) {
                ( void )yaml::Node{ component }.remove( kMatrixKey );
            }

            Merge( component, entry.second );
        }

        for ( const auto &entry: change["Components"] ) {
            record[entry.first.Scalar()] = yaml::Clone( entry.second );
        }

        for ( const auto &path: change["Without"] ) {
            RemoveAt( record, SplitPath( path.Scalar() ) );
        }
    }

    // ---------------------------------------------------------------- Reading

    class Expander final {
    public:
        Expander( yaml::Node document, const filesystem::Path &file )
            : mDocument{ document },
              mFolder{ std::filesystem::absolute( file.GetPathTyped<std::filesystem::path>() ).parent_path() },
              mMaterials{ GetMaterialFiles( document, file ) } {
        }

        auto Run() -> void {
            CollectIds( mDocument["Objects"] );
            VisitAll( mDocument["Objects"] );
        }

    private:
        // [Internal usage]
        auto CollectIds( const yaml::Node &records ) -> void {
            if ( !HasItems( records ) ) {
                return;
            }

            for ( const auto &record: records ) {
                mIds.insert( GetID( record ) );

                for ( const auto &pair: record[kLinkKey]["Actors"] ) {
                    mIds.insert( pair[1].as<u64>() );
                }

                CollectIds( record[kChildrenKey] );
            }
        }

        auto VisitAll( const yaml::Node &records ) -> void {
            if ( !HasItems( records ) ) {
                return;
            }

            for ( const auto &item: records ) {
                yaml::Node record{ item };
                VisitAll( std::as_const( record )[kChildrenKey] );

                if ( !std::as_const( record )[kLinkKey] ) {
                    continue;
                }

                try {
                    record = Place( record );
                } catch ( const std::exception &error ) {
                    MKT_CORE_LOGGER_ERROR( "A prefab can't be placed: {}", error.what() );
                    record = MakePlaceholder( record );
                }
            }
        }

        MKT_NODISCARD auto GetPath( const yaml::Node &record ) const -> std::string {
            const auto path{ filesystem::ResolveSavedPath( record[kLinkKey]["PrefabPath"].as<std::string>(), mFolder ).generic_u8string() };
            return { path.begin(), path.end() };
        }

        MKT_NODISCARD auto AddMaterial( const std::string &file ) -> u32 {
            const auto found{ std::find( mMaterials.begin(), mMaterials.end(), file ) };

            if ( found == mMaterials.end() ) {
                yaml::Node material{ yaml::NodeType::eMap };
                material["MaterialPath"] = file;
                mDocument[kMaterialsKey].push_back( material );
                mMaterials.push_back( file );
                return static_cast<u32>( mMaterials.size() - 1 );
            }

            return static_cast<u32>( found - mMaterials.begin() );
        }

        MKT_NODISCARD auto Place( const yaml::Node &record ) -> yaml::Node {
            const auto link{ record[kLinkKey] };
            const auto path{ GetPath( record ) };
            const auto prefab{ PrefabFiles::Get().Load( filesystem::Path{ path.c_str() } ) };
            const auto root{ GetID( record ) };
            auto result{ yaml::Clone( prefab->mRoot ) };

            // Who is who.
            IdMap saved{};
            ankerl::unordered_dense::set<u64> removed{};

            for ( const auto &pair: link["Actors"] ) {
                saved.emplace( pair[0].as<u64>(), pair[1].as<u64>() );
            }

            for ( const auto &id: link["Removed"] ) {
                removed.insert( id.as<u64>() );
            }

            RemoveActors( result, removed );
            const auto adopted{ AdoptAdded( record, result, saved ) };
            IdMap ids{};
            std::map<u64, yaml::Node> actors{};

            ForEachRecord( result, 0, [&]( const yaml::Node &actor, u64 ) {
                const auto file{ GetID( actor ) };
                actors[file].reset( actor );

                if ( file == prefab->mRootID ) {
                    ids[file] = root;
                }
                else if ( const auto found{ saved.find( file ) }; found != saved.end() ) {
                    ids[file] = found->second;
                }
                else {
                    auto id{ MakePrefabActorID( root, file ) };

                    while ( !mIds.insert( id ).second ) {
                        id = MakePrefabActorID( id, file );
                    }

                    ids[file] = id;
                }
            } );

            // Whoever meant one that was removed means nobody now.
            auto references{ ids };
            ForEachRecord( prefab->mRoot, 0, [&]( const yaml::Node &actor, u64 ) { references.try_emplace( GetID( actor ), 0 ); } );

            for ( auto &[file, actor]: actors ) {
                MapReferences( actor, references );
                actor["ID"] = ids[file];
                MapAnimators( actor, root );
                MapMaterial( actor, [&]( const u32 number ) { return number < prefab->mMaterials.size() ? AddMaterial( prefab->mMaterials[number] ) : 0; } );
            }

            for ( const auto &change: link["Changes"] ) {
                const auto file{ change["Actor"].as<u64>( kRoot ) };

                if ( const auto found{ actors.find( file == kRoot ? prefab->mRootID : file ) }; found != actors.end() ) {
                    ApplyChange( found->second, change );
                }
            }

            ForEachChild( record, [&]( yaml::Node child ) {
                if ( adopted.contains( GetID( child ) ) ) {
                    return;
                }

                const auto parent{ std::as_const( child )[kParentKey].as<u64>( kRoot ) };
                const auto found{ actors.find( parent == kRoot ? prefab->mRootID : parent ) };
                ( void )child.remove( kParentKey );
                ( found != actors.end() ? found->second : result )[kChildrenKey].push_back( child );
            } );

            yaml::Node instance{ yaml::NodeType::eMap };
            instance["PrefabPath"] = path;
            instance["Name"] = link["Name"].as<std::string>( prefab->mName );
            instance["Linked"] = true;
            instance["Revision"] = prefab->mRevision;
            instance["Actors"] = WriteActors( *prefab, ids );
            result[kInstanceKey] = instance;
            return result;
        }

        // What was added here may have been applied to the prefab since, under the same id. Then it is the prefab's now.
        MKT_NODISCARD static auto AdoptAdded( const yaml::Node &record, const yaml::Node &prefab, IdMap &saved ) -> ankerl::unordered_dense::set<u64> {
            ankerl::unordered_dense::set<u64> inFile{};
            ankerl::unordered_dense::set<u64> adopted{};
            ForEachRecord( prefab, 0, [&inFile]( const yaml::Node &actor, u64 ) { inFile.insert( GetID( actor ) ); } );

            ForEachChild( record, [&]( const yaml::Node &child ) {
                if ( !inFile.contains( GetID( child ) ) ) {
                    return;
                }

                adopted.insert( GetID( child ) );
                ForEachRecord( child, 0, [&]( const yaml::Node &actor, u64 ) {
                    if ( inFile.contains( GetID( actor ) ) ) {
                        saved.insert_or_assign( GetID( actor ), GetID( actor ) );
                    }
                } );
            } );

            return adopted;
        }

        // Also those that were removed: an undo can bring them back.
        MKT_NODISCARD static auto WriteActors( const PrefabFile &prefab, const IdMap &ids ) -> yaml::Node {
            yaml::Node list{ yaml::NodeType::eSequence };
            ForEachRecord( prefab.mRoot, 0, [&]( const yaml::Node &actor, u64 ) {
                const auto found{ ids.find( GetID( actor ) ) };
                yaml::Node pair{ yaml::NodeType::eSequence };
                pair.SetStyle( yaml::NodeStyle::eFlow );
                pair.push_back( GetID( actor ) );
                pair.push_back( found == ids.end() ? u64{} : found->second );
                list.push_back( pair );
            } );

            return list;
        }

        static auto RemoveActors( yaml::Node record, const ankerl::unordered_dense::set<u64> &removed ) -> void {
            if ( removed.empty() || !HasItems( std::as_const( record )[kChildrenKey] ) ) {
                return;
            }

            yaml::Node kept{ yaml::NodeType::eSequence };
            ForEachChild( record, [&]( const yaml::Node &child ) {
                if ( !removed.contains( GetID( child ) ) ) {
                    RemoveActors( child, removed );
                    kept.push_back( child );
                }
            } );

            record[kChildrenKey] = kept;
        }

        // Two of the same prefab don't share an animator.
        static auto MapAnimators( yaml::Node actor, const u64 root ) -> void {
            const yaml::Node &view{ actor };

            if ( const auto animator{ view["AnimatorComponent"] } ) {
                yaml::Node{ animator }["ID"] = MakePrefabActorID( root, animator["ID"].as<u64>( 0 ) );
            }

            if ( const auto skin{ view["SkinnedMeshRenderer"] } ) {
                yaml::Node{ skin }["AnimatorID"] = MakePrefabActorID( root, skin["AnimatorID"].as<u64>( 0 ) );
            }
        }

        // It keeps what the document said, so that saving it loses nothing.
        MKT_NODISCARD auto MakePlaceholder( const yaml::Node &record ) const -> yaml::Node {
            auto kept{ yaml::Clone( record ) };
            kept[kLinkKey]["PrefabPath"] = GetPath( record );

            yaml::Node result{ yaml::NodeType::eMap };
            result["Type"] = 0;
            result["ID"] = GetID( record );
            result[kTagKey]["Name"] = record[kLinkKey]["Name"].as<std::string>( "Prefab" );
            result[kTransformKey]["Position"] = float3{ 0.0f };
            result[kTransformKey]["Rotation"] = float3{ 0.0f };
            result[kTransformKey]["Scale"] = float3{ 1.0f };

            for ( const auto &change: record[kLinkKey]["Changes"] ) {
                if ( change["Actor"].as<u64>( kRoot ) == kRoot ) {
                    for ( const auto *key: { kTagKey, kTransformKey } ) {
                        if ( const auto values{ change["Values"][key] } ) {
                            Merge( result[key], values );
                        }
                    }
                }
            }

            result[kInstanceKey]["PrefabPath"] = GetPath( record );
            result[kInstanceKey]["Name"] = record[kLinkKey]["Name"].as<std::string>( "Prefab" );
            result[kInstanceKey]["Linked"] = true;
            result[kInstanceKey]["Missing"] = YamlParser::Write( kept );
            result[kChildrenKey] = yaml::Node{ yaml::NodeType::eSequence };
            return result;
        }

    private:
        yaml::Node mDocument;
        std::filesystem::path mFolder{};
        std::vector<std::string> mMaterials{};
        ankerl::unordered_dense::set<u64> mIds{};
    };

    auto FindLinkedPrefabs( const yaml::Node &record ) -> std::vector<filesystem::Path> {
        std::vector<filesystem::Path> paths{};
        ForEachRecord( record, 0, [&paths]( const yaml::Node &actor, u64 ) {
            if ( !IsLinked( actor ) ) {
                return;
            }

            const filesystem::Path path{ actor[kInstanceKey]["PrefabPath"].as<std::string>().c_str() };

            if ( std::find( paths.begin(), paths.end(), path ) == paths.end() ) {
                paths.push_back( path );
            }
        } );

        return paths;
    }

    auto MapPrefabActors( const yaml::Node &record, const ActorIds &ids ) -> void {
        ForEachRecord( record, 0, [&ids]( yaml::Node actor, u64 ) {
            MapReferences( actor, ids );
            actor["ID"] = FindId( ids, GetID( actor ) );
        } );
    }

    auto MakePrefabDocument( const PrefabFile &prefab ) -> yaml::Node {
        yaml::Node document{ yaml::NodeType::eMap };
        document["Version"] = kActorDocumentVersion;
        document["Scene"] = prefab.mName;
        document["PrefabRoot"] = prefab.mRootID;
        document["Objects"] = yaml::Node{ yaml::NodeType::eSequence };
        document["Objects"].push_back( yaml::Clone( prefab.mRoot ) );
        document[kMaterialsKey] = yaml::Node{ yaml::NodeType::eSequence };

        for ( const auto &file: prefab.mMaterials ) {
            yaml::Node material{ yaml::NodeType::eMap };
            material["MaterialPath"] = file;
            document[kMaterialsKey].push_back( material );
        }

        return document;
    }

    auto HasPrefabLinks( const yaml::Node &objects ) -> bool {
        if ( !HasItems( objects ) ) {
            return false;
        }

        return std::any_of( objects.begin(), objects.end(), []( const yaml::Node &record ) { return record[kLinkKey] || HasPrefabLinks( record[kChildrenKey] ); } );
    }

    auto ExpandPrefabs( yaml::Node document, const filesystem::Path &file ) -> void {
        if ( document.IsMap() && HasPrefabLinks( std::as_const( document )["Objects"] ) ) {
            MKT_BEGIN_PROFILER();
            Expander{ document, file }.Run();
        }
    }

    // ---------------------------------------------------------------- Changes for people

    MKT_NODISCARD static auto MakeText( const yaml::Node &value ) -> std::string {
        if ( !value.IsDefined() || value.IsNull() ) {
            return {};
        }

        if ( value.IsScalar() ) {
            return value.Scalar();
        }

        if ( value.IsSequence() ) {
            std::string text{};

            for ( const auto &item: value ) {
                text += ( text.empty() ? "" : ", " ) + ( item.IsScalar() ? item.Scalar() : std::string{ "..." } );
            }

            return text;
        }

        return "...";
    }

    MKT_NODISCARD static auto GetName( const yaml::Node &record ) -> std::string {
        return record[kTagKey]["Name"].as<std::string>( "" );
    }

    auto FindPrefabChanges( const yaml::Node &record, const std::vector<std::string> &materials ) -> std::vector<PrefabChange> {
        std::vector<PrefabChange> changes{};

        if ( !IsLinked( record ) || record[kInstanceKey]["Missing"] ) {
            return changes;
        }

        const auto differences{ CompareInstance( record, materials ) };
        const auto getText{ [&]( const Difference &difference, const yaml::Node &value, const std::vector<std::string> &files ) {
            const bool isMaterial{ difference.mPath.front() == kMaterialKey && value.IsScalar() };
            const auto number{ isMaterial ? value.as<usize>( files.size() ) : files.size() };
            return number < files.size() ? files[number].substr( files[number].rfind( '/' ) + 1 ) : MakeText( value );
        } };

        for ( const auto &actor: differences.mActors ) {
            const PrefabChange start{ .mActor = GetID( actor.mRecord ), .mActorName = GetName( actor.mRecord ) };

            for ( const auto &difference: actor.mDifferences.mValues ) {
                if ( IsOwn( actor.mFileID, *differences.mPrefab, difference.mPath ) ) {
                    continue;
                }

                auto &change{ changes.emplace_back( start ) };
                change.mPath = difference.mPath;
                change.mValue = getText( difference, difference.mValue, materials );
                change.mPrefabValue = getText( difference, difference.mPrefabValue, differences.mPrefab->mMaterials );
            }

            for ( const auto &[key, component]: actor.mDifferences.mAdded ) {
                auto &change{ changes.emplace_back( start ) };
                change.mKind = PrefabChange::Kind::eAddedComponent;
                change.mPath = { key };
            }

            for ( const auto &[key, component]: actor.mDifferences.mRemoved ) {
                auto &change{ changes.emplace_back( start ) };
                change.mKind = PrefabChange::Kind::eRemovedComponent;
                change.mPath = { key };
            }
        }

        for ( const auto &actor: differences.mAdded ) {
            changes.push_back( { .mKind = PrefabChange::Kind::eAddedActor, .mActor = GetID( actor.mRecord ), .mActorName = GetName( actor.mRecord ) } );
        }

        for ( const auto &actor: differences.mRemoved ) {
            changes.push_back( { .mKind = PrefabChange::Kind::eRemovedActor, .mActor = GetID( actor ), .mActorName = GetName( actor ) } );
        }

        return changes;
    }

    // A list without some of its items, or without the list when none is left.
    template<typename IsGone>
    static auto FilterList( yaml::Node owner, const cstr key, IsGone &&isGone ) -> void {
        const auto list{ std::as_const( owner )[key] };

        if ( !HasItems( list ) ) {
            return;
        }

        yaml::Node kept{ yaml::NodeType::eSequence };

        for ( const auto &item: list ) {
            if ( !isGone( yaml::Node{ item } ) ) {
                kept.push_back( yaml::Clone( item ) );
            }
        }

        if ( kept.size() > 0 || std::string_view{ key } == kChildrenKey ) {
            owner[key] = kept;
        }
        else {
            ( void )owner.remove( key );
        }
    }

    static auto RemoveValue( yaml::Node node, const std::vector<std::string> &path, const usize depth = 0 ) -> void {
        const auto inside{ std::as_const( node )[path[depth]] };

        if ( !inside ) {
            return;
        }

        if ( depth + 1 < path.size() && inside.IsMap() ) {
            RemoveValue( inside, path, depth + 1 );
        }

        if ( depth + 1 == path.size() || ( inside.IsMap() && inside.size() == 0 ) ) {
            ( void )node.remove( path[depth] );
        }
    }

    auto RevertPrefabChanges( yaml::Node collapsed, const std::vector<PrefabChange> &changes ) -> void {
        const auto root{ GetID( collapsed ) };
        auto link{ collapsed[kLinkKey] };
        IdMap fileIds{};
        const auto path{ std::as_const( link )["PrefabPath"].as<std::string>() };
        const auto prefab{ PrefabFiles::Get().Load( filesystem::Path{ path.c_str() } ) };

        ForEachRecord( prefab->mRoot, 0, [&]( const yaml::Node &actor, u64 ) { fileIds[MakePrefabActorID( root, GetID( actor ) )] = GetID( actor ); } );
        fileIds[root] = kRoot;

        for ( const auto &pair: std::as_const( link )["Actors"] ) {
            fileIds[pair[1].as<u64>()] = pair[0].as<u64>();
        }

        for ( const auto &change: changes ) {
            switch ( change.mKind ) {
                case PrefabChange::Kind::eAddedActor:
                    FilterList( collapsed, kChildrenKey, [&]( const yaml::Node &child ) { return GetID( child ) == change.mActor; } );
                    continue;

                case PrefabChange::Kind::eRemovedActor:
                    FilterList( link, "Removed", [&]( const yaml::Node &id ) { return id.as<u64>( 0 ) == change.mActor; } );
                    continue;

                default:
                    break;
            }

            const auto found{ fileIds.find( change.mActor ) };

            if ( found == fileIds.end() ) {
                continue;
            }

            for ( const auto &item: std::as_const( link )["Changes"] ) {
                yaml::Node actor{ item };

                if ( std::as_const( actor )["Actor"].as<u64>( kRoot ) != found->second ) {
                    continue;
                }

                if ( change.mKind == PrefabChange::Kind::eAddedComponent ) {
                    if ( const auto components{ std::as_const( actor )["Components"] } ) {
                        ( void )yaml::Node{ components }.remove( change.mPath.front() );
                    }
                }
                else {
                    FilterList( actor, "Without", [&]( const yaml::Node &name ) { return name.Scalar() == JoinPath( change.mPath ); } );

                    if ( const auto values{ std::as_const( actor )["Values"] } ) {
                        RemoveValue( values, change.mPath );
                    }
                }
            }
        }
    }
    // ---------------------------------------------------------------- Giving changes to the prefab

    // The ids that MapAnimators gave the animators of a prefab's file.
    MKT_NODISCARD static auto GetAnimatorIds( const yaml::Node &prefab, const u64 root ) -> IdMap {
        IdMap ids{};
        ForEachRecord( prefab, 0, [&]( const yaml::Node &actor, u64 ) {
            if ( const auto animator{ actor["AnimatorComponent"] } ) {
                const auto id{ animator["ID"].as<u64>( 0 ) };
                ids.emplace( id, MakePrefabActorID( root, id ) );
            }
        } );

        return ids;
    }

    static auto SetAnimators( const yaml::Node &record, const IdMap &ids ) -> void {
        ForEachRecord( record, 0, [&ids]( const yaml::Node &actor, u64 ) {
            if ( const auto animator{ actor["AnimatorComponent"] } ) {
                yaml::Node{ animator }["ID"] = FindId( ids, animator["ID"].as<u64>( 0 ) );
            }

            if ( const auto skin{ actor["SkinnedMeshRenderer"] } ) {
                yaml::Node{ skin }["AnimatorID"] = FindId( ids, skin["AnimatorID"].as<u64>( 0 ) );
            }
        } );
    }

    MKT_NODISCARD static auto Invert( const IdMap &ids ) -> IdMap {
        IdMap inverse{};

        for ( const auto &[from, to]: ids ) {
            inverse.emplace( to, from );
        }

        return inverse;
    }

    // A prefab can't mean actors of the scene that it was in.
    static auto ForgetOutside( yaml::Node node, const ankerl::unordered_dense::set<u64> &inside, const std::string_view key = {} ) -> void {
        if ( node.IsScalar() ) {
            if ( IsReference( key ) && !inside.contains( node.as<u64>( 0 ) ) ) {
                node = u64{};
            }
        }
        else if ( node.IsSequence() ) {
            for ( const auto &item: node ) {
                ForgetOutside( yaml::Node{ item }, inside, key );
            }
        }
        else if ( node.IsMap() ) {
            for ( const auto &entry: node ) {
                if ( const auto &name{ entry.first.Scalar() }; name != kChildrenKey && name != kInstanceKey ) {
                    ForgetOutside( entry.second, inside, name );
                }
            }
        }
    }

    // A document's table with the materials that are in use, those of the prefab first.
    static auto MakeMaterialTable( yaml::Node document, const std::vector<std::string> &files, const std::vector<std::string> &first ) -> void {
        ankerl::unordered_dense::set<std::string> used{};
        const auto getFile{ [&files]( const u32 number ) { return number < files.size() ? files[number] : std::string{}; } };
        const auto objects{ std::as_const( document )["Objects"] };

        for ( const auto &object: objects ) {
            ForEachRecord( object, 0, [&]( const yaml::Node &actor, u64 ) {
                MapMaterial( actor, [&]( const u32 number ) {
                    used.insert( getFile( number ) );
                    return number;
                } );
            } );
        }

        std::vector<std::string> table{};

        for ( const auto *list: { &first, &files } ) {
            for ( const auto &file: *list ) {
                if ( used.erase( file ) > 0 ) {
                    table.push_back( file );
                }
            }
        }

        for ( const auto &object: objects ) {
            ForEachRecord( object, 0, [&]( const yaml::Node &actor, u64 ) {
                MapMaterial( actor, [&]( const u32 number ) {
                    return static_cast<u32>( std::find( table.begin(), table.end(), getFile( number ) ) - table.begin() );
                } );
            } );
        }

        yaml::Node materials{ yaml::NodeType::eSequence };

        for ( const auto &file: table ) {
            yaml::Node material{ yaml::NodeType::eMap };
            material["MaterialPath"] = file;
            materials.push_back( material );
        }

        document[kMaterialsKey] = materials;
    }

    auto ExpandRecord( const yaml::Node &collapsed, const std::vector<std::string> &materials, const filesystem::Path &file ) -> yaml::Node {
        yaml::Node document{ yaml::NodeType::eMap };
        document["Version"] = kPrefabLinksVersion;
        document["Objects"] = yaml::Node{ yaml::NodeType::eSequence };
        document["Objects"].push_back( yaml::Clone( collapsed ) );
        document[kMaterialsKey] = yaml::Node{ yaml::NodeType::eSequence };

        for ( const auto &path: materials ) {
            yaml::Node material{ yaml::NodeType::eMap };
            material["MaterialPath"] = path;
            document[kMaterialsKey].push_back( material );
        }

        ExpandPrefabs( document, file );
        return document;
    }

    auto ApplyPrefabChanges( const yaml::Node &record, const std::vector<std::string> &materials, const std::vector<PrefabChange> &changes ) -> yaml::Node {
        const filesystem::Path path{ record[kInstanceKey]["PrefabPath"].as<std::string>().c_str() };
        const auto prefab{ PrefabFiles::Get().Load( path ) };
        const auto root{ GetID( record ) };
        auto others{ FindPrefabChanges( record, materials ) };
        std::erase_if( others, [&changes]( const PrefabChange &change ) { return std::find( changes.begin(), changes.end(), change ) != changes.end(); } );

        auto collapsed{ CollapsePrefabs( record, materials ) };
        RevertPrefabChanges( collapsed, others );

        auto document{ ExpandRecord( collapsed, materials, path ) };
        const auto files{ GetMaterialFiles( document, path ) };
        auto result{ document["Objects"][0] };

        if ( std::as_const( result )[kInstanceKey]["Missing"] ) {
            throw std::runtime_error{ std::string{ "The prefab " } + path.GetC_Str() + " can't be read." };
        }

        for ( const auto &part: FindLinkedPrefabs( result ) ) {
            if ( !( part == path ) && PrefabFiles::Get().Contains( part, path ) ) {
                throw std::runtime_error{ std::string{ part.GetC_Str() } + " has this prefab in it, so it can't be a part of it." };
            }
        }

        // Back to the ids of the file. Actors that were added keep theirs.
        const auto instance{ std::as_const( result )[kInstanceKey] };
        MapPrefabActors( result, Invert( ReadWorldIds( instance ) ) );
        SetAnimators( result, Invert( GetAnimatorIds( prefab->mRoot, root ) ) );

        // What every placed prefab has for itself isn't the prefab's.
        const auto own{ prefab->mRoot[kTransformKey] };
        result[kTagKey]["Name"] = prefab->mRoot[kTagKey]["Name"].as<std::string>( "Prefab" );

        const auto &scale{ result[kTransformKey]["Scale"] };
        const bool hasOwnScale{ YamlParser::Write( scale ) == YamlParser::Write( own["Scale"] ) };

        if ( hasOwnScale || std::as_const( result )[kTransformKey][kMatrixKey] ) {
            const auto isUniform{ std::as_const( result )[kTransformKey]["Uniform Scale"].as<bool>( false ) };
            result[kTransformKey] = yaml::Clone( own );
            result[kTransformKey]["Uniform Scale"] = isUniform;
        }
        else {
            result[kTransformKey]["Position"] = yaml::Clone( own["Position"] );
            result[kTransformKey]["Rotation"] = yaml::Clone( own["Rotation"] );
        }

        if ( const auto base{ prefab->mRoot[kInstanceKey] } ) {
            result[kInstanceKey] = yaml::Clone( base );
        }
        else {
            ( void )yaml::Node{ result }.remove( kInstanceKey );
        }

        ankerl::unordered_dense::set<u64> inside{};
        ForEachRecord( result, 0, [&inside]( const yaml::Node &actor, u64 ) { inside.insert( GetID( actor ) ); } );
        ForEachRecord( result, 0, [&inside]( const yaml::Node &actor, u64 ) { ForgetOutside( actor, inside ); } );

        // In the order of the files that are saved otherwise.
        yaml::Node contents{ yaml::NodeType::eMap };
        contents["Version"] = kActorDocumentVersion;
        contents["Scene"] = prefab->mName;
        contents["PrefabRoot"] = prefab->mRootID;
        contents["Objects"] = document["Objects"];
        MakeMaterialTable( contents, files, prefab->mMaterials );
        return contents;
    }

    // ---------------------------------------------------------------- Doing the same to another actor

    // The value at a path, if the record has one there. What is inside a behaviour's fields has no place of its own.
    MKT_NODISCARD static auto FindAt( yaml::Node node, const std::vector<std::string> &path ) -> eastl::optional<yaml::Node> {
        for ( const auto &name: path ) {
            const yaml::Node view{ node };

            if ( view.IsSequence() ) {
                const auto item{ FindItem( view, name ) };

                if ( !item ) {
                    return {};
                }

                node.reset( *item );
            }
            else if ( const auto inside{ view.IsMap() ? std::as_const( view )[name] : yaml::Node{} }; inside && !inside.IsNull() ) {
                node.reset( inside );
            }
            else {
                return {};
            }
        }

        return node;
    }

    MKT_NODISCARD static auto IsNumberList( const yaml::Node &value, const usize size ) -> bool {
        return value && value.IsSequence() && value.size() == size && std::all_of( value.begin(), value.end(), []( const yaml::Node &item ) { return item.IsScalar(); } );
    }

    // A list of numbers such as a position, with only those of another one that changed.
    MKT_NODISCARD static auto MixNumbers( const Difference &difference, const yaml::Node &other ) -> yaml::Node {
        const auto &[path, value, before, isRemoved]{ difference };

        // A color is one value.
        if ( path.front() != kTransformKey || !value || !value.IsSequence() || !IsNumberList( value, value.size() ) || !IsNumberList( before, value.size() ) || !IsNumberList( other, value.size() ) ) {
            return value;
        }

        yaml::Node mixed{ yaml::NodeType::eSequence };

        for ( usize index{}; index < value.size(); ++index ) {
            mixed.push_back( value[index].Scalar() == before[index].Scalar() ? other[index].Scalar() : value[index].Scalar() );
        }

        return mixed;
    }

    // Parts of an actor that say who it is, or that others count on.
    MKT_NODISCARD static auto IsPersonal( const std::string_view component ) -> bool {
        return component == kInstanceKey || component == kTagKey || component == kTransformKey || component == "GroupComponent" || component == "AnimatorComponent" ||
               component == "SkinnedMeshRenderer" || component == "StreamedModelComponent" || component == "MeshComponent";
    }

    auto CopyActorEdit( const ActorEdit &edit, yaml::Node target ) -> bool {
        const IdMap sameIds{};
        const Comparison comparison{ .mIds = sameIds, .mPrefabMaterials = edit.mMaterialsBefore, .mMaterials = edit.mMaterialsAfter };
        const auto differences{ CompareActors( comparison, edit.mBefore, edit.mAfter, true ) };
        const yaml::Node &view{ target };
        yaml::Node change{ yaml::NodeType::eMap };
        yaml::Node values{ yaml::NodeType::eMap };
        yaml::Node components{ yaml::NodeType::eMap };
        yaml::Node gone{ yaml::NodeType::eSequence };

        for ( const auto &difference: differences.mValues ) {
            const auto &path{ difference.mPath };
            const bool isName{ path.size() == 2 && path[0] == kTagKey && path[1] == "Name" };

            if ( isName || !view[path[0]] ) {
                continue;
            }

            const auto other{ FindAt( target, path ) };

            if ( difference.mIsRemoved ) {
                gone.push_back( JoinPath( path ) );
            }
            else if ( path.back() == kMaterialNumberKey ) {
                SetAt( values, path, yaml::Node{ edit.mFindMaterial( difference.mValue.as<u32>( 0 ) ) } );
            }
            else {
                SetAt( values, path, MixNumbers( difference, other.value_or( yaml::Node{} ) ) );
            }
        }

        for ( const auto &[name, component]: differences.mAdded ) {
            if ( !view[name] && !IsPersonal( name ) ) {
                components[name] = yaml::Clone( component );
            }
        }

        for ( const auto &[name, component]: differences.mRemoved ) {
            if ( view[name] && !IsPersonal( name ) ) {
                gone.push_back( name );
            }
        }

        MapMaterial( components, edit.mFindMaterial );

        if ( values.size() == 0 && components.size() == 0 && gone.size() == 0 ) {
            return false;
        }

        change["Values"] = values;
        change["Components"] = components;
        change["Without"] = gone;
        ApplyChange( target, change );
        return true;
    }

    auto LinkPrefabCopy( yaml::Node record, const PrefabFile &prefab ) -> void {
        IdMap ids{};
        IdMap animators{};
        const auto root{ GetID( record ) };

        const auto match{ [&]( auto &&self, const yaml::Node &file, const yaml::Node &actor ) -> void {
            ids.emplace( GetID( file ), GetID( actor ) );

            if ( const auto animator{ actor["AnimatorComponent"] }; animator && file["AnimatorComponent"] ) {
                animators.emplace( animator["ID"].as<u64>( 0 ), MakePrefabActorID( root, file["AnimatorComponent"]["ID"].as<u64>( 0 ) ) );
            }

            std::vector<yaml::Node> children{};
            ankerl::unordered_dense::set<u64> taken{};
            ForEachChild( actor, [&children]( const yaml::Node &child ) { children.push_back( child ); } );

            // The same id first: then it was saved from this one. Names come next, in their order.
            for ( const bool isByID: { true, false } ) {
                ForEachChild( file, [&]( const yaml::Node &wanted ) {
                    const auto found{ std::find_if( children.begin(), children.end(), [&]( const yaml::Node &child ) {
                        const bool isFree{ !ids.contains( GetID( wanted ) ) && !taken.contains( GetID( child ) ) };
                        return isFree && ( isByID ? GetID( child ) == GetID( wanted ) : GetName( child ) == GetName( wanted ) );
                    } ) };

                    if ( found != children.end() ) {
                        taken.insert( GetID( *found ) );
                        self( self, wanted, *found );
                    }
                } );
            }
        } };

        match( match, prefab.mRoot, record );
        SetAnimators( record, animators );

        yaml::Node instance{ yaml::NodeType::eMap };
        instance["PrefabPath"] = prefab.mPath.GetC_Str();
        instance["Name"] = prefab.mName;
        instance["Linked"] = true;
        instance["Revision"] = prefab.mRevision;
        instance["Actors"] = yaml::Node{ yaml::NodeType::eSequence };
        ForEachRecord( prefab.mRoot, 0, [&]( const yaml::Node &actor, u64 ) {
            const auto found{ ids.find( GetID( actor ) ) };
            yaml::Node pair{ yaml::NodeType::eSequence };
            pair.SetStyle( yaml::NodeStyle::eFlow );
            pair.push_back( GetID( actor ) );
            pair.push_back( found == ids.end() ? u64{} : found->second );
            instance["Actors"].push_back( pair );
        } );

        record[kInstanceKey] = instance;
    }
}// namespace mikoto::scene
