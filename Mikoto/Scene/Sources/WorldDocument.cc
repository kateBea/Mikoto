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

// World's documents: writing scenes, prefabs and streamed cells, loading them, and duplicating
// actors. Components come from ComponentSerializers; this file keeps the hierarchy and the settings.

#include <filesystem>
#include <string>
#include <string_view>

#include <ankerl/unordered_dense.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <glm/glm.hpp>

#include <yaml-cpp/yaml.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Filesystem/File.hh>
#include <Filesystem/FileService.hh>
#include <Filesystem/SavedPath.hh>

#include <Logging/Logger.hh>

#include <Material/SurfaceMaterial.hh>

#include <Physics/PhysicsSceneBridge.hh>

#include <Scene/Actor.hh>
#include <Scene/ActorMaterialFiles.hh>
#include <Scene/Component.hh>
#include <Scene/ComponentSerializer.hh>
#include <Scene/SceneSettingsSerializer.hh>
#include <Scene/World.hh>
#include <Scene/YamlTypes.hh>

namespace mikoto::scene {

    // Version of the actor document format ( scenes, prefabs and streamed cells ).
    static constexpr core::i32 kSceneDocumentVersion{ 5 };

    // Every key that holds a file, written relative to the scene.
    static constexpr eastl::array<eastl::string_view, 28> kAssetPathKeys{
        "AnimationPath",
        "BaseColorPath",
        "BreakEffectPath",
        "ClipPath",
        "DecalMaterialPath",
        "DecalPath",
        "EmissionPath",
        "FlowPath",
        "FontPath",
        "FracturePath",
        "GraphPath",
        "GroomPath",
        "HeightmapPath",
        "HitEffectPath",
        "IesProfile",
        "InsideMaterialPath",
        "MaterialPath",
        "ModelPath",
        "NormalPath",
        "OrmPath",
        "PrefabPath",
        "RigPath",
        "ScriptPath",
        "SequencePath",
        "SheetPath",
        "SkeletonPath",
        "TexturePath",
        "VideoMaterialPath",
    };

    // A material kept in memory with a prefab, not a file.
    static constexpr std::string_view kRetainedMaterialPrefix{ "@material:" };

    // One actor's record: its type, id and components, then its children's records.
    static auto SerializeActor( YAML::Emitter &emitter, const Actor *root, const World &world, ActorMaterialTable &materials, ActorMaterialFiles &materialFiles ) -> void {
        MKT_BEGIN_PROFILER();

        if ( root == nullptr ) {
            return;
        }

        emitter << YAML::BeginMap;
        emitter << YAML::Key << "Type" << YAML::Value << static_cast<int>( root->GetType() );

        // Document references are remapped to fresh runtime GUIDs on load.
        emitter << YAML::Key << "ID" << YAML::Value << root->GetComponent<TagComponent>().GetGuid();

        ComponentWriter writer{ .mWorld = world, .mActor = *root, .mOutput = emitter, .mMaterialFiles = materialFiles, .mMaterials = materials };

        for ( const auto &serializer: ComponentSerializers::Get().GetFileOrder() ) {
            if ( serializer.mHas && serializer.mHas( world, *root ) ) {
                emitter << YAML::Key << serializer.mKey.data() << YAML::Value;
                serializer.mWrite( writer );
            }
        }

        // The hierarchy is stored by nesting, not as a component.
        emitter << YAML::Key << "Children" << YAML::Value << YAML::BeginSeq;

        for ( const auto childID: root->GetComponent<RelationComponent>().GetChildren() ) {
            SerializeActor( emitter, world.FindByID( childID ), world, materials, materialFiles );
        }

        emitter << YAML::EndSeq;
        emitter << YAML::EndMap;
    }

    auto World::ConvertSceneAssetPaths( YAML::Node node, const filesystem::Path &sceneFile, bool relative ) -> void {
        MKT_BEGIN_PROFILER();
        const auto directory{ std::filesystem::absolute( sceneFile.GetPathTyped<std::filesystem::path>() ).parent_path() };

        // Paths are relative to the scene file, never the process working directory.
        // Moving a whole project therefore preserves its asset references.
        core::usize visited{};
        const auto visit = [&]( auto &&self, YAML::Node value, core::u32 depth ) -> void {
            // A saved 80^3 instancing demo contains over a million YAML values.
            // Keep the nesting guard while allowing the complete stress scene.
            if ( depth > 256 || ++visited > 16000000 ) {
                MKT_THROW_RUNTIME_ERROR( "Scene document is too deeply nested or too large." );
            }

            if ( value.IsSequence() ) {
                for ( auto child: value ) {
                    self( self, child, depth + 1 );
                }
            }
            else if ( value.IsMap() ) {
                for ( auto entry: value ) {
                    const auto key{ entry.first.as<std::string>() };

                    if ( IsAssetPathKey( key.c_str() ) ) {
                        const auto text{ entry.second.as<std::string>( "" ) };

                        if ( text.empty() || text.starts_with( kRetainedMaterialPrefix ) ) {
                            continue;
                        }

                        if ( relative ) {
                            value[key] = filesystem::MakeSavedPath( std::filesystem::u8path( text ), directory );
                        }
                        else {
                            const auto utf8{ filesystem::ResolveSavedPath( text, directory ).generic_u8string() };
                            value[key] = std::string{ reinterpret_cast<const char *>( utf8.data() ), utf8.size() };
                        }
                    }
                    else {
                        self( self, entry.second, depth + 1 );
                    }
                }
            }
        };

        visit( visit, node, 0 );
    }

    auto World::IsAssetPathKey( const eastl::string_view key ) -> bool {
        return eastl::find( kAssetPathKeys.begin(), kAssetPathKeys.end(), key ) != kAssetPathKeys.end();
    }

    auto World::GetSavePath( const filesystem::Path &filename ) const -> filesystem::Path {
        if ( filename.IsEmpty() ) {
            MKT_THROW_INVALID_ARGUMENT( "Cannot save a scene to an empty path." );
        }

        auto native{ filename.GetPathTyped<std::filesystem::path>() };

        if ( filename.GetNormalizedExtension() == "zst" ) {
            native.replace_extension();
        }

        native.replace_extension( ".mktscn" );

        if ( mCompressionEnabled ) {
            native += ".zst";
        }

        return filesystem::Path{ native };
    }

    auto World::Serialize( const filesystem::Path &filename ) const -> void {
        MKT_BEGIN_PROFILER();
        Serialize( filesystem::FileService::Get()->CreateNewFile( GetSavePath( filename ) ) );
    }

    auto World::SerializeText( const filesystem::Path &filename, bool copyMaterials ) const -> eastl::string {
        MKT_BEGIN_PROFILER();
        const WorldPreviewPause pause{ *this };
        YAML::Emitter emitter{};
        ActorMaterialFiles materialFiles{ filename, copyMaterials };
        ActorMaterialTable materials{};

        emitter << YAML::BeginMap;
        emitter << YAML::Key << "Version" << YAML::Value << kSceneDocumentVersion;

        emitter << YAML::Key << "Scene" << YAML::Value << GetName().data();
        emitter << YAML::Key << "EnvironmentLightingSource" << YAML::Value << static_cast<core::i32>( mEnvironmentLightingSource );
        emitter << YAML::Key << "Atmosphere" << YAML::Value;
        SerializeAtmosphere( emitter, mAtmosphereSettings );
        emitter << YAML::Key << "ToneMapping" << YAML::Value << static_cast<core::i32>( mToneMapping );
        emitter << YAML::Key << "WorldPartition" << YAML::Value;
        mPartitionSettings.Serialize( emitter );
        emitter << YAML::Key << "Physics" << YAML::Value;
        SerializePhysicsSettings( emitter, mPhysicsSettings );
        SerializeGameRules( emitter, mGameRules );
        emitter << YAML::Key << "Objects" << YAML::Value << YAML::BeginSeq;

        for ( const auto &root: mRootEntities ) {
            if ( !root->HasComponent<TemporaryComponent>() ) {
                SerializeActor( emitter, root, *this, materials, materialFiles );
            }
        }

        emitter << YAML::EndSeq;
        emitter << YAML::Key << "Materials" << YAML::Value << materials.mReferences;
        emitter << YAML::EndMap;

        auto document{ YAML::Load( emitter.c_str() ) };
        ConvertSceneAssetPaths( document, filename, true );
        document["RelativeAssetPaths"] = true;
        YAML::Emitter output;
        output << document;
        return eastl::string{ output.c_str() };
    }

    auto World::Serialize( filesystem::FileHandle file ) const -> void {
        MKT_BEGIN_PROFILER();

        if ( file.IsEmpty() ) {
            MKT_THROW_RUNTIME_ERROR( "No scene file selected." );
        }

        const auto target{ GetSavePath( file->GetPath() ) };

        if ( target != file->GetPath() ) {
            Serialize( target );
            return;
        }

        file->Write( SerializeText( target ), mCompressionEnabled ? filesystem::FileCompression::eZstd : filesystem::FileCompression::eNone );
    }

    static auto GetAuthoredWorldTransform( const World &world, const Actor &actor ) -> core::float4x4 {
        core::float4x4 transform{ 1.0f };
        const Actor *current{ &actor };

        while ( current ) {
            transform = current->GetComponent<TransformComponent>().GetTransform() * transform;
            const auto parent{ current->GetComponent<RelationComponent>().GetParent() };
            current = parent ? world.FindByID( *parent ) : nullptr;
        }

        return transform;
    }

    auto World::CaptureHierarchy( const Actor &root ) const -> ActorArchive {
        const WorldPreviewPause pause{ *this };
        const auto rootID{ root.GetComponent<TagComponent>().GetGuid() };

        if ( FindByID( rootID ) != &root ) {
            MKT_THROW_INVALID_ARGUMENT( "Prefab root belongs to another world." );
        }

        // Like PackedScene/Flax's serialized object cache, keep records rather than
        // a second live simulation: https://docs.godotengine.org/en/stable/classes/class_packedscene.html
        // https://github.com/FlaxEngine/FlaxEngine/blob/master/Source/Engine/Level/Prefabs/Prefab.cpp
        ankerl::unordered_dense::set<core::u64> included{};
        eastl::vector<const Actor *> actors{ &root };

        for ( core::usize index{}; index < actors.size(); ++index ) {
            const auto *actor{ actors[index] };
            const auto id{ actor->GetComponent<TagComponent>().GetGuid() };

            if ( !included.insert( id ).second ) {
                continue;
            }

            if ( actor != &root && actor->HasComponent<PrefabInstanceComponent>() ) {
                MKT_THROW_RUNTIME_ERROR( "Unpack nested prefab instances before capturing this hierarchy." );
            }

            for ( const auto child: actor->GetComponent<RelationComponent>().GetChildren() ) {
                actors.push_back( FindByID( child ) );
            }

            if ( actor->HasComponent<GroupComponent>() ) {
                for ( const auto child: actor->GetComponent<GroupComponent>().GetChildren() ) {
                    actors.push_back( FindByID( child ) );
                }
            }
        }

        ActorArchive archive{};
        ActorMaterialFiles materialFiles{ archive.mMaterials };
        ActorMaterialTable materials{};
        YAML::Emitter emitter{};
        emitter << YAML::BeginMap;
        emitter << YAML::Key << "Version" << YAML::Value << kSceneDocumentVersion;
        emitter << YAML::Key << "Scene" << YAML::Value << root.GetComponent<TagComponent>().GetTag().c_str();
        emitter << YAML::Key << "PrefabRoot" << YAML::Value << rootID;
        emitter << YAML::Key << "Objects" << YAML::Value << YAML::BeginSeq;

        for ( const auto id: included ) {
            const auto *actor{ FindByID( id ) };
            const auto parent{ actor->GetComponent<RelationComponent>().GetParent().value_or( 0 ) };

            if ( actor == &root || !included.contains( parent ) ) {
                // Group members can be transform roots. Their logical ownership
                // remains in GroupComponent rather than inventing transform parents.
                SerializeActor( emitter, actor, *this, materials, materialFiles );
            }
        }

        emitter << YAML::EndSeq;
        emitter << YAML::Key << "Materials" << YAML::Value << materials.mReferences;
        emitter << YAML::EndMap;
        archive.mDocument = YAML::Load( emitter.c_str() );

        const auto stripRootLink = [&]( auto &&self, YAML::Node node ) -> void {
            if ( node["ID"].as<core::u64>() == rootID ) {
                node.remove( "PrefabInstanceComponent" );
            }

            for ( auto child: node["Children"] ) {
                self( self, child );
            }
        };

        for ( auto actor: archive.mDocument["Objects"] ) {
            stripRootLink( stripRootLink, actor );
        }

        // A group can own actors whose transform parents are elsewhere. A prefab
        // needs one physical root so placement and later runtime movement affect
        // the complete instance. Keep nested folders as organizational groups.
        YAML::Node rootNode{};
        eastl::vector<YAML::Node> detachedRoots{};

        for ( auto actor: archive.mDocument["Objects"] ) {
            if ( actor["ID"].as<core::u64>() == rootID ) {
                rootNode.reset( actor );
            }
            else {
                detachedRoots.push_back( actor );
            }
        }

        if ( root.HasComponent<GroupComponent>() ) {
            rootNode.remove( "GroupComponent" );
            rootNode["Type"] = core::as<core::i32>( ActorType::eEmpty );
        }

        if ( !detachedRoots.empty() ) {
            const auto rootWorld{ GetAuthoredWorldTransform( *this, root ) };

            if ( glm::determinant( rootWorld ) == 0.0f ) {
                MKT_THROW_INVALID_ARGUMENT( "A prefab containing detached group members needs an invertible root transform." );
            }

            const auto inverseRoot{ glm::inverse( rootWorld ) };

            for ( auto actor: detachedRoots ) {
                const auto *source{ FindByID( actor["ID"].as<core::u64>() ) };
                auto transform{ source->GetComponent<TransformComponent>() };
                transform.SetTransform( inverseRoot * GetAuthoredWorldTransform( *this, *source ) );
                actor["TransformComponent"] = SerializeTransform( transform );
                rootNode["Children"].push_back( actor );
            }
        }

        YAML::Node objects{ YAML::NodeType::Sequence };
        objects.push_back( rootNode );
        archive.mDocument["Objects"] = objects;
        archive.RebuildMetadata();
        return archive;
    }

    auto World::CaptureCell( eastl::span<const core::u64> roots ) const -> ActorArchive {
        MKT_BEGIN_PROFILER();
        const WorldPreviewPause pause{ *this };

        // The scene format, restricted to these hierarchies: LoadActorDocument reads it back.
        ActorArchive cell{};
        ActorMaterialFiles materialFiles{ cell.mMaterials };
        ActorMaterialTable materials{};
        YAML::Emitter emitter{};

        emitter << YAML::BeginMap;
        emitter << YAML::Key << "Version" << YAML::Value << kSceneDocumentVersion;
        emitter << YAML::Key << "Scene" << YAML::Value << GetName().data();
        emitter << YAML::Key << "Objects" << YAML::Value << YAML::BeginSeq;

        for ( const auto id: roots ) {
            SerializeActor( emitter, FindByID( id ), *this, materials, materialFiles );
        }

        emitter << YAML::EndSeq;
        emitter << YAML::Key << "Materials" << YAML::Value << materials.mReferences;
        emitter << YAML::EndMap;

        cell.mDocument = YAML::Load( emitter.c_str() );
        cell.mActorCount = roots.size();
        return cell;
    }

    auto World::CaptureRunningCell( eastl::span<const core::u64> roots ) -> ActorArchive {
        eastl::vector<core::u64> pending{ roots.begin(), roots.end() };

        while ( !pending.empty() ) {
            auto *actor{ FindByID( pending.back() ) };
            pending.pop_back();

            for ( auto &system: mSystems ) {
                system->OnActorStoring( *this, *actor );
            }

            for ( const auto child: actor->GetComponent<RelationComponent>().GetChildren() ) {
                pending.push_back( child );
            }
        }

        return CaptureCell( roots );
    }

    // An actor read from a document, before it exists.
    struct ActorRecord {
        core::u64 mFileID{};
        core::i32 mParent{ -1 };
        ActorType mType{ ActorType::eEmpty };
        eastl::string mName{};
        eastl::vector<core::u64> mGroupMembers{};
        eastl::vector<ComponentInstaller> mComponents{};// in the order they are added
    };

    // The guards against documents that would exhaust memory or the stack.
    static constexpr core::usize kLargeHierarchyActors{ 100000 };
    static constexpr core::u32 kLargeHierarchyDepth{ 129 };

    // Documents newer than kSceneDocumentVersion are refused, older ones read as they were:
    // materials in a table since 2, in files since 3, and actor ids since 5.
    static constexpr core::i32 kMaterialTableVersion{ 2 };
    static constexpr core::i32 kMaterialFilesVersion{ 3 };
    static constexpr core::i32 kActorIDsVersion{ 5 };

    static auto ReadMaterialTable( const YAML::Node &document, core::i32 version, ActorMaterialFiles &files ) -> eastl::vector<material::MaterialHandle> {
        eastl::vector<material::MaterialHandle> materials{};

        if ( version < kMaterialTableVersion ) {
            return materials;
        }

        const auto table{ document["Materials"] };

        if ( !table.IsSequence() ) {
            MKT_THROW_RUNTIME_ERROR( "Scene requires a material table." );
        }

        materials.reserve( table.size() );

        for ( const auto &entry: table ) {
            if ( !entry.IsMap() ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid scene material definition." );
            }

            auto source{ version >= kMaterialFilesVersion ? files.Load( entry ) : files.ImportLegacy( entry, "SurfaceMaterial" ) };

            if ( !dynamic_cast<material::SurfaceMaterial *>( source.GetPtr() ) ) {
                MKT_THROW_RUNTIME_ERROR( "Mesh component requires a surface material." );
            }

            materials.push_back( eastl::move( source ) );
        }

        return materials;
    }

    static auto ReadActor( const YAML::Node &object, core::i32 parent, core::i32 version, ActorMaterialFiles &files,
        eastl::span<const material::MaterialHandle> materials, AnimatorArchive &animators ) -> ActorRecord {
        ActorRecord record{ .mParent = parent };

        if ( version >= kActorIDsVersion ) {
            record.mFileID = object["ID"].as<core::u64>();

            if ( record.mFileID == 0 ) {
                MKT_THROW_RUNTIME_ERROR( "Entity ID must be nonzero." );
            }
        }

        record.mName = object["TagComponent"]["Name"].as<std::string>().c_str();

        if ( object["Type"] ) {
            // Preserve the numeric IDs used by existing scene files.
            const auto type{ object["Type"].as<int>() };

            if ( type < 0 || type >= static_cast<int>( ActorType::eCount ) ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "Invalid entity type {} for '{}'.", type, record.mName ) );
            }

            record.mType = core::as<ActorType>( type );
        }

        if ( const auto group{ object["GroupComponent"] } ) {
            if ( record.mType != ActorType::eGrouping || !group["Members"].IsSequence() || version < kActorIDsVersion ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid group component." );
            }

            for ( const auto &member: group["Members"] ) {
                record.mGroupMembers.push_back( member.as<core::u64>() );
            }
        }

        for ( const auto &serializer: ComponentSerializers::Get().GetStageOrder() ) {
            if ( !serializer.mRead ) {
                continue;
            }

            const auto node{ object[serializer.mKey.data()] };

            if ( !node ) {
                continue;
            }

            if ( auto installer{ serializer.mRead( { .mNode = node, .mObject = object, .mVersion = version, .mMaterialFiles = files, .mMaterials = materials, .mAnimators = animators } ) } ) {
                record.mComponents.push_back( eastl::move( installer ) );
            }
        }

        return record;
    }

    static auto ReadActors( const YAML::Node &object, core::i32 parent, core::u32 depth, core::i32 version, ActorMaterialFiles &files,
        eastl::span<const material::MaterialHandle> materials, AnimatorArchive &animators, eastl::vector<ActorRecord> &records ) -> void {
        if ( depth == kLargeHierarchyDepth || records.size() == kLargeHierarchyActors ) {
            MKT_CORE_LOGGER_WARN( "Scene hierarchy is too large." );
        }

        const auto index{ static_cast<core::i32>( records.size() ) };
        records.push_back( ReadActor( object, parent, version, files, materials, animators ) );

        if ( const auto children{ object["Children"] } ) {
            if ( !children.IsSequence() ) {
                MKT_THROW_RUNTIME_ERROR( "Children must be a sequence." );
            }

            for ( const auto &child: children ) {
                ReadActors( child, index, depth + 1, version, files, materials, animators, records );
            }
        }
    }

    // Each record's group as an index, -1 for none. Throws for ids used twice, for members that are
    // missing or in two groups, and for a cycle through parents and groups together, which the
    // outliner's organizational membership could hide.
    static auto FindGroupParents( const eastl::vector<ActorRecord> &records, core::i32 version, ankerl::unordered_dense::map<core::u64, core::usize> &fileActors ) -> eastl::vector<core::i32> {
        eastl::vector<core::i32> groupParents( records.size(), -1 );

        for ( core::usize index{}; index < records.size(); ++index ) {
            const auto &record{ records[index] };

            if ( version >= kActorIDsVersion && !fileActors.emplace( record.mFileID, index ).second ) {
                MKT_THROW_RUNTIME_ERROR( "Duplicate scene entity ID." );
            }

            if ( record.mParent >= 0 && records[record.mParent].mType == ActorType::eGrouping ) {
                MKT_THROW_RUNTIME_ERROR( "Groups cannot be transform parents; use group membership." );
            }
        }

        for ( core::usize index{}; index < records.size(); ++index ) {
            for ( const auto member: records[index].mGroupMembers ) {
                const auto found{ fileActors.find( member ) };

                if ( found == fileActors.end() || found->second == index || groupParents[found->second] != -1 ) {
                    MKT_THROW_RUNTIME_ERROR( "Missing, duplicate or self-referencing group member." );
                }

                groupParents[found->second] = core::as<core::i32>( index );
            }
        }

        // Kahn's topological sort: an actor is ready once its parent and its group are; what never
        // gets ready is in a cycle.
        eastl::vector<eastl::vector<core::usize>> dependents( records.size() );
        eastl::vector<core::u32> dependencies( records.size(), 0 );
        eastl::vector<core::usize> ready{};

        for ( core::usize index{}; index < records.size(); ++index ) {
            for ( const auto parent: { records[index].mParent, groupParents[index] } ) {
                if ( parent >= 0 ) {
                    dependents[parent].push_back( index );
                    ++dependencies[index];
                }
            }

            if ( dependencies[index] == 0 ) {
                ready.push_back( index );
            }
        }

        core::usize visited{};

        while ( !ready.empty() ) {
            const auto index{ ready.back() };
            ready.pop_back();
            ++visited;

            for ( const auto child: dependents[index] ) {
                if ( --dependencies[child] == 0 ) {
                    ready.push_back( child );
                }
            }
        }

        if ( visited != records.size() ) {
            MKT_THROW_RUNTIME_ERROR( "Cyclic group hierarchy." );
        }

        return groupParents;
    }

    auto World::LoadActorDocument( const YAML::Node &data, const filesystem::Path &sourcePath,
        const eastl::vector<material::MaterialHandle> *retainedMaterials, ActorDocumentMode mode,
        Actor *parent, const eastl::optional<core::float4x4> &rootTransform, eastl::vector<core::u64> *createdRoots, const eastl::span<const core::u64> ids ) -> Actor * {
        MKT_BEGIN_PROFILER();

        // Prefabs and cells join the live scene; only a replace clears it.
        const bool append{ mode != ActorDocumentMode::eReplace };

        // A scene or cell keeps its saved entity IDs, so a Play snapshot or a reload resolves
        // the same actors ( editor selection, cell references ). A prefab can be placed many
        // times, so its actors take fresh IDs. Files older than version 5 store no IDs.
        const bool keepFileIDs{ mode != ActorDocumentMode::ePrefab };

        if ( mLoadingActorArchive ) {
            MKT_THROW_RUNTIME_ERROR( "Actor archives cannot be instantiated recursively during reconstruction." );
        }

        eastl::vector<core::u64> createdActors{};
        AnimatorArchive animators{};

        try {
            // Everything is read and checked before the live scene changes.
            if ( !data.IsMap() || !data["Scene"] || !data["Objects"].IsSequence() ) {
                MKT_THROW_RUNTIME_ERROR( "Scene requires Scene and Objects fields." );
            }

            const auto version{ data["Version"].as<core::i32>( 1 ) };

            if ( version < 1 || version > kSceneDocumentVersion ) {
                MKT_THROW_RUNTIME_ERROR( "Unsupported scene version." );
            }

            ActorMaterialFiles materialFiles{ sourcePath };
            materialFiles.SetRetainedMaterials( retainedMaterials );
            materialFiles.SetSharedMaterialAssets( append );
            const auto materials{ ReadMaterialTable( data, version, materialFiles ) };

            const auto name{ data["Scene"].as<std::string>() };
            const auto environmentSource{ data["EnvironmentLightingSource"].as<core::i32>( 0 ) };
            const auto atmosphereSettings{ DeserializeAtmosphere( data["Atmosphere"] ) };
            // Older scene files keep the established ACES default.
            const auto toneMapping{ data["ToneMapping"].as<core::i32>( 0 ) };

            if ( toneMapping < 0 || toneMapping >= static_cast<core::i32>( renderer::ToneMapper::eCount ) ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid scene tone-mapping operator" );
            }

            if ( environmentSource < 0 || environmentSource > static_cast<core::i32>( EnvironmentLightingSource::eAtmosphere ) ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid environment lighting source." );
            }

            eastl::vector<ActorRecord> records{};

            for ( const auto &object: data["Objects"] ) {
                ReadActors( object, -1, 0, version, materialFiles, materials, animators, records );
            }

            ankerl::unordered_dense::map<core::u64, core::usize> fileActors{};
            const auto groupParents{ FindGroupParents( records, version, fileActors ) };

            if ( !append ) {
                SetState( WorldState::eIdle );
                Clear();
                SetEnvironmentLightingSource( core::as<EnvironmentLightingSource>( environmentSource ) );
                SetAtmosphereSettings( atmosphereSettings );
                SetToneMapping( core::as<renderer::ToneMapper>( toneMapping ) );
                SetPartitionSettings( WorldPartitionSettings::Deserialize( data["WorldPartition"] ) );
                SetPhysicsSettings( DeserializePhysicsSettings( data["Physics"] ) );
                SetGameRules( DeserializeGameRules( data ) );
                SetName( name.c_str() );
            }

            // Scripts must not execute while siblings and cross-references are incomplete.
            // The script system loads them on the next world update after reconstruction.
            mLoadingActorArchive = true;
            createdActors.reserve( records.size() );
            bool hasMainCamera{};

            if ( append ) {
                for ( const auto handle: mRegistry.view<CameraComponent>() ) {
                    hasMainCamera |= mRegistry.get<CameraComponent>( handle ).IsMainCamera();
                }
            }

            eastl::vector<Actor *> actors{};
            actors.reserve( records.size() );

            for ( const auto &record: records ) {
                ActorCreateInfo info{};
                info.mName = record.mName;
                info.mEntityType = record.mType;
                info.mRoot = record.mParent < 0 ? nullptr : actors.at( record.mParent );
                info.mGuid = keepFileIDs ? record.mFileID : actors.size() < ids.size() ? ids[actors.size()] : 0;
                auto *actor{ CreateActorDefault( info ) };

                actors.push_back( actor );
                createdActors.push_back( actor->GetComponent<TagComponent>().GetGuid() );

                ComponentTarget target{ .mWorld = *this, .mActor = *actor, .mAnimators = animators, .mHasMainCamera = hasMainCamera, .mAppending = append };

                for ( const auto &install: record.mComponents ) {
                    install( target );
                }
            }

            // References may point forward in the document, so reconnect only after allocation. A
            // cell keeps references to actors loaded outside it ( always-loaded actors, other
            // cells ); anything else outside the document is gone.
            const ActorReferenceMap find{ [&]( core::u64 id ) -> core::u64 {
                if ( const auto found{ fileActors.find( id ) }; found != fileActors.end() ) {
                    return actors[found->second]->GetComponent<TagComponent>().GetGuid();
                }

                return mode == ActorDocumentMode::eCell && id != 0 && FindByID( id ) ? id : 0;
            } };
            const ActorReferenceMap require{ [&]( core::u64 id ) -> core::u64 {
                const auto found{ find( id ) };

                if ( id != 0 && found == 0 ) {
                    MKT_THROW_RUNTIME_ERROR( "Physics component references a missing entity." );
                }

                return found;
            } };

            for ( auto *actor: actors ) {
                ActorReferences references{ .mWorld = *this, .mActor = *actor, .mFind = find, .mRequire = require };

                for ( const auto &serializer: ComponentSerializers::Get().GetFileOrder() ) {
                    if ( serializer.mReconnect ) {
                        serializer.mReconnect( references );
                    }
                }
            }

            for ( core::usize index{}; index < records.size(); ++index ) {
                if ( groupParents[index] >= 0 ) {
                    const auto actorID{ actors[index]->GetComponent<TagComponent>().GetGuid() };
                    const auto groupID{ actors[groupParents[index]]->GetComponent<TagComponent>().GetGuid() };
                    SetActorGroup( actorID, groupID );

                    if ( GetActorGroup( actorID ) != groupID ) {
                        MKT_THROW_RUNTIME_ERROR( "Cannot restore group membership." );
                    }
                }
            }

            Actor *root{ actors.empty() ? nullptr : actors.front() };

            if ( createdRoots ) {
                for ( core::usize index{}; index < records.size(); ++index ) {
                    if ( records[index].mParent < 0 ) {
                        createdRoots->push_back( actors[index]->GetComponent<TagComponent>().GetGuid() );
                    }
                }
            }

            if ( mode == ActorDocumentMode::ePrefab ) {
                root = actors[fileActors.at( data["PrefabRoot"].as<core::u64>() )];
                const auto rootID{ root->GetComponent<TagComponent>().GetGuid() };

                if ( parent && !ReparentActor( rootID, parent->GetComponent<TagComponent>().GetGuid() ) ) {
                    MKT_THROW_RUNTIME_ERROR( "Cannot parent the prefab instance." );
                }

                if ( rootTransform ) {
                    root->GetComponent<TransformComponent>().SetTransform( *rootTransform );
                }

                root->AddComponent<PrefabInstanceComponent>( sourcePath, name.c_str() );

                // Other machines make it with the same ids.
                if ( root->HasComponent<NetworkActorComponent>() ) {
                    root->GetComponent<NetworkActorComponent>().mPrefabActors = createdActors;
                }
            }
            else {
                for ( auto *actor: actors ) {
                    if ( actor->HasComponent<NetworkActorComponent>() ) {
                        actor->GetComponent<NetworkActorComponent>().mIsInScene = true;
                    }
                }
            }

            UpdateWorldTransformations();

            // A scene that changed engine gets its new world on the next update, which
            // synchronizes then; the old one must not take ( and warn about ) these actors.
            if ( mPhysics && mPhysics->Serves( GetPhysicsSettings() ) ) {
                mPhysics->Synchronize();
            }

            mLoadingActorArchive = false;
            return root;
        } catch ( const std::exception &error ) {
            // Only actors created by this import are removed, including logical group members.
            // Reverse order keeps component teardown independent of archive parent ordering.
            for ( auto it{ createdActors.rbegin() }; it != createdActors.rend(); ++it ) {
                ( void )DestroyActorSingle( *it );
            }

            animators.Discard( *this );
            mLoadingActorArchive = false;
            MKT_CORE_LOGGER_ERROR( "Cannot load actor archive '{}': {}", sourcePath.GetC_Str(), error.what() );
            throw;
        }
    }

    auto World::Deserialize( const filesystem::Path &filename ) -> void {
        MKT_BEGIN_PROFILER();

        if ( filename.IsEmpty() || !std::filesystem::is_regular_file( filename.GetPathTyped<std::filesystem::path>() ) ) {
            MKT_THROW_RUNTIME_ERROR( "Scene file does not exist." );
        }

        SetSourcePath( filename );
        Deserialize( filesystem::FileHandle::New( filename ) );
    }

    auto World::Deserialize( filesystem::FileHandle file ) -> void {
        MKT_BEGIN_PROFILER();

        if ( file.IsEmpty() ) {
            return;
        }

        constexpr core::usize kMaximumWorldBytes{ 1024ull * 1024 * 1024 };
        auto data{ YAML::Load( file->GetDecodedContents( kMaximumWorldBytes ).c_str() ) };

        // With a current cook, the streamed hierarchies stay in their cell files until a
        // streaming source comes near ( WorldPartition::Build, Update ).
        mCookedCells.reset();

        if ( sCookedCellsEnabled.load( std::memory_order_relaxed ) && WorldPartitionSettings::Deserialize( data["WorldPartition"] ).mEnabled ) {
            if ( auto cooked{ WorldPartition::ReadCooked( file->GetPath(), WorldPartition::GetSignature( data ) ) } ) {
                ankerl::unordered_dense::set<core::u64> streamed{};

                for ( const auto &cell: cooked->mCells ) {
                    streamed.insert( cell.mRoots.begin(), cell.mRoots.end() );
                }

                YAML::Node kept{ YAML::NodeType::Sequence };

                for ( const auto &record: data["Objects"] ) {
                    if ( !streamed.contains( record["ID"].as<core::u64>( 0 ) ) ) {
                        kept.push_back( record );
                    }
                }

                data["Objects"] = kept;
                mCookedCells = eastl::move( cooked );
            }
        }

        if ( data["RelativeAssetPaths"].as<bool>( false ) ) {
            ConvertSceneAssetPaths( data, file->GetPath(), false );
        }

        ( void )LoadActorDocument( data, file->GetPath(), nullptr, ActorDocumentMode::eReplace );
        SetCompressionEnabled( file->GetCompression() == filesystem::FileCompression::eZstd );
    }

    auto World::LoadCell( const ActorArchive &cell ) -> eastl::vector<core::u64> {
        MKT_BEGIN_PROFILER();
        const WorldPreviewPause pause{ *this };

        eastl::vector<core::u64> roots{};
        ( void )LoadActorDocument( cell.mDocument, cell.mSourcePath, &cell.mMaterials, ActorDocumentMode::eCell, nullptr, {}, &roots );
        return roots;
    }

    auto World::ReadSceneDocument( const filesystem::Path &path ) -> YAML::Node {
        MKT_BEGIN_PROFILER();

        if ( path.IsEmpty() || !std::filesystem::is_regular_file( path.GetPathTyped<std::filesystem::path>() ) ) {
            MKT_THROW_RUNTIME_ERROR( std::string{ "Scene file " } + path.GetC_Str() + " does not exist." );
        }

        // As Deserialize reads it, whole: a scene added at runtime has no cooked cells.
        constexpr core::usize kMaximumWorldBytes{ 1024ull * 1024 * 1024 };
        const auto file{ filesystem::FileHandle::New( path ) };
        auto document{ YAML::Load( file->GetDecodedContents( kMaximumWorldBytes ).c_str() ) };

        if ( document["RelativeAssetPaths"].as<bool>( false ) ) {
            ConvertSceneAssetPaths( document, path, false );
        }

        return document;
    }

    auto World::AddScene( const YAML::Node &document, const filesystem::Path &path, bool applySettings ) -> eastl::vector<core::u64> {
        MKT_BEGIN_PROFILER();

        if ( !document.IsMap() || !document["Objects"].IsSequence() ) {
            MKT_THROW_RUNTIME_ERROR( std::string{ path.GetC_Str() } + " is not a scene file." );
        }

        // Saved ids are kept, so references inside the scene hold; two scenes loaded together
        // must not share one ( the editor gives every actor a random 64-bit id ).
        const auto clash = [&]( auto &&self, const YAML::Node &objects ) -> core::u64 {
            for ( const auto &object: objects ) {
                if ( const auto id{ object["ID"].as<core::u64>( 0 ) }; id != 0 && FindByID( id ) ) {
                    return id;
                }

                if ( const auto children{ object["Children"] }; children && children.IsSequence() ) {
                    if ( const auto id{ self( self, children ) } ) {
                        return id;
                    }
                }
            }

            return 0;
        };

        if ( const auto id{ clash( clash, document["Objects"] ) } ) {
            MKT_THROW_RUNTIME_ERROR( std::string{ path.GetC_Str() } + " has actor " + std::to_string( id ) + ", which a loaded scene already has: two scenes loaded together need different actor ids." );
        }

        eastl::vector<core::u64> roots{};
        ( void )LoadActorDocument( document, path, nullptr, ActorDocumentMode::eCell, nullptr, {}, &roots );

        if ( applySettings ) {
            // As LoadActorDocument applies them when it replaces the scene, without the Clear,
            // which would end every behaviour session.
            const core::i32 environment{ document["EnvironmentLightingSource"].as<core::i32>( 0 ) };
            const core::i32 toneMapping{ document["ToneMapping"].as<core::i32>( 0 ) };

            if ( environment >= 0 && environment <= static_cast<core::i32>( EnvironmentLightingSource::eAtmosphere ) ) {
                SetEnvironmentLightingSource( core::as<EnvironmentLightingSource>( environment ) );
            }

            if ( toneMapping >= 0 && toneMapping < static_cast<core::i32>( renderer::ToneMapper::eCount ) ) {
                SetToneMapping( core::as<renderer::ToneMapper>( toneMapping ) );
            }

            SetAtmosphereSettings( DeserializeAtmosphere( document["Atmosphere"] ) );
            SetPartitionSettings( WorldPartitionSettings::Deserialize( document["WorldPartition"] ) );
            SetPhysicsSettings( DeserializePhysicsSettings( document["Physics"] ) );
            SetGameRules( DeserializeGameRules( document ) );
            SetName( document["Scene"].as<std::string>( "" ).c_str() );
        }

        return roots;
    }

    auto World::InstantiateHierarchy( const ActorArchive &archive, Actor *parent,
        const eastl::optional<core::float4x4> &rootTransform, const eastl::span<const core::u64> ids ) -> Actor * {
        if ( parent && FindByID( parent->GetComponent<TagComponent>().GetGuid() ) != parent ) {
            MKT_THROW_INVALID_ARGUMENT( "Prefab parent belongs to another world." );
        }

        // Validate mutable archive data at the public boundary before touching the world.
        auto checked{ archive };
        checked.RebuildMetadata();
        auto document{ YAML::Clone( archive.mDocument ) };
        document["PrefabRoot"] = checked.mRootActorID;
        return LoadActorDocument( document, archive.mSourcePath, &archive.mMaterials, ActorDocumentMode::ePrefab, parent, rootTransform, nullptr, ids );
    }

    auto ActorArchive::GetStorageDocument( const filesystem::Path &filename ) const -> YAML::Node {
        auto document{ YAML::Clone( mDocument ) };
        ActorMaterialFiles materials{ filename, true };
        const auto resolve = [&]( auto &&self, YAML::Node node ) -> void {
            if ( node.IsMap() ) {
                for ( const auto &entry: node ) {
                    const auto key{ entry.first.as<std::string>() };

                    if ( key == "MaterialPath" ) {
                        const auto text{ entry.second.as<std::string>() };

                        if ( text.starts_with( kRetainedMaterialPrefix ) ) {
                            const auto index{ std::stoull( text.substr( kRetainedMaterialPrefix.size() ) ) };

                            if ( index >= mMaterials.size() ) {
                                MKT_THROW_RUNTIME_ERROR( "Missing retained prefab material." );
                            }

                            node[key] = materials.Save( mMaterials[index] ).GetC_Str();
                        }
                    }
                    else {
                        self( self, entry.second );
                    }
                }
            }
            else if ( node.IsSequence() ) {
                for ( auto entry: node ) {
                    self( self, entry );
                }
            }
        };

        resolve( resolve, document );
        World::ConvertSceneAssetPaths( document, filename, true );
        document["RelativeAssetPaths"] = true;
        return document;
    }

    // The actors a duplicate of @p root covers: what is below it, and the members of its groups.
    static auto CollectHierarchy( const World &world, const Actor &root ) -> ankerl::unordered_dense::set<core::u64> {
        ankerl::unordered_dense::set<core::u64> covered{};
        eastl::vector<core::u64> pending{ root.GetComponent<TagComponent>().GetGuid() };

        while ( !pending.empty() ) {
            const auto id{ pending.back() };
            pending.pop_back();
            const auto *actor{ world.FindByID( id ) };

            if ( !actor || !covered.insert( id ).second ) {
                continue;
            }

            for ( const auto child: actor->GetComponent<RelationComponent>().GetChildren() ) {
                pending.push_back( child );
            }

            if ( actor->HasComponent<GroupComponent>() ) {
                for ( const auto member: actor->GetComponent<GroupComponent>().GetChildren() ) {
                    pending.push_back( member );
                }
            }
        }

        return covered;
    }

    auto World::DuplicateActor( Actor *other ) -> Actor * {
        MKT_BEGIN_PROFILER();
        const WorldPreviewPause pause{ *this };

        if ( !other || other->mRegistry != &mRegistry || !other->IsValid() ) {
            return nullptr;
        }

        const auto parentID{ other->GetComponent<RelationComponent>().GetParent() };
        Actor *parent{ parentID ? FindByID( *parentID ) : nullptr };
        ankerl::unordered_dense::map<core::u64, core::u64> animatorIDs{};
        ankerl::unordered_dense::map<core::u64, core::u64> actorIDs{};// source to copy

        // Capture the original closure before creating anything. A grouped member may retain a
        // transform parent that is also being cloned; temporary new children must not be mistaken
        // for additional source actors.
        const auto sources{ CollectHierarchy( *this, *other ) };

        const auto duplicate{ [&]( auto &&self, Actor *source, Actor *root ) -> Actor * {
            const auto sourceID{ source->GetComponent<TagComponent>().GetGuid() };

            if ( const auto found{ actorIDs.find( sourceID ) }; found != actorIDs.end() ) {
                return FindByID( found->second );
            }

            ActorCreateInfo info{};
            info.mName = source->GetComponent<TagComponent>().GetTag();
            info.mRoot = root;
            info.mEntityType = source->GetType();

            Actor *result{ CreateActorDefault( info ) };
            const core::u64 id{ result->GetComponent<TagComponent>().GetGuid() };

            try {
                actorIDs.emplace( sourceID, id );
                ComponentCopy copy{ .mWorld = *this, .mSource = *source, .mResult = *result, .mAnimatorIDs = animatorIDs };

                for ( const auto &serializer: ComponentSerializers::Get().GetStageOrder() ) {
                    if ( serializer.mCopy ) {
                        serializer.mCopy( copy );
                    }
                }

                const auto children{ source->GetComponent<RelationComponent>().GetChildren() };

                for ( const core::u64 child: children ) {
                    if ( auto *actor{ sources.contains( child ) ? FindByID( child ) : nullptr } ) {
                        self( self, actor, result );
                    }
                }

                if ( source->HasComponent<GroupComponent>() ) {
                    const auto members{ source->GetComponent<GroupComponent>().GetChildren() };

                    for ( const auto member: members ) {
                        if ( auto *actor{ FindByID( member ) } ) {
                            // Keep an external transform parent until all internal IDs can be remapped.
                            self( self, actor, FindByID( actor->GetComponent<RelationComponent>().GetParent().value_or( 0 ) ) );
                        }
                    }
                }

                return result;
            } catch ( ... ) {
                ( void )DestroyActorSingle( id );
                throw;
            }
        } };

        try {
            auto *result{ duplicate( duplicate, other, parent ) };

            // References inside the hierarchy follow the copies; those outside stay.
            const ActorReferenceMap find{ [&]( core::u64 id ) -> core::u64 {
                const auto found{ actorIDs.find( id ) };
                return found == actorIDs.end() ? id : found->second;
            } };

            for ( const auto &[source, destination]: actorIDs ) {
                const auto originalParent{ FindByID( source )->GetComponent<RelationComponent>().GetParent().value_or( 0 ) };

                if ( const auto found{ actorIDs.find( originalParent ) }; found != actorIDs.end() ) {
                    ( void )ReparentActor( destination, found->second );
                }

                ActorReferences references{ .mWorld = *this, .mActor = *FindByID( destination ), .mFind = find, .mRequire = find };

                for ( const auto &serializer: ComponentSerializers::Get().GetFileOrder() ) {
                    if ( serializer.mReconnect ) {
                        serializer.mReconnect( references );
                    }
                }
            }

            for ( const auto &[source, destination]: actorIDs ) {
                if ( const auto originalGroup{ GetActorGroup( source ) } ) {
                    SetActorGroup( destination, find( originalGroup ) );
                }
            }

            return result;
        } catch ( ... ) {
            for ( const auto &[source, destination]: actorIDs ) {
                ( void )DestroyActorSingle( destination );
            }

            throw;
        }
    }
}// namespace mikoto::scene
