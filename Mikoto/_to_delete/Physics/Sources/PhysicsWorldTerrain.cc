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

// Phase 30d: height fields stream with the world partition.
//
// While a world partition is built, a height field collider is cut into square tiles of the
// partition's cell size ( Horizon's tile size, 256 m by default ). A tile loads when the nearest
// streaming source comes within the load radius of it and unloads beyond the unload radius,
// exactly like a cell. Loaded tiles are Jolt height fields cut from the collider's shared samples
// and gathered into one static compound body, so contacts, queries and the scene still see a
// single body per entity. Adjacent tiles share their border row, so the surface has no seams.

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>

#include <Physics/PhysicsWorldInternal.hh>

namespace mikoto::physics {
    using namespace mikoto::core;

    // Jolt pads a height field to at least two blocks of two samples.
    static constexpr u32 kMinimumTileSamples{ 4 };

    // Tiles per side are encoded in a u32 key: tile z * side + tile x.
    static constexpr u32 kMaximumTilesPerSide{ 1u << 15 };

    /** The samples of one tile, quads + 1 per side so neighbours share their border. Samples
     * past the source keep Jolt's no-collision value. @return Null when nothing collides.
     */
    static auto CutTerrainTile( const ColliderShapeDescription &desc, u32 firstX, u32 firstZ, u32 quads ) -> JPH::RefConst<JPH::Shape> {
        const auto count{ desc.mSampleCount };
        const auto samples{ eastl::max( kMinimumTileSamples, quads + 1 ) };
        const auto &source{ *desc.mHeights };

        eastl::vector<f32> heights( usize{ samples } * samples, JPH::HeightFieldShapeConstants::cNoCollisionValue );
        bool collides{};

        for ( u32 z{}; z < samples && firstZ + z < count; ++z ) {
            for ( u32 x{}; x < samples && firstX + x < count; ++x ) {
                const auto height{ source[usize{ firstZ + z } * count + firstX + x] };
                heights[usize{ z } * samples + x] = height;
                collides |= height != JPH::HeightFieldShapeConstants::cNoCollisionValue;
            }
        }

        if ( !collides ) {
            return {};
        }

        // The same placement as the whole field: sample ( x, z ) at offset + spacing ( x, h, z ).
        const auto spacing{ desc.mDimensions * glm::abs( desc.mScale ) };
        const auto offset{ desc.mOffset * desc.mScale + float3{ static_cast<f32>( firstX ) * spacing.x, 0.0f, static_cast<f32>( firstZ ) * spacing.z } };
        const auto result{ JPH::HeightFieldShapeSettings{ heights.data(), JPH::Vec3{ offset.x, offset.y, offset.z },
            JPH::Vec3{ spacing.x, spacing.y, spacing.z }, samples }
                               .Create() };

        if ( result.HasError() ) {
            MKT_CORE_LOGGER_ERROR( "Terrain tile ( {}, {} ) could not be cooked: {}", firstX, firstZ, result.GetError().c_str() );
            return {};
        }

        return result.Get();
    }

    auto PhysicsWorld::IsTerrainStreaming() const -> bool {
        return mScene->GetPartitionSettings().mEnabled && mScene->GetPartition().IsBuilt();
    }

    auto PhysicsWorld::SynchronizeTerrainTiles( entt::entity entity, const ColliderShapeDescription &description,
        const double3 &position, const quat &rotation, bool trigger ) -> void {
        auto &state{ mEntityBodies.at( entity ) };
        const bool entering{ !mTerrainTiles.contains( entity ) };
        auto &tiles{ mTerrainTiles[entity] };

        // The single body of the whole field gives way to the tile compound.
        if ( entering && !state.mBodyID.IsInvalid() ) {
            RemoveJoints( entity );
            RemoveBridges( entity );
            RemoveVehicle( entity );
            ReleaseBody( state.mBodyID );
            state.mBodyID = {};
        }

        // Other samples, spacing or scale invalidate every tile cut so far.
        if ( !( tiles.mDescription == description ) ) {
            tiles.mShapes.clear();
            tiles.mDescription = description;
        }

        tiles.mPosition = position;
        tiles.mRotation = rotation;
        tiles.mTrigger = trigger;
        tiles.mDirty = true;

        // The inputs are current; the shape is the tiles', so nothing else re-cooks it.
        state.mDescription = description;
        state.mShape.Reset();
        state.mShapeValid = true;
        state.mCookingFailed = false;
        state.mError.clear();
    }

    auto PhysicsWorld::FlagTerrainModeChanges() -> void {
        const bool streaming{ IsTerrainStreaming() };
        auto &registry{ mScene->GetRegistry() };

        // Entering or leaving partition streaming rebuilds every height field in the other form.
        for ( const auto entity: registry.view<scene::HeightFieldColliderComponent>() ) {
            if ( mEntityBodies.contains( entity ) && streaming != mTerrainTiles.contains( entity ) ) {
                mStructureChanges.insert( entity );
            }
        }
    }

    auto PhysicsWorld::StreamTerrainTiles() -> void {
        if ( mTerrainTiles.empty() ) {
            return;
        }

        MKT_BEGIN_PROFILER();

        const auto &settings{ mScene->GetPartitionSettings() };
        const auto sources{ scene::WorldPartition::GetSources( *mScene ) };
        auto *bodyInterface{ mSimulationInfo->mBodyInterface };

        for ( auto &[entity, tiles]: mTerrainTiles ) {
            const auto &desc{ tiles.mDescription };

            if ( !desc.mHeights || desc.mSampleCount < 2 ) {
                continue;
            }

            // Square tiles of about one cell, in samples of the field's own grid.
            const auto spacing{ desc.mDimensions * glm::abs( desc.mScale ) };
            const auto quads{ eastl::max( 1u, static_cast<u32>( glm::round( settings.mCellSize / static_cast<f64>( spacing.x ) ) ) ) };
            const auto side{ eastl::min( ( desc.mSampleCount - 2 ) / quads + 1, kMaximumTilesPerSide ) };
            const auto origin{ desc.mOffset * desc.mScale };
            const auto tileSize{ float2{ spacing.x, spacing.z } * static_cast<f32>( quads ) };
            const auto halfDiagonal{ static_cast<f64>( glm::length( tileSize ) ) * 0.5 };
            bool changed{ tiles.mDirty };

            for ( u32 z{}; z < side; ++z ) {
                for ( u32 x{}; x < side; ++x ) {
                    // Distance from the nearest source to the tile's footprint, horizontally like cells.
                    const float3 local{ origin.x + ( static_cast<f32>( x ) + 0.5f ) * tileSize.x, origin.y, origin.z + ( static_cast<f32>( z ) + 0.5f ) * tileSize.y };
                    const auto center{ tiles.mPosition + double3{ tiles.mRotation * local } };
                    auto distance{ eastl::numeric_limits<f64>::max() };

                    for ( const auto &source: sources ) {
                        distance = eastl::min( distance, glm::length( glm::dvec2{ source.x - center.x, source.z - center.z } ) - halfDiagonal );
                    }

                    const auto key{ z * side + x };
                    const auto found{ tiles.mShapes.find( key ) };

                    if ( found == tiles.mShapes.end() && distance <= settings.mLoadRadius ) {
                        tiles.mShapes.emplace( key, CutTerrainTile( desc, x * quads, z * quads, quads ) );
                        changed = true;
                    }
                    else if ( found != tiles.mShapes.end() && distance > settings.mUnloadRadius ) {
                        tiles.mShapes.erase( found );
                        changed = true;
                    }
                }
            }

            tiles.mDirty = false;

            if ( !changed ) {
                continue;
            }

            // One static compound of the loaded tiles; none loaded, no body.
            JPH::StaticCompoundShapeSettings compound{};
            u32 parts{};

            for ( const auto &[key, shape]: tiles.mShapes ) {
                if ( shape ) {
                    compound.AddShape( JPH::Vec3::sZero(), JPH::Quat::sIdentity(), shape );
                    ++parts;
                }
            }

            auto &state{ mEntityBodies.at( entity ) };
            auto *body{ GetJoltBody( state.mBodyID ) };

            if ( parts == 0 ) {
                if ( body ) {
                    RemoveJoints( entity );
                    ReleaseBody( state.mBodyID );
                    state.mBodyID = {};
                }

                continue;
            }

            const auto result{ compound.Create() };

            if ( result.HasError() ) {
                MKT_CORE_LOGGER_ERROR( "Terrain tiles could not be combined: {}", result.GetError().c_str() );
                continue;
            }

            if ( body ) {
                bodyInterface->SetShape( body->GetID(), result.Get(), false, JPH::EActivation::DontActivate );
            }
            else {
                JPH::BodyCreationSettings creation{ result.Get(), ToJolt( tiles.mPosition ), GetQuatF( tiles.mRotation ), JPH::EMotionType::Static,
                    tiles.mTrigger ? kMovingLayer : kStaticLayer };
                creation.mIsSensor = tiles.mTrigger;
                creation.mAllowDynamicOrKinematic = false;

                if ( const auto *tag{ mScene->GetRegistry().try_get<scene::TagComponent>( entity ) } ) {
                    creation.mUserData = tag->GetGuid();
                }

                body = bodyInterface->CreateBody( creation );

                if ( !body ) {
                    DisableBody( entity, "Physics body capacity exceeded." );
                    continue;
                }

                state.mBodyID = body->GetID();
                state.mPosition = tiles.mPosition;
                state.mRotation = tiles.mRotation;
                state.mPreviousPose = state.mSimulatedPose = BodyPose{ tiles.mPosition, tiles.mRotation };

                // Into the broadphase with this synchronization's other new bodies.
                mPendingStaticBodies.push_back( body->GetID() );
            }

            // Pose, layer, sensor and material, as for any other body.
            SynchronizeBodyProperties( entity, tiles.mPosition, tiles.mRotation, tiles.mTrigger, true );
        }
    }
}// namespace mikoto::physics
