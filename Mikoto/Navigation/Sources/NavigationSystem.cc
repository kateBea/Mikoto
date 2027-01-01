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

#include <cmath>
#include <filesystem>
#include <string>

#include <EASTL/algorithm.h>
#include <EASTL/string_view.h>

#include <entt/entt.hpp>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Core/Profiler.hh>

#include <Navigation/NavigationMesh.hh>
#include <Navigation/NavigationSystem.hh>

#include <Physics/PhysicsSceneBridge.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Threading/TaskService.hh>

namespace mikoto::navigation {

    static constexpr eastl::string_view kSystemName{ "Navigation.World" };

    static constexpr core::cstr kFolderSuffix{ ".navigation" };
    static constexpr core::cstr kFileExtension{ ".mktnav" };

    // Seconds between two looks at the level.
    static constexpr core::f32 kLookEvery{ 0.1f };

    // Something that moved stands again after this long; the surface waits as long for the next change, but not forever.
    static constexpr core::f32 kRestAfter{ 0.25f };
    static constexpr core::f32 kWaitsAtMost{ 2.0f };

    // Seconds without a change before a surface is written.
    static constexpr core::f32 kSaveAfter{ 2.0f };

    // Closer than this it stands where it stood.
    static constexpr core::f64 kSamePlace{ 0.001 };
    static constexpr core::f32 kSameRotation{ 0.99999f };

    // The origin of the level is moved in steps, in metres, so that files stay good when a surface is.
    static constexpr core::f64 kOriginStep{ 1024.0 };

    // What a box means for a 2D world, which has no heights.
    static constexpr core::f32 kFlatReach{ 1000.0f };

    // How far from the surface an end of a way may be, in metres.
    static constexpr core::f32 kPathReach{ 2.0f };

    // An agent looks for a surface this far around itself, in radii.
    static constexpr core::f32 kSurfaceReach{ 4.0f };

    // Slower than this share of its speed, an agent keeps facing where it does.
    static constexpr core::f32 kTurnsAbove{ 0.1f };

    // A surface for smaller ones than the agent is worse than any for larger ones.
    static constexpr core::f32 kTooNarrow{ 100.0f };

    NavigationSystem::NavigationSystem() = default;
    NavigationSystem::~NavigationSystem() = default;

    NavigationSystem::Surface::~Surface() {
        if ( mBuild ) {
            mBuild->Cancel();
        }

        mCrowd.reset();
    }

    auto NavigationSystem::Register() -> void {
        scene::WorldSystemRegistry::Register( kSystemName, [] { return eastl::make_unique<NavigationSystem>(); } );
    }

    auto NavigationSystem::Unregister() -> void {
        scene::WorldSystemRegistry::Unregister( kSystemName );
    }

    auto NavigationSystem::SetKeepsFiles( const bool keeps ) -> void {
        sKeepsFiles = keeps;
    }

    // After the scripts that say where to go, before the physics that moves who goes there.
    auto NavigationSystem::GetPhase() const -> scene::WorldPhase {
        return scene::WorldPhase::eAnimation;
    }

    auto NavigationSystem::Attach( scene::World &world ) -> void {
        world.SetNavigation( this );
    }

    auto NavigationSystem::Detach( scene::World &world ) -> void {
        OnClear( world );
        world.SetNavigation( nullptr );
    }

    auto NavigationSystem::OnClear( scene::World & ) -> void {
        mSurfaces.clear();
        mBodies.clear();
        mTilemaps.clear();
        ++mRevision;
    }

    auto NavigationSystem::OnStateChanged( scene::World &world, const scene::WorldState previous, const scene::WorldState next ) -> void {
        if ( previous != next && ( previous == scene::WorldState::eIdle || next == scene::WorldState::eIdle ) ) {
            ForgetAgents( world );
        }
    }

    // ---------------------------------------------------------------- Places

    auto NavigationSystem::ToLevel( const core::double3 &place ) const -> core::float3 {
        const core::float3 offset{ place - mOrigin };
        return mIsFlat ? core::float3{ offset.x, 0.0f, -offset.y } : offset;
    }

    auto NavigationSystem::ToWorld( const core::float3 &place, const core::f64 depth ) const -> core::double3 {
        return mIsFlat ? core::double3{ mOrigin.x + place.x, mOrigin.y - place.z, depth } : mOrigin + core::double3{ place };
    }

    // ---------------------------------------------------------------- Surfaces

    static auto GetFile( const scene::World &world, const core::u64 actor ) -> filesystem::Path {
        const auto &scene{ world.GetSourcePath() };

        if ( scene.IsEmpty() ) {
            return {};
        }

        auto folder{ scene.GetPathTyped<std::filesystem::path>() };
        folder += kFolderSuffix;
        return filesystem::Path{ folder / ( std::to_string( actor ) + kFileExtension ) };
    }

    auto NavigationSystem::Restart( Surface &surface, const NavigationPlan &plan ) -> void {
        if ( surface.mBuild ) {
            surface.mBuild->Cancel();
            surface.mBuild.reset();
        }

        surface.mCrowd.reset();
        surface.mMesh.reset();
        surface.mHashes.clear();
        surface.mChanges.clear();
        surface.mPlan = plan;
        surface.mBuiltRevision = mRevision - 1;
        surface.mIsSaved = false;
        surface.mStatus = {};
    }

    auto NavigationSystem::SynchronizeSurfaces( scene::World &world ) -> bool {
        const auto view{ world.GetRegistry().view<scene::NavigationSurfaceComponent, scene::TransformComponent, scene::TagComponent>() };
        eastl::vector<core::u64> live{};
        const bool isFlat{ world.GetPhysicsSettings().mDimension == physics::PhysicsDimension::e2D };

        for ( const auto [entity, component, transform, tag]: view.each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            const auto actor{ static_cast<core::u64>( tag.GetGuid() ) };
            const auto &place{ transform.GetWorldPosition() };

            // The first surface says where the level is.
            if ( live.empty() ) {
                const auto origin{ glm::round( place / kOriginStep ) * kOriginStep };

                if ( origin != mOrigin || isFlat != mIsFlat ) {
                    mOrigin = origin;
                    mIsFlat = isFlat;
                    mBodies.clear();
                    mTilemaps.clear();
                    ++mRevision;
                }
            }

            live.push_back( actor );

            NavigationPlan plan{
                .mSettings = {
                    .mRadius = component.mRadius,
                    .mHeight = component.mHeight,
                    .mMostSlope = component.mMostSlope,
                    .mMostStep = component.mMostStep,
                    .mCellSize = component.mCellSize,
                },
                .mIsFlat = mIsFlat,
                .mOrigin = mOrigin,
            };

            if ( component.mArea == scene::NavigationArea::eBox ) {
                const auto half{ component.mSize * 0.5f };
                const auto reach{ mIsFlat ? core::float3{ half.x, kFlatReach, half.y } : half };
                const auto middle{ ToLevel( place ) };
                plan.mBox = NavigationBounds{ .mLow = middle - reach, .mHigh = middle + reach };
            }

            auto found{ eastl::find_if( mSurfaces.begin(), mSurfaces.end(), [actor]( const auto &surface ) { return surface->mActor == actor; } ) };

            if ( found == mSurfaces.end() ) {
                mSurfaces.push_back( eastl::make_unique<Surface>() );
                found = mSurfaces.end() - 1;
                ( *found )->mActor = actor;
                ( *found )->mBuildRequests = component.mBuildRequests;
                Restart( **found, plan );
            }

            auto &surface{ **found };
            surface.mFile = GetFile( world, actor );

            if ( !( surface.mPlan == plan ) || surface.mLayers != component.mLayers ) {
                surface.mLayers = component.mLayers;
                Restart( surface, plan );

                // While a value is dragged, each of them would be built.
                mQuiet = 0.0f;
            }

            if ( surface.mBuildRequests != component.mBuildRequests ) {
                surface.mBuildRequests = component.mBuildRequests;
                surface.mBuiltRevision = mRevision - 1;

                // None of them is like what it would be made from.
                for ( auto &[key, hash]: surface.mHashes ) {
                    hash = 0;
                }

                // All that is loaded.
                for ( const auto *obstacles: { &mBodies, &mTilemaps } ) {
                    for ( const auto &[obstacle, known]: *obstacles ) {
                        for ( const auto &shape: known.mShapes ) {
                            surface.mChanges.push_back( shape->mBounds );
                        }
                    }
                }
            }
        }

        eastl::erase_if( mSurfaces, [&live]( const auto &surface ) {
            return eastl::find( live.begin(), live.end(), surface->mActor ) == live.end();
        } );

        return !mSurfaces.empty();
    }

    // ---------------------------------------------------------------- The level

    // Who walks or drives is no part of it, and neither is what they carry.
    static auto IsTraveller( const scene::World &world, const entt::entity entity ) -> bool {
        const auto &registry{ world.GetRegistry() };

        for ( auto current{ entity }; registry.valid( current ); ) {
            if ( registry.any_of<scene::NavigationAgentComponent, scene::CharacterControllerComponent, scene::VehicleComponent>( current ) ) {
                return true;
            }

            const auto *relation{ registry.try_get<scene::RelationComponent>( current ) };
            const auto *parent{ relation && relation->GetParent() ? world.FindByID( *relation->GetParent() ) : nullptr };

            if ( !parent ) {
                return false;
            }

            current = parent->Get();
        }

        return false;
    }

    auto NavigationSystem::NoteChange( const Obstacle &obstacle ) -> void {
        for ( auto &surface: mSurfaces ) {
            if ( ( surface->mLayers >> obstacle.mLayer & 1u ) == 0 ) {
                continue;
            }

            for ( const auto &shape: obstacle.mShapes ) {
                surface->mChanges.push_back( shape->mBounds );
            }
        }
    }

    // In a part of a level, what is new was only loaded: the file has it already.
    auto NavigationSystem::Accept( Obstacle &obstacle, eastl::vector<NavigationShapeHandle> shapes, const bool isNew ) -> void {
        if ( !isNew ) {
            NoteChange( obstacle );
        }

        obstacle.mShapes = eastl::move( shapes );
        obstacle.mHasMoved = false;

        if ( !isNew ) {
            NoteChange( obstacle );
        }

        mQuiet = 0.0f;
        ++mRevision;
    }

    auto NavigationSystem::See( scene::World &world, const physics::StillBody &body, const core::f32 seconds ) -> void {
        // The tiles of a tile map are looked at without their collider.
        if ( world.GetRegistry().all_of<scene::TilemapCollider2DComponent>( body.mEntity ) ) {
            return;
        }

        const auto known{ mBodies.find( body.mEntity ) };
        const bool isNew{ known == mBodies.end() };
        auto &obstacle{ isNew ? mBodies[body.mEntity] : known->second };
        obstacle.mSeen = mLook;

        const bool isSame{ !isNew && obstacle.mVersion == body.mVersion && obstacle.mLayer == body.mLayer && glm::distance( obstacle.mPosition, body.mPosition ) < kSamePlace &&
                           std::abs( glm::dot( obstacle.mRotation, body.mRotation ) ) > kSameRotation };

        if ( isSame ) {
            obstacle.mRest += seconds;
        }
        else {
            // On another layer it is another thing for the surfaces.
            if ( !isNew && obstacle.mLayer != body.mLayer ) {
                NoteChange( obstacle );
            }

            obstacle.mVersion = body.mVersion;
            obstacle.mPosition = body.mPosition;
            obstacle.mRotation = body.mRotation;
            obstacle.mLayer = body.mLayer;
            obstacle.mRest = 0.0f;
            obstacle.mHasMoved = true;
        }

        if ( isNew ) {
            obstacle.mIsIgnored = IsTraveller( world, body.mEntity );
        }

        if ( obstacle.mIsIgnored || !obstacle.mHasMoved || ( !isNew && obstacle.mRest < kRestAfter ) ) {
            return;
        }

        eastl::vector<NavigationShapeHandle> shapes{};

        for ( const auto &part: world.GetPhysics()->ReadStillBody( body.mEntity ) ) {
            if ( mIsFlat ) {
                const NavigationPlacement placement{ .mPosition = core::float3{ part.mPosition - mOrigin }, .mRotation = part.mRotation };
                AddFlatShapes( part.mDescription, placement, shapes );
            }
            else if ( auto shape{ MakeNavigationShape( part.mDescription, { .mPosition = ToLevel( part.mPosition ), .mRotation = part.mRotation }, part.mModel ) } ) {
                shapes.push_back( eastl::move( shape ) );
            }
        }

        Accept( obstacle, eastl::move( shapes ), isNew );
    }

    // Drawn cells are the ground. Solid ones stand in the way if the map has a collider, as for everything else.
    auto NavigationSystem::SeeTilemaps( scene::World &world, const core::f32 seconds ) -> void {
        for ( const auto [entity, tilemap, transform, tag]: world.GetRegistry().view<scene::TilemapComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            const auto known{ mTilemaps.find( entity ) };
            const bool isNew{ known == mTilemaps.end() };
            auto &obstacle{ isNew ? mTilemaps[entity] : known->second };
            obstacle.mSeen = mLook;
            const auto *collider{ world.GetRegistry().try_get<scene::TilemapCollider2DComponent>( entity ) };
            const bool hasWalls{ collider && !collider->IsTrigger() };
            const auto version{ ( tilemap.GetRevision() + transform.GetWorldRevision() ) * 2 + ( hasWalls ? 1 : 0 ) };

            if ( isNew || obstacle.mVersion != version || obstacle.mLayer != tag.GetLayer() ) {
                obstacle.mVersion = version;
                obstacle.mLayer = tag.GetLayer();
                obstacle.mRest = 0.0f;
                obstacle.mHasMoved = true;
            }
            else {
                obstacle.mRest += seconds;
            }

            if ( !obstacle.mHasMoved || ( !isNew && obstacle.mRest < kRestAfter ) ) {
                continue;
            }

            const auto pose{ transform.GetWorldPose() };
            const core::float2 scale{ glm::length( pose.mBasis[0] ), glm::length( pose.mBasis[1] ) };

            if ( scale.x <= 0.0f || scale.y <= 0.0f ) {
                continue;
            }

            const auto across{ pose.mBasis[0] / scale.x };
            const NavigationPlacement placement{
                .mPosition = core::float3{ pose.mPosition - mOrigin },
                .mRotation = glm::angleAxis( std::atan2( across.y, across.x ), core::float3{ 0.0f, 0.0f, 1.0f } ),
            };
            eastl::vector<NavigationShapeHandle> shapes{};

            const auto add = [&]( const eastl::vector<core::float2> &rectangles, const bool isGround ) {
                for ( core::usize index{}; index + 1 < rectangles.size(); index += 2 ) {
                    if ( auto shape{ MakeFlatRectangle( rectangles[index], rectangles[index + 1], placement, scale, isGround ) } ) {
                        shapes.push_back( eastl::move( shape ) );
                    }
                }
            };

            if ( hasWalls ) {
                add( tilemap.FindRectangles( []( const scene::TileLegendEntry &entry ) { return !entry.mSolid; } ), true );
                add( tilemap.FindRectangles( []( const scene::TileLegendEntry &entry ) { return entry.mSolid; } ), false );
            }
            else {
                add( tilemap.FindRectangles( []( const scene::TileLegendEntry & ) { return true; } ), true );
            }

            Accept( obstacle, eastl::move( shapes ), isNew );
        }
    }

    auto NavigationSystem::Look( scene::World &world, const core::f32 seconds ) -> void {
        MKT_BEGIN_PROFILER();

        ++mLook;

        if ( const auto *physics{ world.GetPhysics() } ) {
            physics->VisitStillBodies( [&]( const physics::StillBody &body ) { See( world, body, seconds ); } );
        }

        if ( mIsFlat ) {
            SeeTilemaps( world, seconds );
        }

        // What is gone.
        for ( auto *obstacles: { &mBodies, &mTilemaps } ) {
            for ( auto it{ obstacles->begin() }; it != obstacles->end(); ) {
                if ( it->second.mSeen == mLook ) {
                    ++it;
                    continue;
                }

                if ( !it->second.mShapes.empty() ) {
                    // A part of a level that is unloaded is still there.
                    if ( !mIsPartial ) {
                        NoteChange( it->second );
                    }

                    mQuiet = 0.0f;
                    ++mRevision;
                }

                it = obstacles->erase( it );
            }
        }
    }

    // ---------------------------------------------------------------- Building

    auto NavigationSystem::Build( Surface &surface ) -> void {
        NavigationBuild::CreateInfo info{
            .mPlan = surface.mPlan,
            .mHashes = surface.mHashes,
            .mIsPartial = mIsPartial,
            .mChanges = eastl::exchange( surface.mChanges, {} ),
        };

        bool hasGround{};

        for ( const auto *obstacles: { &mBodies, &mTilemaps } ) {
            for ( const auto &[entity, obstacle]: *obstacles ) {
                if ( ( surface.mLayers >> obstacle.mLayer & 1u ) != 0 ) {
                    info.mShapes.insert( info.mShapes.end(), obstacle.mShapes.begin(), obstacle.mShapes.end() );
                    hasGround = hasGround || obstacles == &mTilemaps;
                }
            }
        }

        // Without a tile map, all of the box is the ground of a 2D world.
        if ( mIsFlat && !hasGround && surface.mPlan.mBox ) {
            const auto &box{ *surface.mPlan.mBox };

            if ( auto ground{ MakeFlatRectangle( { box.mLow.x, -box.mHigh.z }, { box.mHigh.x, -box.mLow.z }, {}, core::float2{ 1.0f }, true ) } ) {
                info.mShapes.push_back( eastl::move( ground ) );
            }
        }

        if ( surface.mMesh ) {
            info.mTileCells = surface.mMesh->GetTileCells();
        }
        else {
            info.mFile = surface.mFile;
        }

        surface.mBuiltRevision = mRevision;
        surface.mBuild = NavigationBuild::Start( eastl::move( info ) );
    }

    auto NavigationSystem::TakeTiles( Surface &surface ) -> void {
        if ( !surface.mBuild || !surface.mBuild->IsPlanned() ) {
            return;
        }

        auto &build{ *surface.mBuild };

        // Asked first: what finishes in between is taken with the next update.
        const bool isFinished{ build.IsFinished() };

        if ( !surface.mMesh || surface.mMesh->GetTileCells() != build.GetTileCells() ) {
            surface.mCrowd.reset();
            surface.mHashes.clear();
            surface.mMesh = eastl::make_unique<NavigationMesh>( surface.mPlan.mSettings, build.GetTileCells() );
            surface.mCrowd = eastl::make_unique<NavigationCrowd>( *surface.mMesh );
        }

        for ( const auto &tile: build.TakeTiles() ) {
            surface.mMesh->SetTile( tile );
            surface.mIsSaved = false;

            if ( tile.mIsGone ) {
                surface.mHashes.erase( tile.mKey );
            }
            else {
                surface.mHashes[tile.mKey] = tile.mHash;
            }
        }

        surface.mStatus.mState = NavigationState::eBuilding;
        surface.mStatus.mProgress = build.GetProgress();
        surface.mStatus.mTiles = surface.mMesh->GetTileCount();

        if ( isFinished ) {
            surface.mIsSaved = surface.mIsSaved || build.IsLikeFile();
            surface.mStatus.mState = build.IsTooLarge() ? NavigationState::eTooLarge : surface.mStatus.mTiles == 0 ? NavigationState::eEmpty : NavigationState::eReady;
            surface.mBuild.reset();
        }
    }

    auto NavigationSystem::Save( Surface &surface ) -> void {
        surface.mIsSaved = true;

        NavigationFile file{
            .mPlan = surface.mPlan,
            .mTileCells = surface.mMesh->GetTileCells(),
        };

        for ( const auto &[key, hash]: surface.mHashes ) {
            file.mTiles.push_back( {
                .mKey = key,
                .mHash = hash,
                .mData = surface.mMesh->GetTile( key ),
            } );
        }

        auto write{ [path = surface.mFile, file = eastl::move( file )] { static_cast<void>( WriteNavigationFile( path, file ) ); } };

        if ( auto *tasks{ threading::TaskService::GetPtr() } ) {
            tasks->ExecuteWorkerTask( eastl::move( write ) );
        }
        else {
            write();
        }
    }

    auto NavigationSystem::Update( scene::WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        auto &world{ frame.mWorld };

        if ( !SynchronizeSurfaces( world ) ) {
            mBodies.clear();
            mTilemaps.clear();
            return;
        }

        const auto seconds{ frame.mTime.mUnscaledDelta };
        mIsPartial = world.GetPartitionSettings().mEnabled && world.GetPartition().IsBuilt();
        mQuiet += seconds;
        mSinceLook += seconds;

        if ( mSinceLook >= kLookEvery ) {
            Look( world, mSinceLook );
            mSinceLook = 0.0f;
        }

        const bool isBehind{ eastl::any_of( mSurfaces.begin(), mSurfaces.end(), [this]( const auto &surface ) { return surface->mBuiltRevision != mRevision; } ) };
        mRestless = isBehind ? mRestless + seconds : 0.0f;
        const bool isSettled{ mQuiet >= kRestAfter || mRestless >= kWaitsAtMost };

        for ( auto &surface: mSurfaces ) {
            TakeTiles( *surface );

            if ( !surface->mBuild && surface->mBuiltRevision != mRevision && isSettled ) {
                Build( *surface );
            }

            const bool isDone{ !surface->mBuild && surface->mMesh && surface->mBuiltRevision == mRevision };

            if ( sKeepsFiles && isDone && !surface->mIsSaved && mQuiet >= kSaveAfter && !surface->mFile.IsEmpty() && frame.mState == scene::WorldState::eIdle ) {
                Save( *surface );
            }

            surface->mStatus.mIsSaved = surface->mIsSaved;
        }

        if ( frame.mState != scene::WorldState::eIdle ) {
            MoveAgents( frame );
        }
    }

    // ---------------------------------------------------------------- Agents

    auto NavigationSystem::ForgetAgents( scene::World &world ) -> void {
        for ( auto [entity, agent]: world.GetRegistry().view<scene::NavigationAgentComponent>().each() ) {
            agent.Reset();
        }

        for ( auto &surface: mSurfaces ) {
            if ( surface->mMesh ) {
                surface->mCrowd = eastl::make_unique<NavigationCrowd>( *surface->mMesh );
            }
        }
    }

    auto NavigationSystem::FindSurface( const core::float3 &place, const core::f32 radius ) const -> Surface * {
        Surface *best{};
        auto least{ 2.0f * kTooNarrow };

        for ( const auto &surface: mSurfaces ) {
            const auto difference{ surface->mPlan.mSettings.mRadius - radius };
            const auto cost{ difference >= -0.01f ? difference : kTooNarrow - difference };

            // With one surface there is nothing to choose.
            if ( surface->mCrowd && cost < least && ( mSurfaces.size() == 1 || surface->mMesh->FindNearest( place, radius * kSurfaceReach ) ) ) {
                best = surface.get();
                least = cost;
            }
        }

        return best;
    }

    static auto GetParentPose( const scene::World &world, const scene::RelationComponent &relation ) -> scene::TransformPose {
        const auto *parent{ relation.GetParent() ? world.FindByID( *relation.GetParent() ) : nullptr };
        return parent ? parent->GetComponent<scene::TransformComponent>().GetWorldPose() : scene::TransformPose{};
    }

    static auto GetRotation( const core::float3x3 &basis ) -> core::quat {
        return glm::normalize( glm::quat_cast( core::float3x3{ glm::normalize( basis[0] ), glm::normalize( basis[1] ), glm::normalize( basis[2] ) } ) );
    }

    // Turns about the up axis toward where it walks.
    static auto Turn( scene::TransformComponent &transform, const scene::TransformPose &parent, const core::float3 &velocity, const core::f32 most ) -> void {
        // Something flattened to nothing faces nowhere.
        if ( glm::determinant( transform.GetWorldPose().mBasis ) == 0.0f || glm::determinant( parent.mBasis ) == 0.0f ) {
            return;
        }

        const auto rotation{ GetRotation( transform.GetWorldPose().mBasis ) };
        const auto facing{ rotation * core::float3{ 0.0f, 0.0f, 1.0f } };
        const auto wanted{ std::atan2( velocity.x, velocity.z ) };
        const auto angle{ std::remainder( wanted - std::atan2( facing.x, facing.z ), glm::two_pi<core::f32>() ) };
        const auto turned{ glm::angleAxis( glm::clamp( angle, -most, most ), core::float3{ 0.0f, 1.0f, 0.0f } ) * rotation };
        transform.SetRotation( glm::normalize( glm::inverse( GetRotation( parent.mBasis ) ) * turned ) );
    }

    auto NavigationSystem::MoveAgents( scene::WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        struct Walking {
            entt::entity mEntity{};
            core::u64 mID{};
            Surface *mSurface{};
        };

        auto &world{ frame.mWorld };
        auto &registry{ world.GetRegistry() };
        const auto seconds{ frame.mTime.mDelta };
        const auto view{ registry.view<scene::NavigationAgentComponent, scene::TransformComponent, scene::TagComponent, scene::RelationComponent>() };

        if ( seconds <= 0.0f || view.begin() == view.end() ) {
            return;
        }

        eastl::vector<Walking> walkers{};

        for ( const auto [entity, agent, transform, tag, relation]: view.each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            const auto id{ static_cast<core::u64>( tag.GetGuid() ) };
            const bool hasFeetBelow{ !mIsFlat && !registry.all_of<scene::CharacterControllerComponent>( entity ) };
            auto place{ transform.GetWorldPosition() };
            place.y -= hasFeetBelow ? agent.mFeet : 0.0f;
            const auto feet{ ToLevel( place ) };
            auto *surface{ FindSurface( feet, agent.mRadius ) };
            walkers.push_back( { .mEntity = entity, .mID = id, .mSurface = surface } );

            if ( !surface ) {
                continue;
            }

            surface->mCrowd->SetWalker( id, {
                .mFeet = feet,
                .mRadius = agent.mRadius,
                .mHeight = agent.mHeight,
                .mSpeed = agent.mSpeed,
                .mAcceleration = agent.mAcceleration,
                .mAvoidsOthers = agent.mAvoidsOthers,
                .mTarget = agent.mTarget ? eastl::optional{ ToLevel( *agent.mTarget ) } : eastl::nullopt,
                .mStoppingDistance = agent.mStoppingDistance,
            } );
        }

        for ( auto &surface: mSurfaces ) {
            if ( surface->mCrowd ) {
                surface->mCrowd->Update( seconds );
            }
        }

        for ( const auto &walker: walkers ) {
            auto [agent, transform, relation]{ registry.get<scene::NavigationAgentComponent, scene::TransformComponent, scene::RelationComponent>( walker.mEntity ) };
            const auto *stride{ walker.mSurface ? walker.mSurface->mCrowd->FindStride( walker.mID ) : nullptr };
            agent.mIsOnSurface = stride && stride->mIsOnSurface;
            agent.mHasArrived = agent.mIsOnSurface && stride->mHasArrived;
            agent.mRemaining = agent.mIsOnSurface ? stride->mRemaining : 0.0f;

            // Without a target somebody else moves it, once it has come to a stop.
            const bool isWanted{ agent.mTarget && agent.mIsOnSurface };

            if ( !isWanted && !agent.mIsDriven ) {
                agent.mVelocity = {};
                continue;
            }

            const auto velocity{ isWanted ? stride->mVelocity : core::float3{} };
            agent.mVelocity = mIsFlat ? core::float3{ velocity.x, -velocity.z, 0.0f } : velocity;
            agent.mIsDriven = isWanted;

            if ( auto *character{ registry.try_get<scene::CharacterControllerComponent>( walker.mEntity ) } ) {
                character->SetMoveVelocity( agent.mVelocity );
            }
            else if ( auto *body{ registry.try_get<scene::RigidBodyComponent>( walker.mEntity ) }; body && body->IsDynamic() ) {
                const auto current{ body->GetLinearVelocity() };
                body->SetLinearVelocity( mIsFlat ? agent.mVelocity : core::float3{ agent.mVelocity.x, current.y, agent.mVelocity.z } );
            }
            else if ( isWanted ) {
                auto pose{ transform.GetWorldPose() };
                const auto place{ ToWorld( stride->mPosition, pose.mPosition.z ) };
                pose.mPosition = mIsFlat ? place : place + core::double3{ 0.0, agent.mFeet, 0.0 };
                transform.SetTranslation( GetParentPose( world, relation ).ToLocal( pose ).mPosition );
            }

            if ( !mIsFlat && agent.mTurnSpeed > 0.0f && glm::length( velocity ) > agent.mSpeed * kTurnsAbove ) {
                Turn( transform, GetParentPose( world, relation ), velocity, glm::radians( agent.mTurnSpeed ) * seconds );
            }
        }
    }

    // ---------------------------------------------------------------- Asking

    auto NavigationSystem::FindPath( const core::double3 &from, const core::double3 &to ) const -> eastl::vector<core::double3> {
        eastl::vector<core::double3> corners{};

        for ( const auto &surface: mSurfaces ) {
            if ( !surface->mMesh ) {
                continue;
            }

            for ( const auto &corner: surface->mMesh->FindPath( ToLevel( from ), ToLevel( to ), kPathReach ) ) {
                corners.push_back( ToWorld( corner, from.z ) );
            }

            if ( !corners.empty() ) {
                break;
            }
        }

        return corners;
    }

    auto NavigationSystem::FindNearest( const core::double3 &point, const core::f32 reach ) const -> eastl::optional<core::double3> {
        for ( const auto &surface: mSurfaces ) {
            if ( const auto place{ surface->mMesh ? surface->mMesh->FindNearest( ToLevel( point ), reach ) : eastl::nullopt } ) {
                return ToWorld( place->mPosition, point.z );
            }
        }

        return eastl::nullopt;
    }

    auto NavigationSystem::FindRandom( const core::double3 &middle, const core::f32 radius ) const -> eastl::optional<core::double3> {
        for ( const auto &surface: mSurfaces ) {
            if ( const auto place{ surface->mMesh ? surface->mMesh->FindRandom( ToLevel( middle ), radius, kPathReach ) : eastl::nullopt } ) {
                return ToWorld( *place, middle.z );
            }
        }

        return eastl::nullopt;
    }

    auto NavigationSystem::GetStatus( const core::u64 actor ) const -> NavigationStatus {
        const auto found{ eastl::find_if( mSurfaces.begin(), mSurfaces.end(), [actor]( const auto &surface ) { return surface->mActor == actor; } ) };
        return found != mSurfaces.end() ? ( *found )->mStatus : NavigationStatus{};
    }

    auto NavigationSystem::VisitEdges( const core::double3 &middle, const core::f32 distance, const EdgeVisitor &visit ) const -> void {
        for ( const auto &surface: mSurfaces ) {
            if ( surface->mMesh ) {
                surface->mMesh->VisitEdges( ToLevel( middle ), distance, [&]( const core::float3 &from, const core::float3 &to, const bool isOuter ) {
                    visit( ToWorld( from ), ToWorld( to ), isOuter );
                } );
            }
        }
    }

    auto NavigationSystem::VisitPaths( const PathVisitor &visit ) const -> void {
        eastl::vector<core::double3> corners{};

        for ( const auto &surface: mSurfaces ) {
            if ( !surface->mCrowd ) {
                continue;
            }

            surface->mCrowd->VisitPaths( [&]( const core::u64 actor, const eastl::span<const core::float3> path ) {
                corners.clear();

                for ( const auto &corner: path ) {
                    corners.push_back( ToWorld( corner ) );
                }

                visit( actor, { corners.data(), corners.size() } );
            } );
        }
    }
}// namespace mikoto::navigation
