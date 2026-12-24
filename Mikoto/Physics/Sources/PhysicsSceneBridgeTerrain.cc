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

// Height fields stream with the world partition.
//
// While a world partition is built, a height field collider is cut into square tiles of the
// partition's cell size ( Horizon's tile size, 256 m by default ). A tile loads when the nearest
// streaming source comes within the load radius of it and unloads beyond the unload radius,
// exactly like a cell. Loaded tiles are height fields cut from the collider's shared samples
// and gathered into one static compound actor, so contacts, queries and the scene still see a
// single body per entity. Adjacent tiles share their border row, so the surface has no seams.

#include <Scene/WorldPartition.hh>

#include <Physics/PhysicsSceneBridgeInternal.hh>

namespace mikoto::physics {

    using namespace mikoto::core;

    // A height field is padded to at least two blocks of two samples.
    static constexpr u32 kMinimumTileSamples{ 4 };

    // Tiles per side are encoded in a u32 key: tile z * side + tile x.
    static constexpr u32 kMaximumTilesPerSide{ 1u << 15 };

    /** The samples of one tile, quads + 1 per side so neighbours share their border. Samples
     * past the source keep the no-collision value. @return Null when nothing collides.
     */
    static auto CutTerrainTile( const IPhysicsEngine &engine, const ColliderShapeDescription &desc, const u32 firstX, const u32 firstZ, const u32 quads ) -> ShapeHandle {
        const auto count{ desc.mSampleCount };
        const auto samples{ eastl::max( kMinimumTileSamples, quads + 1 ) };
        const auto &source{ *desc.mHeights };

        auto heights{ eastl::make_shared<eastl::vector<f32>>( usize{ samples } * samples, kHeightFieldNoCollision ) };
        bool collides{};

        for ( u32 z{}; z < samples && firstZ + z < count; ++z ) {
            for ( u32 x{}; x < samples && firstX + x < count; ++x ) {
                const auto height{ source[usize{ firstZ + z } * count + firstX + x] };
                ( *heights )[usize{ z } * samples + x] = height;
                collides |= height != kHeightFieldNoCollision;
            }
        }

        if ( !collides ) {
            return {};
        }

        // The same placement as the whole field: sample ( x, z ) at offset + spacing ( x, h, z ).
        const auto spacing{ desc.mDimensions * glm::abs( desc.mScale ) };
        const auto offset{ desc.mOffset * desc.mScale + float3{ static_cast<f32>( firstX ) * spacing.x, 0.0f, static_cast<f32>( firstZ ) * spacing.z } };

        ColliderShapeDescription tile{};
        tile.mKind = ColliderShapeKind::eHeightField;
        tile.mDimensions = spacing;
        tile.mOffset = offset;
        tile.mSampleCount = samples;
        tile.mHeights = eastl::move( heights );

        eastl::string error{};
        auto shape{ engine.CookShape( tile, error ) };

        if ( !shape ) {
            MKT_CORE_LOGGER_ERROR( "Terrain tile ( {}, {} ) could not be cooked: {}", firstX, firstZ, error.c_str() );
        }

        return shape;
    }

    auto PhysicsSceneBridge::ReadHeightSamples( const asset::Heightmap *heights, const renderer::TerrainHoleMap *holes, const uint2 size, const u32 count ) -> eastl::vector<f32> {
        // HeightFieldShapeTest: a square grid, with no-collision samples padding a rectangle.
        eastl::vector<f32> samples( static_cast<usize>( count ) * count, kHeightFieldNoCollision );
        const bool isSameGrid{ heights && heights->GetWidth() == size.x && heights->GetHeight() == size.y };
        const bool hasHoles{ holes && holes->mWidth == size.x - 1 && holes->mHeight == size.y - 1 };

        // A sample without collision opens every quad around it, so only one inside a hole can be
        // one. A hole a single quad wide stays solid.
        const auto isInHole{ [&]( const u32 x, const u32 z ) {
            for ( u32 quadZ{ z > 0 ? z - 1 : 0 }; quadZ <= eastl::min( z, holes->mHeight - 1 ); ++quadZ ) {
                for ( u32 quadX{ x > 0 ? x - 1 : 0 }; quadX <= eastl::min( x, holes->mWidth - 1 ); ++quadX ) {
                    if ( !holes->IsOpen( quadX, quadZ ) ) {
                        return false;
                    }
                }
            }

            return true;
        } };

        for ( u32 z{}; z < size.y; ++z ) {
            for ( u32 x{}; x < size.x; ++x ) {
                if ( hasHoles && isInHole( x, z ) ) {
                    continue;
                }

                auto &sample{ samples[static_cast<usize>( z ) * count + x] };

                if ( isSameGrid ) {
                    sample = heights->Load( x, z );
                }
                else {
                    sample = heights ? heights->Sample( float2{ x, z } / float2{ size - 1u } ) : 0.0f;
                }
            }
        }

        return samples;
    }

    auto PhysicsSceneBridge::FindHeightEdit( const eastl::shared_ptr<const eastl::vector<f32>> &before, const eastl::vector<f32> &after, const u32 count ) -> HeightEdit {
        HeightEdit edit{ .mFirst = uint2{ count }, .mBefore = before };

        if ( !before || before->size() != after.size() ) {
            return { .mEnd = uint2{ count } };
        }

        for ( u32 z{}; z < count; ++z ) {
            const auto row{ after.begin() + static_cast<usize>( z ) * count };
            const auto old{ before->begin() + static_cast<usize>( z ) * count };
            const auto first{ static_cast<u32>( eastl::mismatch( row, row + count, old ).first - row ) };

            if ( first == count ) {
                continue;
            }

            u32 end{ count };

            while ( row[end - 1] == old[end - 1] ) {
                --end;
            }

            edit.mFirst = glm::min( edit.mFirst, uint2{ first, z } );
            edit.mEnd = glm::max( edit.mEnd, uint2{ end, z + 1 } );
        }

        // Nothing changed.
        if ( edit.mEnd.x == 0 ) {
            edit.mFirst = {};
        }

        return edit;
    }

    auto PhysicsSceneBridge::IsTerrainStreaming() const -> bool {
        return mScene.GetPartitionSettings().mEnabled && mScene.GetPartition().IsBuilt();
    }

    auto PhysicsSceneBridge::SynchronizeTerrainTiles( const entt::entity entity, const ColliderShapeDescription &description,
        const double3 &position, const quat &rotation, const bool trigger ) -> void {
        auto &state{ mEntityBodies.at( entity ) };
        const bool entering{ !mTerrainTiles.contains( entity ) };
        auto &tiles{ mTerrainTiles[entity] };

        // The single body of the whole field gives way to the tile compound.
        if ( entering && state.mActor.IsValid() ) {
            RemoveJoints( entity );
            RemoveBridges( entity );
            RemoveVehicle( entity );
            ReleaseActor( state.mActor );
            state.mActor = {};
        }

        // Other samples, spacing or scale invalidate every tile cut so far.
        if ( !( tiles.mDescription == description ) ) {
            auto before{ tiles.mDescription };
            const bool isKnownEdit{ before.mHeights && before.mHeights == state.mHeightEdit.mBefore };
            before.mHeights = description.mHeights;

            // New samples only invalidate the tiles they are in. Neighbours share their border.
            if ( isKnownEdit && before == description && tiles.mQuads > 0 ) {
                const auto &edit{ state.mHeightEdit };

                for ( auto tile{ tiles.mShapes.begin() }; tile != tiles.mShapes.end(); ) {
                    const uint2 first{ uint2{ tile->first % tiles.mSide, tile->first / tiles.mSide } * tiles.mQuads };
                    const bool isEdited{ glm::all( glm::lessThan( first, edit.mEnd ) ) && glm::all( glm::greaterThan( first + tiles.mQuads + 1u, edit.mFirst ) ) };

                    if ( isEdited ) {
                        tile = tiles.mShapes.erase( tile );
                    }
                    else {
                        ++tile;
                    }
                }
            }
            else {
                tiles.mShapes.clear();
            }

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

    auto PhysicsSceneBridge::FlagTerrainModeChanges() -> void {
        const bool streaming{ IsTerrainStreaming() };
        auto &registry{ mScene.GetRegistry() };

        // Entering or leaving partition streaming rebuilds every height field in the other form.
        for ( const auto entity: registry.view<scene::HeightFieldColliderComponent>() ) {
            if ( mEntityBodies.contains( entity ) && streaming != mTerrainTiles.contains( entity ) ) {
                mStructureChanges.insert( entity );
            }
        }
    }

    auto PhysicsSceneBridge::StreamTerrainTiles() -> void {
        if ( mTerrainTiles.empty() ) {
            return;
        }

        MKT_BEGIN_PROFILER();

        const auto &settings{ mScene.GetPartitionSettings() };
        const auto sources{ scene::WorldPartition::GetSources( mScene ) };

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
            tiles.mQuads = quads;
            tiles.mSide = side;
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
                        tiles.mShapes.emplace( key, CutTerrainTile( mEngine, desc, x * quads, z * quads, quads ) );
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
            ColliderShapeDescription compound{};
            compound.mKind = ColliderShapeKind::eCompound;

            for ( const auto &[key, shape]: tiles.mShapes ) {
                if ( shape ) {
                    compound.mParts.push_back( { shape, core::float3{}, core::quat{ 1, 0, 0, 0 } } );
                }
            }

            auto &state{ mEntityBodies.at( entity ) };

            if ( compound.mParts.empty() ) {
                if ( state.mActor.IsValid() ) {
                    RemoveJoints( entity );
                    ReleaseActor( state.mActor );
                    state.mActor = {};
                }

                continue;
            }

            eastl::string error{};
            const auto shape{ mEngine.CookShape( compound, error ) };

            if ( !shape ) {
                MKT_CORE_LOGGER_ERROR( "Terrain tiles could not be combined: {}", error.c_str() );
                continue;
            }

            if ( state.mActor.IsValid() ) {
                mWorld->SetActorShape( state.mActor, shape, false, PhysicsActivation::eLeaveAsleep );
            }
            else {
                auto description{ ReadActorDescription( entity, tiles.mPosition, tiles.mRotation, tiles.mTrigger ) };
                description.mShape = shape;
                description.mMotion = PhysicsMotionType::eStatic;
                PhysicsActorID actor{};
                mWorld->CreateActors( { &description, 1 }, { &actor, 1 } );

                if ( !actor.IsValid() ) {
                    DisableBody( entity, "Physics body capacity exceeded." );
                    continue;
                }

                state.mActor = actor;
                state.mPosition = tiles.mPosition;
                state.mRotation = tiles.mRotation;
                state.mPreviousPose = state.mSimulatedPose = PhysicsPose{ tiles.mPosition, tiles.mRotation };

                // Into the simulation with this synchronization's other new bodies.
                mPendingStaticBodies.push_back( actor );
            }

            // Pose, layer, sensor and material, as for any other body.
            SynchronizeBodyProperties( entity, tiles.mPosition, tiles.mRotation, tiles.mTrigger, true );
        }
    }
}// namespace mikoto::physics
