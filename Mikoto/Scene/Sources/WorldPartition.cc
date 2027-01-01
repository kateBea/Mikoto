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

#include <chrono>
#include <cmath>
#include <filesystem>
#include <limits>
#include <string_view>

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <Core/Exception.hh>
#include <Core/String.hh>
#include <Filesystem/File.hh>
#include <Logging/Logger.hh>
#include <Threading/TaskService.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/Utility.hh>
#include <Scene/World.hh>
#include <Scene/PrefabLinks.hh>
#include <Scene/WorldPartition.hh>

namespace mikoto::scene {

    // Cooked cells: one scene-format document per cell and an index beside them.
    static constexpr core::i32 kCookVersion{ 2 };
    static constexpr std::string_view kCookDirectorySuffix{ ".cells" };
    static constexpr std::string_view kCookIndexName{ "cells.mktcells" };
    static constexpr core::usize kMaximumCellBytes{ 1024ull * 1024 * 1024 };

    // Cell files read at once; more wait, nearest first.
    static constexpr core::usize kMaximumCellReads{ 4 };

    // How far past its cell's edge a hierarchy goes before it changes cell, in cell sizes: one
    // that walks along an edge does not change cell at every step ( 8 m for 256 m cells ).
    static constexpr core::f64 kCellMargin{ 1.0 / 32.0 };

    // FNV-1a, 64 bit ( Fowler, Noll, Vo ): h = ( h xor byte ) * prime, per byte.
    static constexpr core::u64 kSignatureSeed{ 0xcbf29ce484222325ull };
    static constexpr core::u64 kSignaturePrime{ 0x100000001b3ull };

    // =================================================
    // Settings and coordinates
    // =================================================

    auto WorldPartitionSettings::Sanitize() -> void {
        mCellSize = eastl::max( mCellSize, kMinimumCellSize );
        mLoadRadius = eastl::max( mLoadRadius, 0.0 );
        mUnloadRadius = eastl::max( mUnloadRadius, mLoadRadius );
        mCellsPerFrame = eastl::max( mCellsPerFrame, 1u );
        mFarRadius = eastl::max( mFarRadius, 0.0 );
    }

    auto WorldPartitionSettings::Serialize( yaml::Emitter &out ) const -> void {
        out << yaml::kBeginMap;
        out << yaml::kKey << "Enabled" << yaml::kValue << mEnabled;
        out << yaml::kKey << "CellSize" << yaml::kValue << mCellSize;
        out << yaml::kKey << "LoadRadius" << yaml::kValue << mLoadRadius;
        out << yaml::kKey << "UnloadRadius" << yaml::kValue << mUnloadRadius;
        out << yaml::kKey << "CellsPerFrame" << yaml::kValue << mCellsPerFrame;
        out << yaml::kKey << "FarCards" << yaml::kValue << mFarCardsEnabled;
        out << yaml::kKey << "FarRadius" << yaml::kValue << mFarRadius;
        out << yaml::kEndMap;
    }

    auto WorldPartitionSettings::Deserialize( const yaml::Node &node ) -> WorldPartitionSettings {
        WorldPartitionSettings settings{};

        if ( !node || !node.IsMap() ) {
            return settings;
        }

        settings.mEnabled = node["Enabled"].as<bool>( settings.mEnabled );
        settings.mCellSize = node["CellSize"].as<core::f64>( settings.mCellSize );
        settings.mLoadRadius = node["LoadRadius"].as<core::f64>( settings.mLoadRadius );
        settings.mUnloadRadius = node["UnloadRadius"].as<core::f64>( settings.mUnloadRadius );
        settings.mCellsPerFrame = node["CellsPerFrame"].as<core::u32>( settings.mCellsPerFrame );
        settings.mFarCardsEnabled = node["FarCards"].as<bool>( settings.mFarCardsEnabled );
        settings.mFarRadius = node["FarRadius"].as<core::f64>( settings.mFarRadius );
        settings.Sanitize();

        return settings;
    }

    auto CellCoordinates::Of( const core::double3 &position, const core::f64 cellSize ) -> CellCoordinates {
        return {
            .mX = static_cast<core::i32>( std::floor( position.x / cellSize ) ),
            .mZ = static_cast<core::i32>( std::floor( position.z / cellSize ) ),
        };
    }

    auto CellCoordinates::DistanceTo( const core::double3 &position, const core::f64 cellSize ) const -> core::f64 {
        // Distance to a rectangle: the offset past each edge, zero between the edges.
        const auto minimumX{ static_cast<core::f64>( mX ) * cellSize };
        const auto minimumZ{ static_cast<core::f64>( mZ ) * cellSize };
        const auto dx{ eastl::max( { minimumX - position.x, 0.0, position.x - ( minimumX + cellSize ) } ) };
        const auto dz{ eastl::max( { minimumZ - position.z, 0.0, position.z - ( minimumZ + cellSize ) } ) };

        return std::sqrt( dx * dx + dz * dz );
    }

    auto CellCoordinates::GetKey() const -> core::u64 {
        return ( static_cast<core::u64>( static_cast<core::u32>( mX ) ) << 32 ) | static_cast<core::u32>( mZ );
    }

    // =================================================
    // Which hierarchies stream
    // =================================================

    // Components that make a hierarchy global: it is used from anywhere ( cameras, scripts,
    // players, listeners, environment, screen-space effects ) or links to other actors
    // ( joints, vehicles, ragdolls, mixers ), which a cell could not keep loaded together.
    template<typename... Components>
    static auto HasAny( const entt::registry &registry, entt::entity entity ) -> bool {
        return registry.any_of<Components...>( entity );
    }

    // What moves while playing ( dynamic or kinematic bodies, soft bodies, cloth ) stays loaded
    // by default, as Unreal keeps moving actors out of World Partition's spatial grid. Marked
    // Spatial it streams, and follows the cells it crosses.
    static auto MovesWhilePlaying( const entt::registry &registry, const entt::entity entity ) -> bool {
        const auto *body{ registry.try_get<RigidBodyComponent>( entity ) };
        return ( body && !body->IsBodyType( RigidBodyComponent::BodyType::eStatic ) ) || registry.any_of<SoftBodyComponent, ClothComponent>( entity );
    }

    // A directional light has no place: it lights every cell, and the sky follows it as the sun.
    static auto LightsEveryCell( const entt::registry &registry, const entt::entity entity ) -> bool {
        const auto *light{ registry.try_get<LightComponent>( entity ) };
        return light && light->GetActiveType() == renderer::LightType::eDirectional;
    }

    static auto IsGlobal( const entt::registry &registry, const entt::entity entity ) -> bool {
        if ( MovesWhilePlaying( registry, entity ) || LightsEveryCell( registry, entity ) ) {
            return true;
        }

        bool joint{};

        ForEachJointComponent( [&]<typename T>( const char * ) {
            joint |= registry.all_of<T>( entity );
        } );

        return joint || HasAny<CameraComponent, BehaviourComponent, CharacterControllerComponent, RagdollComponent, VehicleComponent,
            VehicleWheelComponent, BridgeSegmentComponent, AudioListenerComponent, AudioMixerComponent, AudioMixerGroupComponent, MusicComponent, EchoAreaComponent,
            SkyLightComponent, CloudComponent, FogComponent, WaterRenderComponent, WaterSimulationComponent,
            LandscapeComponent, WindAreaComponent, PostProcessVolumeComponent, PostProcessMaterialComponent, TextureRenderComponent,
            CanvasComponent, GroupComponent>( registry, entity );
    }

    // Content a cell is for: what is drawn, collided with or lit.
    static auto IsSpatialContent( const entt::registry &registry, const entt::entity entity ) -> bool {
        return HasCollider( registry, entity ) ||
               HasAny<MeshComponent, LightComponent, particles::ParticleSimulatorComponent, TextComponent, AudioSourceComponent, VideoComponent, GroomComponent>( registry, entity );
    }

    auto WorldPartition::IsSpatiallyLoaded( const World &world, const Actor &root ) -> bool {
        const auto &registry{ world.GetRegistry() };

        if ( const auto *streaming{ registry.try_get<StreamingComponent>( root.Get() ) } ) {
            switch ( streaming->GetPolicy() ) {
                case StreamingPolicy::eSpatial:
                    return true;
                case StreamingPolicy::eAlwaysLoaded:
                    return false;
                default:
                    break;
            }
        }

        // Automatic: the whole hierarchy must be local, and hold something spatial.
        bool spatial{};
        eastl::vector<const Actor *> pending{ &root };

        while ( !pending.empty() ) {
            const auto *actor{ pending.back() };
            pending.pop_back();

            if ( IsGlobal( registry, actor->Get() ) ) {
                return false;
            }

            spatial |= IsSpatialContent( registry, actor->Get() );

            for ( const auto child: actor->GetComponent<RelationComponent>().GetChildren() ) {
                if ( const auto *found{ world.FindByID( child ) } ) {
                    pending.push_back( found );
                }
            }
        }

        return spatial;
    }

    auto WorldPartition::GetSources( const World &world ) -> eastl::vector<core::double3> {
        const auto &registry{ world.GetRegistry() };
        eastl::vector<core::double3> sources{};

        for ( auto [entity, camera, transform]: registry.view<CameraComponent, TransformComponent>().each() ) {
            if ( camera.IsMainCamera() ) {
                sources.push_back( transform.GetWorldPosition() );
            }
        }

        for ( auto [entity, character, transform]: registry.view<CharacterControllerComponent, TransformComponent>().each() ) {
            sources.push_back( transform.GetWorldPosition() );
        }

        // Without a camera or a player, stream around the world's origin rather than nothing.
        if ( sources.empty() ) {
            sources.push_back( world.GetOrigin() );
        }

        return sources;
    }

    // =================================================
    // Streaming
    // =================================================

    auto WorldPartition::GetDistance( const Cell &cell, eastl::span<const core::double3> sources ) const -> core::f64 {
        auto distance{ std::numeric_limits<core::f64>::max() };

        for ( const auto &source: sources ) {
            distance = eastl::min( distance, cell.mCoordinates.DistanceTo( source, mSettings.mCellSize ) );
        }

        return distance;
    }

    struct CellRoots {
        CellCoordinates mCoordinates{};
        eastl::vector<core::u64> mRoots{};
    };

    // The streamed roots by the cell their root stands in. A hierarchy stays whole: a long
    // object spanning cells loads with the cell of its root.
    static auto GroupRoots( const World &world, const core::f64 cellSize ) -> ankerl::unordered_dense::map<core::u64, CellRoots> {
        ankerl::unordered_dense::map<core::u64, CellRoots> cells{};

        for ( const auto *root: world.GetRootActors() ) {
            if ( !WorldPartition::IsSpatiallyLoaded( world, *root ) ) {
                continue;
            }

            const auto coordinates{ CellCoordinates::Of( root->GetComponent<TransformComponent>().GetWorldPosition(), cellSize ) };
            auto &cell{ cells[coordinates.GetKey()] };
            cell.mCoordinates = coordinates;
            cell.mRoots.push_back( root->GetComponent<TagComponent>().GetGuid() );
        }

        return cells;
    }

    auto WorldPartition::CollectFarGroves( const World &world ) -> FarGroves {
        auto settings{ world.GetPartitionSettings() };
        settings.Sanitize();

        // What moves doesn't stand where its picture would.
        eastl::vector<core::u64> roots{};

        for ( const auto *root: world.GetRootActors() ) {
            if ( IsSpatiallyLoaded( world, *root ) && !MovesWhilePlaying( world.GetRegistry(), root->Get() ) ) {
                roots.push_back( root->GetComponent<TagComponent>().GetGuid() );
            }
        }

        return FarGroves::Collect( world, roots, settings.mCellSize );
    }

    auto WorldPartition::Build( World &world, eastl::span<const core::double3> sources ) -> void {
        MKT_BEGIN_PROFILER();

        Clear();
        mSettings = world.GetPartitionSettings();
        mSettings.Sanitize();
        world.UpdateWorldTransformations();

        const auto &cooked{ world.GetCookedCells() };

        if ( mSettings.mFarCardsEnabled ) {
            mFarDirectory = GetCookDirectory( world.GetSourcePath() );
            mFarGroves = cooked ? FarGroves::Load( mFarDirectory ) : CollectFarGroves( world );
            ++mFarGrovesRevision;
        }

        // A cooked scene was loaded without its streamed hierarchies: every cell starts on disk.
        if ( cooked ) {
            for ( const auto &source: cooked->mCells ) {
                auto &cell{ mCells[source.mCoordinates.GetKey()] };
                cell.mCoordinates = source.mCoordinates;
                cell.mFile = source.mFile;
                cell.mRootCount = source.mRoots.size();
            }

            mBuilt = true;
            UpdateStatistics();
            MKT_CORE_LOGGER_INFO( "World partition: {} cooked cells, {} streamed hierarchies.", mCells.size(), mStatistics.mStreamedActors );
            return;
        }

        // Archive every cell, then destroy the far ones; the near ones stay as they are.
        for ( auto &[key, source]: GroupRoots( world, mSettings.mCellSize ) ) {
            auto &cell{ mCells[key] };
            cell.mCoordinates = source.mCoordinates;
            cell.mArchive = world.CaptureCell( source.mRoots );
            cell.mRootCount = source.mRoots.size();
            cell.mLoaded = true;

            for ( const auto root: source.mRoots ) {
                Join( world, source.mCoordinates, root, false );
            }
        }

        for ( auto &[key, cell]: mCells ) {
            if ( GetDistance( cell, sources ) > mSettings.mLoadRadius ) {
                Unload( world, cell );
            }
        }

        mBuilt = true;
        UpdateStatistics();
        MKT_CORE_LOGGER_INFO( "World partition: {} cells, {} streamed hierarchies.", mCells.size(), mStatistics.mStreamedActors );
    }

    auto WorldPartition::BeginRead( Cell &cell ) -> void {
        auto read{ eastl::make_shared<CellRead>() };
        cell.mRead = read;

        // Parsing and path conversion only: no world access, so any worker may run it.
        auto task{ [read, file = cell.mFile] {
            try {
                const auto handle{ filesystem::FileHandle::New( file ) };
                read->mArchive.mDocument = core::YamlParser::Parse( handle->GetDecodedContents( kMaximumCellBytes ) );
                read->mArchive.mSourcePath = file.ToAbsolute();

                if ( read->mArchive.mDocument["RelativeAssetPaths"].as<bool>( false ) ) {
                    World::ConvertSceneAssetPaths( read->mArchive.mDocument, read->mArchive.mSourcePath, false );
                    read->mArchive.mDocument["RelativeAssetPaths"] = false;
                }
            } catch ( const std::exception &error ) {
                read->mError = error.what();
            }

            read->mDone.store( true, std::memory_order_release );
        } };

        if ( auto *tasks{ threading::TaskService::GetPtr() } ) {
            tasks->ExecuteWorkerTask( eastl::move( task ) );
        }
        else {
            task();
        }
    }

    auto WorldPartition::FinishReads() -> void {
        for ( auto &[key, cell]: mCells ) {
            if ( !cell.mRead || !cell.mRead->mDone.load( std::memory_order_acquire ) ) {
                continue;
            }

            // An unreadable cell stays unloaded; the world keeps running without it.
            if ( !cell.mRead->mError.empty() ) {
                MKT_CORE_LOGGER_ERROR( "World partition: cell ( {}, {} ) could not be read: {}", cell.mCoordinates.mX, cell.mCoordinates.mZ, cell.mRead->mError.c_str() );
                cell.mRootCount = 0;
            }
            else {
                cell.mArchive = eastl::move( cell.mRead->mArchive );
            }

            cell.mRead.reset();
        }
    }

    // A hierarchy that is gone from its first cell must not be made again with it: same ids.
    static auto RemoveHierarchy( ActorArchive &archive, const core::u64 root ) -> void {
        yaml::Node objects{ yaml::NodeType::eSequence };

        for ( const auto &object: archive.mDocument["Objects"] ) {
            if ( object["ID"].as<core::u64>() != root ) {
                objects.push_back( object );
            }
        }

        archive.mDocument["Objects"] = objects;
    }

    auto WorldPartition::Cell::IsEmpty() const -> bool {
        return mRootCount == 0 && mMoved.empty() && mStored.empty() && !mRead;
    }

    auto WorldPartition::Cell::CanLoad() const -> bool {
        return !mLoaded && ( mRootCount > 0 || !mStored.empty() );
    }

    auto WorldPartition::Join( World &world, const CellCoordinates &coordinates, const core::u64 root, const bool moved ) -> void {
        const auto *actor{ world.FindByID( root ) };

        if ( !actor ) {
            return;
        }

        auto &cell{ mCells[coordinates.GetKey()] };
        cell.mCoordinates = coordinates;
        ( moved ? cell.mMoved : cell.mRoots ).push_back( root );

        mMembers[root] = {
            .mCell = coordinates.GetKey(),
            .mRevision = actor->GetComponent<TransformComponent>().GetWorldRevision(),
            .mEntity = actor->Get(),
            .mMoved = moved,
        };
    }

    auto WorldPartition::FollowActors( World &world ) -> void {
        MKT_BEGIN_PROFILER();

        auto &registry{ world.GetRegistry() };
        eastl::vector<core::u64> spawned{};
        eastl::vector<core::u64> removed{};
        eastl::vector<core::u64> crossed{};

        // Actors spawned while playing stay loaded unless they are marked Spatial.
        for ( auto [entity, streaming, relation, tag]: registry.view<StreamingComponent, RelationComponent, TagComponent>().each() ) {
            if ( streaming.GetPolicy() == StreamingPolicy::eSpatial && !relation.HasParent() && !mMembers.contains( tag.GetGuid() ) ) {
                spawned.push_back( tag.GetGuid() );
            }
        }

        // A spawned actor may not have a world position yet.
        if ( !spawned.empty() ) {
            world.UpdateWorldTransformations();
        }

        const auto margin{ kCellMargin * mSettings.mCellSize };

        for ( auto &[root, member]: mMembers ) {
            if ( !registry.valid( member.mEntity ) ) {
                removed.push_back( root );
                continue;
            }

            const auto &transform{ registry.get<TransformComponent>( member.mEntity ) };

            if ( member.mRevision == transform.GetWorldRevision() ) {
                continue;
            }

            member.mRevision = transform.GetWorldRevision();

            if ( mCells.at( member.mCell ).mCoordinates.DistanceTo( transform.GetWorldPosition(), mSettings.mCellSize ) > margin ) {
                crossed.push_back( root );
            }
        }

        // A destroyed actor returns with its first cell; one that had moved is gone for good.
        for ( const auto root: removed ) {
            eastl::erase( mCells.at( mMembers.at( root ).mCell ).mMoved, root );
            mMembers.erase( root );
        }

        for ( const auto root: crossed ) {
            const auto &member{ mMembers.at( root ) };
            auto &cell{ mCells.at( member.mCell ) };

            if ( member.mMoved ) {
                eastl::erase( cell.mMoved, root );
            }
            else {
                eastl::erase( cell.mRoots, root );
                RemoveHierarchy( cell.mArchive, root );
                --cell.mRootCount;
            }

            spawned.push_back( root );
        }

        for ( const auto root: spawned ) {
            const auto &position{ world.FindByID( root )->GetComponent<TransformComponent>().GetWorldPosition() };
            Join( world, CellCoordinates::Of( position, mSettings.mCellSize ), root, true );
        }
    }

    auto WorldPartition::Load( World &world, Cell &cell ) -> void {
        // What cannot load stays out; the world keeps running without it.
        const auto instantiate = [&]( const ActorArchive &archive ) -> eastl::vector<core::u64> {
            try {
                return world.LoadCell( archive );
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "World partition: cell ( {}, {} ) failed to load: {}", cell.mCoordinates.mX, cell.mCoordinates.mZ, error.what() );
                return {};
            }
        };

        if ( cell.mRootCount > 0 ) {
            const auto roots{ instantiate( cell.mArchive ) };

            for ( const auto root: roots ) {
                Join( world, cell.mCoordinates, root, false );
            }

            if ( roots.empty() ) {
                cell.mArchive = {};
                cell.mRootCount = 0;
            }
        }

        for ( const auto &stored: eastl::exchange( cell.mStored, {} ) ) {
            for ( const auto root: instantiate( stored.mArchive ) ) {
                Join( world, cell.mCoordinates, root, true );
            }
        }

        cell.mLoaded = true;
    }

    auto WorldPartition::Unload( World &world, Cell &cell ) -> void {
        // Null for a root a script destroyed or attached to another actor, which it now follows.
        const auto findRoot = [&]( const core::u64 root ) -> const Actor * {
            const auto *actor{ world.FindByID( root ) };
            return actor && !actor->GetComponent<RelationComponent>().HasParent() ? actor : nullptr;
        };

        for ( const auto root: cell.mRoots ) {
            if ( findRoot( root ) ) {
                world.RemoveActor( root );
            }
            else if ( world.FindByID( root ) ) {
                RemoveHierarchy( cell.mArchive, root );
                --cell.mRootCount;
            }

            mMembers.erase( root );
        }

        eastl::vector<core::u64> moved{};

        for ( const auto root: cell.mMoved ) {
            if ( findRoot( root ) ) {
                moved.push_back( root );
            }

            mMembers.erase( root );
        }

        if ( !moved.empty() ) {
            cell.mStored.push_back( { .mArchive = world.CaptureRunningCell( moved ), .mCount = moved.size() } );

            for ( const auto root: moved ) {
                world.RemoveActor( root );
            }
        }

        cell.mRoots.clear();
        cell.mMoved.clear();
        cell.mLoaded = false;
    }

    auto WorldPartition::Update( World &world, eastl::span<const core::double3> sources ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mBuilt ) {
            return;
        }

        const auto start{ std::chrono::steady_clock::now() };
        eastl::vector<eastl::pair<core::f64, CellCoordinates>> loads{};

        FinishReads();
        FollowActors( world );

        for ( auto &[key, cell]: mCells ) {
            const auto distance{ GetDistance( cell, sources ) };

            if ( ( cell.mLoaded || !cell.mMoved.empty() ) && distance > mSettings.mUnloadRadius ) {
                Unload( world, cell );
            }
            else if ( cell.CanLoad() && distance <= mSettings.mLoadRadius ) {
                loads.emplace_back( distance, cell.mCoordinates );
            }
        }

        // Nearest first, within the frame's budget.
        eastl::sort( loads.begin(), loads.end(), []( const auto &a, const auto &b ) {
            return a.first < b.first;
        } );

        // Archived cells instantiate within the frame budget; cooked ones are read first.
        auto reading{ static_cast<core::usize>( eastl::count_if( mCells.begin(), mCells.end(), []( const auto &entry ) {
            return static_cast<bool>( entry.second.mRead );
        } ) ) };
        core::usize instantiated{};

        for ( const auto &[distance, coordinates]: loads ) {
            auto &cell{ mCells.at( coordinates.GetKey() ) };

            if ( cell.mRootCount == 0 || cell.mArchive.mDocument.IsMap() ) {
                if ( instantiated < mSettings.mCellsPerFrame ) {
                    Load( world, cell );
                    ++instantiated;
                }
            }
            else if ( !cell.mRead && reading < kMaximumCellReads ) {
                BeginRead( cell );
                ++reading;
            }
        }

        // The cells that only had passing actors.
        std::erase_if( mCells, []( const auto &entry ) {
            return entry.second.IsEmpty();
        } );

        UpdateStatistics();
        mStatistics.mPendingLoads = loads.size() - instantiated;
        mStatistics.mReadingCells = reading;
        mStatistics.mLastUpdateMilliseconds = std::chrono::duration<core::f64, std::milli>( std::chrono::steady_clock::now() - start ).count();
    }

    auto WorldPartition::UpdateStatistics() -> void {
        mStatistics.mCells = mCells.size();
        mStatistics.mLoadedCells = 0;
        mStatistics.mMovedActors = 0;
        mStatistics.mStreamedActors = 0;

        for ( const auto &[key, cell]: mCells ) {
            auto moved{ cell.mMoved.size() };

            for ( const auto &stored: cell.mStored ) {
                moved += stored.mCount;
            }

            mStatistics.mLoadedCells += cell.mLoaded || !cell.mMoved.empty();
            mStatistics.mMovedActors += moved;
            mStatistics.mStreamedActors += cell.mRootCount + moved;
        }
    }

    auto WorldPartition::GetFarGroves() const -> const FarGroves & {
        return mFarGroves;
    }

    auto WorldPartition::GetFarGrovesRevision() const -> core::u64 {
        return mFarGrovesRevision;
    }

    auto WorldPartition::GetFarDirectory() const -> const filesystem::Path & {
        return mFarDirectory;
    }

    auto WorldPartition::IsCellLoaded( const core::u64 key ) const -> bool {
        const auto cell{ mCells.find( key ) };
        return cell != mCells.end() && cell->second.mLoaded;
    }

    auto WorldPartition::GetSettings() const -> const WorldPartitionSettings & {
        return mSettings;
    }

    auto WorldPartition::GetMovedRoots() const -> eastl::vector<core::u64> {
        eastl::vector<core::u64> roots{};

        for ( const auto &[root, member]: mMembers ) {
            if ( member.mMoved ) {
                roots.push_back( root );
            }
        }

        return roots;
    }

    // =================================================
    // Cooking
    // =================================================

    auto WorldPartition::GetCookDirectory( const filesystem::Path &sceneFile ) -> filesystem::Path {
        auto directory{ sceneFile.GetPathTyped<std::filesystem::path>() };
        directory += kCookDirectorySuffix;
        return filesystem::Path{ directory };
    }

    auto WorldPartition::GetSignature( const yaml::Node &document ) -> core::u64 {
        auto signature{ kSignatureSeed };
        const auto mix = [&]( std::string_view bytes ) {
            for ( const auto byte: bytes ) {
                signature = ( signature ^ static_cast<core::u8>( byte ) ) * kSignaturePrime;
            }

            // A separator, so "ab" + "c" and "a" + "bc" differ.
            signature = ( signature ^ 0xffu ) * kSignaturePrime;
        };

        // Keys and scalars in document order. Asset paths ( every "...Path" key ) are skipped:
        // packaging rewrites them, and they do not decide which hierarchies stream.
        const auto visit = [&]( auto &&self, const yaml::Node &node ) -> void {
            if ( node.IsScalar() ) {
                mix( node.Scalar() );
            }
            else if ( node.IsSequence() ) {
                mix( "[" );

                for ( const auto &child: node ) {
                    self( self, child );
                }
            }
            else if ( node.IsMap() ) {
                mix( "{" );

                for ( const auto &entry: node ) {
                    const auto &key{ entry.first.Scalar() };

                    if ( std::string_view{ key }.ends_with( "Path" ) || key == "RelativeAssetPaths" ) {
                        continue;
                    }

                    mix( key );
                    self( self, entry.second );
                }
            }
        };

        visit( visit, document );
        return signature;
    }

    auto WorldPartition::Cook( const World &world, const filesystem::Path &sceneFile ) -> core::usize {
        MKT_BEGIN_PROFILER();

        // The signature of the file as saved: a runtime loading it compares the two.
        const auto saved{ filesystem::FileHandle::New( sceneFile ) };
        const auto document{ core::YamlParser::Parse( saved->GetDecodedContents( kMaximumCellBytes ) ) };
        ExpandPrefabs( document, sceneFile );
        const auto signature{ GetSignature( document ) };

        auto settings{ world.GetPartitionSettings() };
        settings.Sanitize();

        const auto directory{ GetCookDirectory( sceneFile ).GetPathTyped<std::filesystem::path>() };
        std::filesystem::create_directories( directory );

        yaml::Emitter index{};
        index << yaml::kBeginMap;
        index << yaml::kKey << "Version" << yaml::kValue << kCookVersion;
        index << yaml::kKey << "Signature" << yaml::kValue << signature;
        index << yaml::kKey << "Cells" << yaml::kValue << yaml::kBeginSequence;

        core::usize written{};

        for ( const auto &[key, cell]: GroupRoots( world, settings.mCellSize ) ) {
            const auto name{ string::Format( "cell_{}_{}.mktcell", cell.mCoordinates.mX, cell.mCoordinates.mZ ) };
            const filesystem::Path file{ directory / std::filesystem::u8path( name.c_str() ) };

            // A scene-format document with its materials saved beside it, paths relative to it.
            yaml::Emitter document{};
            document << world.CaptureCell( cell.mRoots ).GetStorageDocument( file );

            if ( !document.good() ) {
                MKT_THROW_RUNTIME_ERROR( "Could not encode a world partition cell." );
            }

            filesystem::FileHandle::New( file, true )->Write( eastl::string_view{ document.c_str(), document.size() } );

            index << yaml::kBeginMap;
            index << yaml::kKey << "X" << yaml::kValue << cell.mCoordinates.mX;
            index << yaml::kKey << "Z" << yaml::kValue << cell.mCoordinates.mZ;
            index << yaml::kKey << "File" << yaml::kValue << name.c_str();
            index << yaml::kKey << "Roots" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence;

            for ( const auto root: cell.mRoots ) {
                index << root;
            }

            index << yaml::kEndSequence << yaml::kEndMap;
            ++written;
        }

        index << yaml::kEndSequence << yaml::kEndMap;
        filesystem::FileHandle::New( filesystem::Path{ directory / kCookIndexName }, true )->Write( eastl::string_view{ index.c_str(), index.size() } );

        CollectFarGroves( world ).Save( filesystem::Path{ directory } );

        MKT_CORE_LOGGER_INFO( "World partition: cooked {} cells into {}.", written, directory.generic_string() );
        return written;
    }

    auto WorldPartition::ReadCooked( const filesystem::Path &sceneFile, const core::u64 signature ) -> eastl::optional<CookedCells> {
        const auto directory{ GetCookDirectory( sceneFile ).GetPathTyped<std::filesystem::path>() };
        const auto indexPath{ directory / kCookIndexName };
        std::error_code error{};

        if ( !std::filesystem::is_regular_file( indexPath, error ) ) {
            return eastl::nullopt;
        }

        try {
            const auto index{ core::YamlParser::Parse( filesystem::FileHandle::New( filesystem::Path{ indexPath } )->GetDecodedContents( kMaximumCellBytes ) ) };

            // The scene changed since it was cooked: stream it from memory instead.
            if ( index["Version"].as<core::i32>( 0 ) != kCookVersion || index["Signature"].as<core::u64>( 0 ) != signature ) {
                MKT_CORE_LOGGER_INFO( "World partition: the cooked cells of this scene are out of date; cook them again." );
                return eastl::nullopt;
            }

            CookedCells cooked{ .mSignature = signature };

            for ( const auto &entry: index["Cells"] ) {
                auto &cell{ cooked.mCells.emplace_back() };
                cell.mCoordinates = { .mX = entry["X"].as<core::i32>(), .mZ = entry["Z"].as<core::i32>() };
                cell.mFile = filesystem::Path{ directory / std::filesystem::u8path( entry["File"].as<std::string>() ) };

                for ( const auto &root: entry["Roots"] ) {
                    cell.mRoots.push_back( root.as<core::u64>() );
                }
            }

            return cooked;
        } catch ( const std::exception &failure ) {
            MKT_CORE_LOGGER_ERROR( "World partition: cooked cell index is unreadable: {}", failure.what() );
            return eastl::nullopt;
        }
    }

    auto WorldPartition::Clear() -> void {
        mCells.clear();
        mMembers.clear();
        mStatistics = {};
        mBuilt = false;
        mFarGroves = {};
        ++mFarGrovesRevision;
    }

    auto WorldPartition::IsBuilt() const -> bool {
        return mBuilt;
    }

    auto WorldPartition::GetStatistics() const -> const WorldPartitionStatistics & {
        return mStatistics;
    }

}// namespace mikoto::scene
