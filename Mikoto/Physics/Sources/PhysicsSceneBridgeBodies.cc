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

#include <thread>

#include <Scene/WaterSurface.hh>

#include <Threading/TaskService.hh>

#include <Physics/PhysicsSceneBridgeInternal.hh>

namespace mikoto::physics {

    using namespace mikoto::core;

    // Height fields: at most this many samples per side, padded to a square grid of at least
    // kMinimumHeightFieldSamples ( HeightFieldShapeTest ).
    static constexpr core::u32 kMaximumHeightFieldSamples{ 4096 };
    static constexpr core::u32 kMinimumHeightFieldSamples{ 4 };

    // Compound colliders may nest this deep before a reference loop is assumed.
    static constexpr core::usize kMaximumCompoundDepth{ 32 };

    // Shear larger than this ( squared skew ) makes a transform unusable for physics.
    static constexpr core::f32 kShearEpsilonSquared{ 0.000001f };

    // Inverse masses closer than this are the same mass.
    static constexpr core::f32 kInverseMassEpsilon{ 0.0000001f };

    // A kinematic body moved farther than this in one edit is placed there, not swept: a sweep
    // that long would fling whatever it touches.
    static constexpr core::f64 kKinematicSweepLimit{ 2.0 };

    /** A tile map's solid cells as few rectangles: each takes the widest free run of a row, then
     * grows upward while the rows above hold the same run. Merged floors have no inner seams for
     * a sliding body to catch on ( Box2D's ghost collisions:
     * https://box2d.org/posts/2020/06/ghost-collisions/ ).
     * @returns Pairs of points in the actor's space: lower left, then upper right.
     */
    static auto MergeSolidCells( const scene::TilemapComponent &tilemap ) -> eastl::vector<core::float2> {
        const auto width{ tilemap.GetWidth() };
        const auto height{ tilemap.GetHeight() };
        const auto cell{ tilemap.mCellSize };
        const auto first{ tilemap.mFirstCell };
        eastl::vector<bool> used( static_cast<core::usize>( width * height ), false );
        eastl::vector<core::float2> rectangles{};

        const auto isFree = [&]( const core::i32 x, const core::i32 y ) {
            const auto *entry{ tilemap.FindLegend( tilemap.GetTile( first.x + x, first.y + y ) ) };
            return entry != nullptr && entry->mSolid && !used[static_cast<core::usize>( y * width + x )];
        };

        for ( core::i32 y{}; y < height; ++y ) {
            for ( core::i32 x{}; x < width; ++x ) {
                if ( !isFree( x, y ) ) {
                    continue;
                }

                core::i32 right{ x };

                while ( right + 1 < width && isFree( right + 1, y ) ) {
                    ++right;
                }

                core::i32 top{ y };

                const auto rowFree = [&]( const core::i32 row ) {
                    for ( core::i32 column{ x }; column <= right; ++column ) {
                        if ( !isFree( column, row ) ) {
                            return false;
                        }
                    }

                    return true;
                };

                while ( top + 1 < height && rowFree( top + 1 ) ) {
                    ++top;
                }

                for ( core::i32 row{ y }; row <= top; ++row ) {
                    for ( core::i32 column{ x }; column <= right; ++column ) {
                        used[static_cast<core::usize>( row * width + column )] = true;
                    }
                }

                rectangles.push_back( core::float2{ first + core::int2{ x, y } } * cell );
                rectangles.push_back( core::float2{ first + core::int2{ right + 1, top + 1 } } * cell );
            }
        }

        return rectangles;
    }

    auto PhysicsSceneBridge::ReadCollider2DDescription( const entt::entity entity, ColliderShapeDescription &desc, bool &trigger ) -> bool {
        auto &registry{ mScene.GetRegistry() };

        // Every 2D collider needs a 2D world; a 3D scene keeps the component with a warning.
        const auto require = [&]<typename T>( const char *name ) {
            if ( !CheckSupported<T>( name ) ) {
                MKT_THROW_RUNTIME_ERROR( "2D colliders need a 2D scene ( Simulation Settings: dimension 2D, Box2D )." );
            }
        };

        const auto offset = []( const core::float2 &value ) {
            return core::float3{ value, 0.0f };
        };

        if ( const auto *collider{ registry.try_get<scene::BoxCollider2DComponent>( entity ) } ) {
            require.template operator()<scene::BoxCollider2DComponent>( "BoxCollider2DComponent" );
            desc.mKind = ColliderShapeKind::eBox;
            desc.mDimensions = core::float3{ collider->GetSize() * 0.5f, 0.0f };
            desc.mOffset = offset( collider->GetOffset() );
            trigger = collider->IsTrigger();
        }
        else if ( const auto *collider{ registry.try_get<scene::CircleCollider2DComponent>( entity ) } ) {
            require.template operator()<scene::CircleCollider2DComponent>( "CircleCollider2DComponent" );
            desc.mKind = ColliderShapeKind::eSphere;
            desc.mDimensions.x = collider->GetRadius();
            desc.mOffset = offset( collider->GetOffset() );
            trigger = collider->IsTrigger();
        }
        else if ( const auto *collider{ registry.try_get<scene::CapsuleCollider2DComponent>( entity ) } ) {
            require.template operator()<scene::CapsuleCollider2DComponent>( "CapsuleCollider2DComponent" );
            // The 3D capsule's radius and half height between the caps' centres; lying down
            // when wider than tall, which the description marks with a negative half height.
            const auto size{ collider->GetSize() };
            const bool upright{ size.y >= size.x };
            const auto radius{ ( upright ? size.x : size.y ) * 0.5f };
            const auto halfLength{ glm::max( 0.0f, ( upright ? size.y : size.x ) * 0.5f - radius ) };
            desc.mKind = ColliderShapeKind::eCapsule;
            desc.mDimensions = { radius, upright ? halfLength : -halfLength, 0.0f };
            desc.mOffset = offset( collider->GetOffset() );
            trigger = collider->IsTrigger();
        }
        else if ( const auto *collider{ registry.try_get<scene::PolygonCollider2DComponent>( entity ) } ) {
            require.template operator()<scene::PolygonCollider2DComponent>( "PolygonCollider2DComponent" );
            desc.mKind = ColliderShapeKind::ePolygon2D;
            desc.mPoints2D = collider->GetPoints();
            desc.mOffset = offset( collider->GetOffset() );
            trigger = collider->IsTrigger();
        }
        else if ( const auto *collider{ registry.try_get<scene::EdgeCollider2DComponent>( entity ) } ) {
            require.template operator()<scene::EdgeCollider2DComponent>( "EdgeCollider2DComponent" );
            desc.mKind = ColliderShapeKind::eEdge2D;
            desc.mPoints2D = collider->GetPoints();
            desc.mLoop = collider->IsLoop();
            desc.mOffset = offset( collider->GetOffset() );
            trigger = collider->IsTrigger();
        }
        else if ( const auto *collider{ registry.try_get<scene::TilemapCollider2DComponent>( entity ) } ) {
            require.template operator()<scene::TilemapCollider2DComponent>( "TilemapCollider2DComponent" );
            const auto *tilemap{ registry.try_get<scene::TilemapComponent>( entity ) };

            if ( tilemap == nullptr ) {
                MKT_THROW_RUNTIME_ERROR( "A tile map collider needs a Tilemap on the same actor." );
            }

            desc.mKind = ColliderShapeKind::eRectangles2D;
            desc.mPoints2D = MergeSolidCells( *tilemap );
            trigger = collider->IsTrigger();
        }
        else {
            return false;
        }

        return true;
    }

    auto PhysicsSceneBridge::ReadColliderDescription( const entt::entity entity, bool &trigger, eastl::vector<entt::entity> *ancestry ) -> ColliderShapeDescription {
        auto &registry{ mScene.GetRegistry() };
        auto &state{ mEntityBodies[entity] };
        ColliderShapeDescription desc{};

        if ( const auto *vehicle{ registry.try_get<scene::VehicleComponent>( entity ) } ) {
            desc.mCenterOfMassOffset.y = vehicle->mCenterOfMassOffsetY;
        }

        if ( ReadCollider2DDescription( entity, desc, trigger ) ) {
            return desc;
        }

        // The 3D primitives need a 3D world; a 2D scene keeps them with a warning.
        const auto require3D = [&]<typename T>( const char *name ) {
            if ( !CheckSupported<T>( name ) ) {
                MKT_THROW_RUNTIME_ERROR( "This scene's physics is 2D: use the 2D colliders ( Box Collider 2D, Circle Collider 2D, ... )." );
            }
        };

        if ( const auto *collider{ registry.try_get<scene::CompoundColliderComponent>( entity ) } ) {
            desc.mKind = ColliderShapeKind::eCompound;
            desc.mOffset = collider->GetOffset();
            desc.mMutable = collider->GetMode() == scene::CompoundColliderMode::eMutable;
            trigger = collider->IsTrigger();
            eastl::vector<entt::entity> ancestors{};
            ReadCompound( entity, desc, ancestry ? *ancestry : ancestors );
        }
        else if ( const auto *collider{ registry.try_get<scene::HeightFieldColliderComponent>( entity ) } ) {
            if ( !CheckSupported<scene::HeightFieldColliderComponent>( "HeightFieldColliderComponent" ) ) {
                MKT_THROW_RUNTIME_ERROR( "Height fields are not supported by this scene's physics engine." );
            }

            desc.mKind = ColliderShapeKind::eHeightField;
            trigger = collider->IsTrigger();
            ReadHeightField( entity, desc );
        }
        else if ( const auto *collider{ registry.try_get<scene::PlaneColliderComponent>( entity ) } ) {
            require3D.template operator()<scene::PlaneColliderComponent>( "PlaneColliderComponent" );
            desc.mKind = ColliderShapeKind::ePlane;
            desc.mDimensions = collider->GetNormal();
            desc.mPlaneDistance = collider->GetDistance();
            desc.mOffset = collider->GetOffset();
            trigger = collider->IsTrigger();
        }
        else if ( const auto *collider{ registry.try_get<scene::CylinderColliderComponent>( entity ) } ) {
            require3D.template operator()<scene::CylinderColliderComponent>( "CylinderColliderComponent" );
            desc.mKind = ColliderShapeKind::eCylinder;
            desc.mDimensions = { collider->GetRadius(), collider->GetHalfHeight(), 0 };
            desc.mOffset = collider->GetOffset();
            trigger = collider->IsTrigger();
        }
        else if ( const auto *collider{ registry.try_get<scene::TaperedCapsuleColliderComponent>( entity ) } ) {
            require3D.template operator()<scene::TaperedCapsuleColliderComponent>( "TaperedCapsuleColliderComponent" );
            desc.mKind = ColliderShapeKind::eTaperedCapsule;
            desc.mDimensions = { collider->GetTopRadius(), collider->GetHalfHeight(), collider->GetBottomRadius() };
            desc.mOffset = collider->GetOffset();
            trigger = collider->IsTrigger();
        }
        else if ( const auto *collider{ registry.try_get<scene::TaperedCylinderColliderComponent>( entity ) } ) {
            require3D.template operator()<scene::TaperedCylinderColliderComponent>( "TaperedCylinderColliderComponent" );
            desc.mKind = ColliderShapeKind::eTaperedCylinder;
            desc.mDimensions = { collider->GetTopRadius(), collider->GetHalfHeight(), collider->GetBottomRadius() };
            desc.mOffset = collider->GetOffset();
            trigger = collider->IsTrigger();
        }
        else if ( const auto *collider{ registry.try_get<scene::MeshColliderComponent>( entity ) } ) {
            if ( !CheckSupported<scene::MeshColliderComponent>( "MeshColliderComponent" ) ) {
                MKT_THROW_RUNTIME_ERROR( "Mesh colliders are not supported by this scene's physics engine." );
            }

            desc.mKind = ColliderShapeKind::eMesh;
            desc.mOffset = collider->GetOffset();
            desc.mIsConvex = collider->IsConvex();
            trigger = collider->IsTrigger();

            if ( const auto *mesh{ registry.try_get<scene::MeshComponent>( entity ) }; mesh && mesh->GetMesh() ) {
                state.mModel = mesh->GetModel();
                desc.mVertices = mesh->GetMesh()->GetCollisionVertices();
                desc.mIndices = mesh->GetMesh()->GetCollisionIndices();
            }
        }
        else if ( const auto *collider{ registry.try_get<scene::CapsuleColliderComponent>( entity ) } ) {
            require3D.template operator()<scene::CapsuleColliderComponent>( "CapsuleColliderComponent" );
            desc.mKind = ColliderShapeKind::eCapsule;
            desc.mDimensions = { collider->GetRadius(), collider->GetHalfHeight(), 0 };
            desc.mOffset = collider->GetOffset();
            trigger = collider->IsTrigger();
        }
        else if ( const auto *collider{ registry.try_get<scene::SphereColliderComponent>( entity ) } ) {
            require3D.template operator()<scene::SphereColliderComponent>( "SphereColliderComponent" );
            desc.mKind = ColliderShapeKind::eSphere;
            desc.mDimensions.x = collider->GetRadius();
            desc.mOffset = collider->GetOffset();
            trigger = collider->IsTrigger();
        }
        else if ( const auto *collider{ registry.try_get<scene::BoxColliderComponent>( entity ) } ) {
            require3D.template operator()<scene::BoxColliderComponent>( "BoxColliderComponent" );
            desc.mDimensions = collider->GetHalfExtents();
            desc.mOffset = collider->GetOffset();
            trigger = collider->IsTrigger();
        }

        return desc;
    }

    auto PhysicsSceneBridge::ReadActorDescription( const entt::entity entity, const core::double3 &position, const core::quat &rotation, const bool trigger ) const -> PhysicsActorDescription {
        const auto &registry{ mScene.GetRegistry() };
        const auto *rb{ registry.try_get<scene::RigidBodyComponent>( entity ) };

        PhysicsActorDescription description{
            .mPose = { position, rotation },
            .mMotion = GetMotionType( rb ),
            .mFriction = kColliderOnlyFriction,
            .mTrigger = trigger,
        };

        if ( rb ) {
            description.mFriction = rb->GetFriction();
            description.mRestitution = rb->GetRestitution();
            description.mGravityFactor = rb->UseGravity() ? 1.0f : 0.0f;
            description.mLinearVelocity = rb->GetLinearVelocity();
            description.mAngularVelocity = rb->GetAngularVelocity();
            description.mMass = rb->GetMass();
            description.mFreezeRotation = rb->IsRotationFrozen();
        }

        if ( const auto *tag{ registry.try_get<scene::TagComponent>( entity ) } ) {
            description.mUserData = tag->GetGuid();
            description.mLayer = tag->GetLayer();
        }

        return description;
    }

    // One insert for every body this synchronization created, instead of one each
    // ( Jolt: AddBodiesPrepare / AddBodiesFinalize ).
    auto PhysicsSceneBridge::AddPendingBodies() -> void {
        MKT_BEGIN_PROFILER();

        const auto add = [&]( eastl::vector<PhysicsActorID> &actors, const PhysicsActivation activation ) {
            if ( actors.empty() ) {
                return;
            }

            auto batch{ mWorld->PrepareActors( actors ) };
            mWorld->CommitActors( batch, activation );
            actors.clear();
        };

        add( mPendingStaticBodies, PhysicsActivation::eLeaveAsleep );
        add( mPendingMovingBodies, PhysicsActivation::eActivate );
    }

    auto PhysicsSceneBridge::ReleaseActor( const PhysicsActorID actor ) -> void {
        if ( !actor.IsValid() ) {
            return;
        }

        // An actor still waiting for its batch was never inserted.
        const auto pending = [actor]( eastl::vector<PhysicsActorID> &actors ) {
            const auto found{ eastl::find( actors.begin(), actors.end(), actor ) };

            if ( found == actors.end() ) {
                return false;
            }

            actors.erase( found );
            return true;
        };

        if ( !pending( mPendingMovingBodies ) && !pending( mPendingStaticBodies ) ) {
            mWorld->RemoveActors( { &actor, 1 } );
        }

        mWorld->DestroyActors( { &actor, 1 } );
    }

    // A loader job cooks the shapes, creates the bodies and prepares their insert, without
    // affecting the running simulation. Jolt: "Sections of the simulation can be loaded /
    // unloaded in the background" ( https://github.com/jrouwe/JoltPhysics ).
    auto PhysicsSceneBridge::StartBackgroundBatch() -> void {
        if ( !mStagingBatch || mStagingBatch->mEntities.empty() ) {
            mStagingBatch.reset();
            return;
        }

        MKT_BEGIN_PROFILER();

        auto batch{ eastl::move( mStagingBatch ) };
        batch->mErrors.resize( batch->mEntities.size() );
        batch->mIDs.resize( batch->mEntities.size() );
        mBackgroundBatches.push_back( batch );

        auto job{ [batch, engine = &mEngine, world = mWorld.get()] {
            for ( core::usize index{}; index < batch->mEntities.size(); ++index ) {
                batch->mActors[index].mShape = engine->CookShape( batch->mShapes[index], batch->mErrors[index] );
            }

            // Uncooked shapes leave their handle invalid; the batch holds the rest.
            world->CreateActors( batch->mActors, batch->mIDs );
            batch->mBatch = world->PrepareActors( batch->mIDs );
            batch->mDone.store( true, eastl::memory_order_release );
        } };

        if ( auto *tasks{ threading::TaskService::GetPtr() } ) {
            tasks->ExecuteWorkerTask( eastl::move( job ) );
        }
        else {
            job();
        }
    }

    auto PhysicsSceneBridge::FinishBackgroundBatches() -> void {
        if ( mBackgroundBatches.empty() ) {
            return;
        }

        MKT_BEGIN_PROFILER();
        const auto &registry{ mScene.GetRegistry() };

        for ( auto it{ mBackgroundBatches.begin() }; it != mBackgroundBatches.end(); ) {
            auto &batch{ **it };

            if ( !batch.mDone.load( eastl::memory_order_acquire ) ) {
                ++it;
                continue;
            }

            // An entity removed or rebuilt meanwhile invalidates the whole batch: Jolt commits
            // or aborts a batch as a unit. The survivors are rebuilt by this synchronization.
            const auto current = [&]( const entt::entity entity ) {
                const auto found{ mEntityBodies.find( entity ) };
                return registry.valid( entity ) && found != mEntityBodies.end() && found->second.mPendingBatch == batch.mToken;
            };

            const bool stale{ eastl::any_of( batch.mEntities.begin(), batch.mEntities.end(), [&]( const entt::entity entity ) {
                return !current( entity );
            } ) };

            if ( stale ) {
                mWorld->AbortActors( batch.mBatch );
                mWorld->DestroyActors( batch.mIDs );
            }
            else {
                mWorld->CommitActors( batch.mBatch, PhysicsActivation::eActivate );
            }

            for ( core::usize index{}; index < batch.mEntities.size(); ++index ) {
                const auto entity{ batch.mEntities[index] };

                if ( !current( entity ) ) {
                    continue;
                }

                auto &state{ mEntityBodies.at( entity ) };
                state.mPendingBatch = 0;

                // Rebuilt or refreshed by this synchronization: properties, rigid-body handle, inputs.
                mStructureChanges.insert( entity );

                if ( stale ) {
                    continue;
                }

                const auto &actor{ batch.mActors[index] };

                if ( !batch.mIDs[index].IsValid() ) {
                    state.mDescription = batch.mShapes[index];
                    DisableBody( entity, batch.mErrors[index].empty() ? "Physics body capacity exceeded." : batch.mErrors[index].c_str() );
                    state.mCookingFailed = !batch.mErrors[index].empty();
                    continue;
                }

                state.mActor = batch.mIDs[index];
                state.mDescription = batch.mShapes[index];
                state.mShape = actor.mShape;
                state.mShapeValid = true;
                state.mCookingFailed = false;
                state.mPosition = actor.mPose.mPosition;
                state.mRotation = actor.mPose.mRotation;
                state.mPreviousPose = state.mSimulatedPose = actor.mPose;
                state.mLinearVelocity = actor.mLinearVelocity;
                state.mAngularVelocity = actor.mAngularVelocity;
            }

            it = mBackgroundBatches.erase( it );
        }
    }

    auto PhysicsSceneBridge::WaitForBackgroundBatches() -> void {
        for ( const auto &batch: mBackgroundBatches ) {
            while ( !batch->mDone.load( eastl::memory_order_acquire ) ) {
                std::this_thread::yield();
            }

            mWorld->AbortActors( batch->mBatch );
            mWorld->DestroyActors( batch->mIDs );

            for ( const auto entity: batch->mEntities ) {
                if ( const auto found{ mEntityBodies.find( entity ) }; found != mEntityBodies.end() && found->second.mPendingBatch == batch->mToken ) {
                    found->second.mPendingBatch = 0;
                    mStructureChanges.insert( entity );
                }
            }
        }

        mBackgroundBatches.clear();
        mStagingBatch.reset();
    }

    auto PhysicsSceneBridge::DisableBody( const entt::entity entity, const char *message ) -> void {
        auto &state{ mEntityBodies.at( entity ) };
        auto *rb{ mScene.GetRegistry().try_get<scene::RigidBodyComponent>( entity ) };
        const bool changed{ state.mError != message };

        if ( state.mActor.IsValid() ) {
            RemoveJoints( entity );
            RemoveBridges( entity );
            RemoveVehicle( entity );
            ReleaseActor( state.mActor );
        }

        state.mActor = {};
        state.mShapeValid = false;
        state.mShape.Reset();
        state.mError = message;

        if ( rb ) {
            rb->RemoveBodyID();
        }

        if ( changed ) {
            MKT_CORE_LOGGER_WARN( "Collider disabled: {}", state.mError.c_str() );
        }
    }

    auto PhysicsSceneBridge::SynchronizeEntity( const entt::entity entity, const bool background ) -> void {
        MKT_BEGIN_PROFILER();
        auto &registry{ mScene.GetRegistry() };
        const auto &tr{ registry.get<scene::TransformComponent>( entity ) };
        const auto *rb{ registry.try_get<scene::RigidBodyComponent>( entity ) };
        auto &state{ mEntityBodies[entity] };

        ColliderShapeDescription desc{};
        bool trigger{};

        try {
            desc = ReadColliderDescription( entity, trigger );
        } catch ( const std::exception &error ) {
            DisableBody( entity, error.what() );
            return;
        }

        // Rotation, scale and shear come from the float matrix; the position from the double pose.
        core::float3 relativePosition{}, skew{};
        core::quat rotation{};
        core::float4 perspective{};
        const bool validTransform{ glm::decompose( tr.GetWorldTransform(), desc.mScale, rotation, relativePosition, skew, perspective ) };
        const auto position{ tr.GetWorldPosition() };

        const auto motion{ GetMotionType( rb ) };
        const bool triangleMesh{ ( desc.mKind == ColliderShapeKind::eMesh && !desc.mIsConvex ) || desc.mKind == ColliderShapeKind::eHeightField || desc.mKind == ColliderShapeKind::ePlane };

        if ( !validTransform || glm::length2( skew ) > kShearEpsilonSquared ) {
            DisableBody( entity, "Physics requires a transform without shear. Use uniform scale on rotated parents." );
            return;
        }

        if ( triangleMesh && motion != PhysicsMotionType::eStatic ) {
            DisableBody( entity, "Triangle mesh, plane and heightfield colliders require a static body." );
            return;
        }

        if ( trigger && !HasCapabilities( GetCapabilities(), PhysicsCapabilityFlagsBits::Triggers ) ) {
            ReportUnsupported( "Trigger colliders", PhysicsCapabilityFlagsBits::Triggers );
            DisableBody( entity, "Triggers are not supported by this scene's physics engine." );
            return;
        }

        rotation = glm::normalize( rotation );

        // While the world partition streams, height fields load per tile.
        if ( desc.mKind == ColliderShapeKind::eHeightField && IsTerrainStreaming() ) {
            SynchronizeTerrainTiles( entity, desc, position, rotation, trigger );
            return;
        }

        // Back to one body: the tile compound must not pass for the cooked shape.
        if ( mTerrainTiles.erase( entity ) != 0 ) {
            ReleaseActor( state.mActor );
            state.mActor = {};
            state.mShapeValid = false;
        }

        const auto activation{ GetActivation( motion ) };
        const bool shapeChanged{ !state.mShapeValid || !( state.mDescription == desc ) };

        if ( shapeChanged ) {
            // Dug or raised ground: only its samples changed, and the shape can take them.
            if ( desc.mKind == ColliderShapeKind::eHeightField && state.mShapeValid && state.mActor.IsValid() && state.mDescription.mHeights == state.mHeightEdit.mBefore ) {
                auto before{ state.mDescription };
                before.mHeights = desc.mHeights;

                if ( before == desc && mWorld->SetActorHeights( state.mActor, desc, state.mHeightEdit.mFirst, state.mHeightEdit.mEnd ) ) {
                    state.mDescription = desc;
                    SynchronizeBodyProperties( entity, position, rotation, trigger, true );
                    return;
                }
            }

            RemoveJoints( entity );
            RemoveBridges( entity );
            RemoveVehicle( entity );

            if ( state.mCookingFailed && state.mDescription == desc ) {
                return;
            }

            // A new body of a large set: cooked, created and prepared on a loader job.
            if ( background && !state.mActor.IsValid() ) {
                if ( !mStagingBatch ) {
                    mStagingBatch = eastl::make_shared<BackgroundBatch>();
                    mStagingBatch->mToken = mNextBatchToken++;
                }

                mStagingBatch->mEntities.push_back( entity );
                mStagingBatch->mShapes.push_back( desc );
                mStagingBatch->mModels.push_back( state.mModel );
                mStagingBatch->mActors.push_back( ReadActorDescription( entity, position, rotation, trigger ) );
                state.mPendingBatch = mStagingBatch->mToken;
                state.mCookingFailed = false;
                return;
            }

            eastl::string cookingError{};
            auto cooked{ mEngine.CookShape( desc, cookingError ) };

            if ( !cooked ) {
                state.mDescription = desc;
                DisableBody( entity, cookingError.c_str() );
                state.mCookingFailed = true;
                return;
            }

            state.mCookingFailed = false;

            if ( state.mActor.IsValid() ) {
                PhysicsActorState current{};

                // Static-only shapes have no motion properties: recreate only when crossing that boundary.
                if ( mWorld->ReadActor( state.mActor, current ) && triangleMesh != current.mMustBeStatic ) {
                    RemoveBridges( entity );
                    RemoveVehicle( entity );
                    ReleaseActor( state.mActor );
                    state.mActor = {};
                }
                else {
                    mWorld->SetActorShape( state.mActor, cooked, !triangleMesh, activation );
                }
            }

            if ( !state.mActor.IsValid() ) {
                auto description{ ReadActorDescription( entity, position, rotation, trigger ) };
                description.mShape = cooked;
                PhysicsActorID actor{};
                mWorld->CreateActors( { &description, 1 }, { &actor, 1 } );

                if ( !actor.IsValid() ) {
                    DisableBody( entity, "Physics body capacity exceeded." );
                    return;
                }

                state.mActor = actor;

                // Into the simulation with this synchronization's other new bodies.
                ( activation == PhysicsActivation::eActivate ? mPendingMovingBodies : mPendingStaticBodies ).push_back( actor );
                state.mPosition = position;
                state.mRotation = rotation;
                state.mPreviousPose = state.mSimulatedPose = PhysicsPose{ position, rotation };
                state.mLinearVelocity = description.mLinearVelocity;
                state.mAngularVelocity = description.mAngularVelocity;
            }

            state.mDescription = desc;
            state.mShape = eastl::move( cooked );
            state.mShapeValid = true;
        }

        SynchronizeBodyProperties( entity, position, rotation, trigger, shapeChanged );
    }

    auto PhysicsSceneBridge::SynchronizeBodyProperties( const entt::entity entity, const core::double3 &position,
        const core::quat &rotation, const bool trigger, const bool shapeChanged ) -> void {
        auto &state{ mEntityBodies.at( entity ) };
        PhysicsActorState current{};

        if ( !mWorld->ReadActor( state.mActor, current ) ) {
            return;
        }

        auto *rb{ mScene.GetRegistry().try_get<scene::RigidBodyComponent>( entity ) };
        const auto motion{ GetMotionType( rb ) };
        const auto activation{ GetActivation( motion ) };
        const bool motionChanged{ current.mMotion != motion };
        bool propertiesEdited{};
        state.mError.clear();

        if ( motionChanged ) {
            RemoveBridges( entity );
            RemoveVehicle( entity );
            mWorld->SetActorMotion( state.mActor, motion, activation );
        }

        if ( current.mTrigger != trigger ) {
            RemoveBridges( entity );
            RemoveVehicle( entity );
            mWorld->SetActorTrigger( state.mActor, trigger );
            propertiesEdited = true;
        }

        const bool poseEdited{ glm::length2( position - state.mPosition ) > kPoseEpsilonSquared ||
                               glm::abs( glm::dot( rotation, state.mRotation ) ) < kRotationEpsilonDot };

        // A kinematic body the scene moves travels there over the next step, as a velocity, so
        // what stands on it rides along ( a teleport leaves riders behind ).
        const bool sweep{ motion == PhysicsMotionType::eKinematic && poseEdited && !motionChanged && !shapeChanged &&
                          glm::length( position - state.mPosition ) < kKinematicSweepLimit };

        if ( sweep ) {
            state.mKinematicTarget = PhysicsPose{ position, rotation };

            if ( !state.mKinematicMoving ) {
                state.mKinematicMoving = true;
                mKinematicMoves.push_back( entity );
            }
        }
        else if ( motion == PhysicsMotionType::eStatic || poseEdited || motionChanged ) {
            mWorld->SetActorPose( state.mActor, PhysicsPose{ position, rotation }, activation );
            state.mKinematicTarget.reset();

            // A moved body restarts from its new pose instead of blending from the old one.
            state.mPreviousPose = state.mSimulatedPose = PhysicsPose{ position, rotation };
        }

        if ( const auto layer{ mScene.GetRegistry().get<scene::TagComponent>( entity ).GetLayer() }; current.mLayer != layer ) {
            mWorld->SetActorLayer( state.mActor, layer );
            propertiesEdited = true;
        }

        if ( rb ) {
            rb->SetBodyID( state.mActor.mValue );

            if ( motion != PhysicsMotionType::eStatic ) {
                if ( rb->GetLinearVelocity() != state.mLinearVelocity || motionChanged ) {
                    mWorld->SetActorLinearVelocity( state.mActor, rb->GetLinearVelocity() );
                }

                if ( rb->GetAngularVelocity() != state.mAngularVelocity || motionChanged ) {
                    mWorld->SetActorAngularVelocity( state.mActor, rb->GetAngularVelocity() );
                }

                const core::f32 gravityFactor{ rb->UseGravity() ? 1.0f : 0.0f };

                if ( current.mGravityFactor != gravityFactor ) {
                    mWorld->SetActorGravityFactor( state.mActor, gravityFactor );
                    propertiesEdited = true;
                }

                if ( current.mFreezeRotation != rb->IsRotationFrozen() ) {
                    mWorld->SetActorFreezeRotation( state.mActor, rb->IsRotationFrozen() );
                }
            }

            if ( motion == PhysicsMotionType::eDynamic && ( shapeChanged || motionChanged || glm::abs( current.mInverseMass - 1.0f / rb->GetMass() ) > kInverseMassEpsilon ) ) {
                mWorld->SetActorMass( state.mActor, rb->GetMass() );
                propertiesEdited = true;
            }

            propertiesEdited |= current.mFriction != rb->GetFriction() || current.mRestitution != rb->GetRestitution();
            mWorld->SetActorMaterial( state.mActor, rb->GetFriction(), rb->GetRestitution() );
            state.mLinearVelocity = rb->GetLinearVelocity();
            state.mAngularVelocity = rb->GetAngularVelocity();
        }

        // Let settled bodies sleep; edits that change their response must wake them.
        if ( propertiesEdited && motion != PhysicsMotionType::eStatic ) {
            mWorld->ActivateActor( state.mActor );
        }

        state.mPosition = position;
        state.mRotation = rotation;
        state.mTrigger = trigger;
    }

    // A target is reached in one step; a step that finds none stops the body, since a kinematic
    // velocity otherwise carries on.
    auto PhysicsSceneBridge::MoveKinematicBodies( const core::f32 step ) -> void {
        eastl::erase_if( mKinematicMoves, [&]( const entt::entity entity ) {
            const auto found{ mEntityBodies.find( entity ) };

            if ( found == mEntityBodies.end() || !found->second.mActor.IsValid() ) {
                return true;
            }

            auto &state{ found->second };

            if ( state.mKinematicTarget ) {
                mWorld->MoveActorKinematic( state.mActor, *state.mKinematicTarget, step );
                state.mKinematicTarget.reset();
                return false;
            }

            mWorld->SetActorVelocity( state.mActor, {}, {} );
            state.mKinematicMoving = false;
            return true;
        } );
    }

    auto PhysicsSceneBridge::ReadBodyInputs( const entt::entity entity ) const -> eastl::optional<BodyInputs> {
        const auto &registry{ mScene.GetRegistry() };

        // Mesh, height field and compound shapes also depend on assets, terrain or other
        // entities, which carry no revision here; those bodies synchronize every update.
        if ( registry.any_of<scene::MeshColliderComponent, scene::HeightFieldColliderComponent, scene::CompoundColliderComponent>( entity ) ) {
            return eastl::nullopt;
        }

        BodyInputs inputs{ .mTransform = registry.get<scene::TransformComponent>( entity ).GetWorldRevision() };

        if ( const auto *rb{ registry.try_get<scene::RigidBodyComponent>( entity ) } ) {
            inputs.mRigidBody = rb->GetRevision();
        }

        scene::ForEachColliderComponent( [&]<typename T>() {
            if constexpr ( eastl::is_base_of_v<core::RevisionTracked, T> ) {
                if ( const auto *collider{ registry.try_get<T>( entity ) } ) {
                    inputs.mCollider += collider->GetRevision();
                }
            }
        } );

        // A tile map collider follows the tile map's edits.
        if ( const auto *tilemap{ registry.try_get<scene::TilemapComponent>( entity ) }; tilemap && registry.all_of<scene::TilemapCollider2DComponent>( entity ) ) {
            inputs.mCollider += tilemap->GetRevision();
        }

        return inputs;
    }

    auto PhysicsSceneBridge::IsBodyCurrent( const entt::entity entity ) const -> bool {
        if ( mStructureChanges.contains( entity ) ) {
            return false;
        }

        const auto found{ mEntityBodies.find( entity ) };

        if ( found == mEntityBodies.end() ) {
            return false;
        }

        // A body on a loader job is settled when its batch commits.
        if ( found->second.mPendingBatch != 0 ) {
            return true;
        }

        if ( !found->second.mShapeValid || !found->second.mInputs || !found->second.mActor.IsValid() ) {
            return false;
        }

        return found->second.mInputs == ReadBodyInputs( entity );
    }

    auto PhysicsSceneBridge::RemoveEntityBody( const entt::entity entity ) -> void {
        MKT_BEGIN_PROFILER();

        RemoveJoints( entity );
        RemoveBridges( entity );
        RemoveVehicle( entity );

        if ( const auto found{ mEntityBodies.find( entity ) }; found != mEntityBodies.end() ) {
            ReleaseActor( found->second.mActor );
            mEntityBodies.erase( found );
        }

        mTerrainTiles.erase( entity );

        auto &registry{ mScene.GetRegistry() };

        if ( registry.valid( entity ) ) {
            if ( auto *rb{ registry.try_get<scene::RigidBodyComponent>( entity ) } ) {
                rb->RemoveBodyID();
            }
        }
    }

    auto PhysicsSceneBridge::GetColliderError( const entt::entity entity ) const -> const char * {
        MKT_BEGIN_PROFILER();

        if ( const auto found{ mJoints.find( entity ) }; found != mJoints.end() && !found->second.mError.empty() ) {
            return found->second.mError.c_str();
        }

        if ( const auto found{ mCharacters.find( entity ) }; found != mCharacters.end() && !found->second.mError.empty() ) {
            return found->second.mError.c_str();
        }

        if ( const auto found{ mSoftBodies.find( entity ) }; found != mSoftBodies.end() && !found->second.mError.empty() ) {
            return found->second.mError.c_str();
        }

        if ( const auto found{ mRagdolls.find( entity ) }; found != mRagdolls.end() && !found->second.mError.empty() ) {
            return found->second.mError.c_str();
        }

        if ( const auto found{ mDestructibles.find( entity ) }; found != mDestructibles.end() && !found->second.mError.empty() ) {
            return found->second.mError.c_str();
        }

        const auto found{ mEntityBodies.find( entity ) };

        return found == mEntityBodies.end() ? "" : found->second.mError.c_str();
    }

    auto PhysicsSceneBridge::AddRigidBody( scene::Actor *entity ) -> void {
        AddCollider( entity );
    }

    auto PhysicsSceneBridge::AddCollider( scene::Actor *entity ) -> void {
        // Creation callbacks run before a newly created entity is registered in the scene.
        // Synchronize after all ECS mutations have finished, never recurse into a signal.
        if ( entity ) {
            if ( const auto found{ mEntityBodies.find( entity->Get() ) }; found != mEntityBodies.end() ) {
                found->second.mShapeValid = false;
                found->second.mCookingFailed = false;
            }
        }
    }

    auto PhysicsSceneBridge::ReadHeightField( const entt::entity entity, ColliderShapeDescription &desc ) -> void {
        auto &registry{ mScene.GetRegistry() };
        auto &state{ mEntityBodies.at( entity ) };
        const auto &collider{ registry.get<scene::HeightFieldColliderComponent>( entity ) };
        scene::LandscapeComponent *landscape{};

        if ( collider.GetLandscapeEntityID() ) {
            auto *source{ mScene.FindByID( collider.GetLandscapeEntityID() ) };

            if ( !source || !source->HasComponent<scene::LandscapeComponent>() ) {
                MKT_THROW_RUNTIME_ERROR( "Heightfield references a missing landscape." );
            }

            landscape = &source->GetComponent<scene::LandscapeComponent>();
        }

        const auto map{ landscape ? landscape->GetHeightmap() : nullptr };
        const auto holes{ landscape ? landscape->GetHoleMap() : nullptr };
        const auto revision{ landscape ? landscape->GetRevision() : 0 };
        const bool changed{ !state.mHeightSamples || state.mHeightRevision != collider.GetRevision() || state.mLandscapeRevision != revision ||
                            state.mHeightAssetID != collider.GetHeightmap().GetID() || ( landscape && ( state.mHeightmap != map || state.mHoleMap != holes ) ) };
        const bool sameGround{ landscape && state.mHeightmap == map && state.mHoleMap == holes };
        renderer::WorldDescription terrain{};
        core::u32 width{}, height{};

        if ( landscape ) {
            terrain = landscape->GetWorldDescription();
            width = terrain.GetResolutionX();
            height = terrain.GetResolutionY();
        }

        if ( changed ) {
            state.mHeightmap = map;
            state.mHoleMap = holes;

            if ( !landscape && !collider.GetHeightmap().GetPath().IsEmpty() ) {
                state.mHeightmap = eastl::make_shared<asset::Heightmap>( asset::ProcessImage2D( collider.GetHeightmap().GetPath(), true ) );
            }
        }

        if ( !landscape ) {
            if ( !state.mHeightmap ) {
                MKT_THROW_RUNTIME_ERROR( "Heightfield needs a landscape or heightmap." );
            }

            width = state.mHeightmap->GetWidth();
            height = state.mHeightmap->GetHeight();
        }

        const auto count{ eastl::max( kMinimumHeightFieldSamples, eastl::max( width, height ) ) };

        if ( count > kMaximumHeightFieldSamples || width < 2 || height < 2 ) {
            MKT_THROW_RUNTIME_ERROR( "Heightfield dimensions must be between 2 and 4096 samples." );
        }

        if ( changed ) {
            // A landscape also changes in ways the ground doesn't: its grass, its materials.
            const auto sampleCount{ static_cast<core::usize>( count ) * count };

            if ( !sameGround || !state.mHeightSamples || state.mHeightSamples->size() != sampleCount ) {
                auto samples{ ReadHeightSamples( state.mHeightmap.get(), holes.get(), { width, height }, count ) };
                state.mHeightEdit = FindHeightEdit( state.mHeightSamples, samples, count );
                state.mHeightSamples = eastl::make_shared<eastl::vector<core::f32>>( eastl::move( samples ) );
            }

            state.mHeightRevision = collider.GetRevision();
            state.mLandscapeRevision = revision;
            state.mHeightAssetID = collider.GetHeightmap().GetID();
        }

        desc.mHeights = state.mHeightSamples;
        desc.mSampleCount = count;
        desc.mDimensions = landscape ? core::float3{ terrain.mVertexSpacing, terrain.mHeightScale, terrain.mVertexSpacing }
                                     : core::float3{ collider.GetSampleSpacing().x, collider.GetHeightScale(), collider.GetSampleSpacing().y };
        desc.mOffset = collider.GetOffset() + ( landscape ? core::float3{ terrain.mOrigin.x, terrain.mBaseElevation, terrain.mOrigin.y } : core::float3{ 0, collider.GetBaseElevation(), 0 } );
    }

    auto PhysicsSceneBridge::ReadCompound( const entt::entity entity, ColliderShapeDescription &desc, eastl::vector<entt::entity> &ancestors ) -> void {
        if ( ancestors.size() >= kMaximumCompoundDepth || eastl::find( ancestors.begin(), ancestors.end(), entity ) != ancestors.end() ) {
            MKT_THROW_RUNTIME_ERROR( "Compound collider references form a cycle or exceed 32 levels." );
        }

        ancestors.push_back( entity );
        auto &registry{ mScene.GetRegistry() };
        const auto &compound{ registry.get<scene::CompoundColliderComponent>( entity ) };
        const auto inverse{ glm::inverse( registry.get<scene::TransformComponent>( entity ).GetWorldTransform() ) };

        for ( const auto guid: compound.GetColliderEntities() ) {
            auto *child{ mScene.FindByID( guid ) };

            if ( !child || !child->HasComponent<scene::TransformComponent>() || !scene::HasCollider( registry, child->Get() ) ) {
                MKT_THROW_RUNTIME_ERROR( "Compound references a missing collider." );
            }

            auto &state{ mEntityBodies[child->Get()] };
            bool trigger{};
            auto childDesc{ ReadColliderDescription( child->Get(), trigger, &ancestors ) };

            if ( trigger ) {
                MKT_THROW_RUNTIME_ERROR( "Compound children cannot be independent sensors." );
            }

            const auto local{ inverse * child->GetComponent<scene::TransformComponent>().GetWorldTransform() };
            core::float3 position{}, skew{};
            core::float4 perspective{};
            core::quat rotation{};

            if ( !glm::decompose( local, childDesc.mScale, rotation, position, skew, perspective ) || glm::length2( skew ) > kShearEpsilonSquared ) {
                MKT_THROW_RUNTIME_ERROR( "Compound child transform contains shear." );
            }

            if ( !state.mShape || !( state.mDescription == childDesc ) ) {
                eastl::string error{};
                state.mShape = mEngine.CookShape( childDesc, error );

                if ( !state.mShape ) {
                    MKT_THROW_RUNTIME_ERROR( error.c_str() );
                }

                if ( state.mShape->MustBeStatic() ) {
                    MKT_THROW_RUNTIME_ERROR( "Compound children must have volume; use a separate static heightfield, plane or triangle mesh." );
                }

                state.mDescription = childDesc;
            }

            desc.mParts.push_back( { state.mShape, position, glm::normalize( rotation ) } );
        }

        ancestors.pop_back();
    }

    auto PhysicsSceneBridge::ReadBodyPoses() -> void {
        MKT_BEGIN_PROFILER();
        auto &registry{ mScene.GetRegistry() };

        for ( auto [entity, rb]: registry.view<scene::RigidBodyComponent>().each() ) {
            if ( rb.IsBodyType( scene::RigidBodyComponent::BodyType::eStatic ) ) {
                continue;
            }

            const auto found{ mEntityBodies.find( entity ) };
            PhysicsActorState current{};

            if ( found == mEntityBodies.end() || !mWorld->ReadActor( found->second.mActor, current ) ) {
                continue;
            }

            auto &state{ found->second };

            // Kinematic bodies follow the scene, so only dynamic ones blend between steps.
            state.mPreviousPose = rb.IsDynamic() ? state.mSimulatedPose : current.mPose;
            state.mSimulatedPose = current.mPose;
            state.mLinearVelocity = current.mActive ? current.mLinearVelocity : core::float3{};
            state.mAngularVelocity = current.mActive ? current.mAngularVelocity : core::float3{};

            // The simulation's own velocities are no edit for the next synchronization.
            const bool isCurrent{ state.mInputs && state.mInputs->mRigidBody == rb.GetRevision() };
            rb.SetLinearVelocity( state.mLinearVelocity );
            rb.SetAngularVelocity( state.mAngularVelocity );

            if ( isCurrent ) {
                state.mInputs->mRigidBody = rb.GetRevision();
            }
        }
    }

    auto PhysicsSceneBridge::ApplyBuoyancy( const core::f32 dt ) -> void {
        auto &registry{ mScene.GetRegistry() };
        auto view{ registry.view<scene::BuoyancyComponent>() };

        if ( view.empty() || !CheckSupported<scene::BuoyancyComponent>( "BuoyancyComponent" ) || !mBuoyancy ) {
            return;
        }

        // Water is 1000 kg/m^3; buoyancy scales with the volume's density relative to it.
        constexpr core::f32 kWaterDensity{ 1000.0f };

        for ( auto [entity, buoyancy]: view.each() ) {
            if ( !buoyancy.IsEnabled() ) {
                continue;
            }

            const auto found{ mEntityBodies.find( entity ) };
            PhysicsActorState current{};

            if ( found == mEntityBodies.end() || !mWorld->ReadActor( found->second.mActor, current ) || current.mMotion != PhysicsMotionType::eDynamic ) {
                continue;
            }

            // The body's bounds are absolute; the water is relative to the world's origin.
            const auto bounds{ mWorld->GetActorBounds( found->second.mActor ) };
            const auto center{ ToRelative( bounds.mCenter ) };
            auto *water{ mScene.FindByID( buoyancy.GetWaterVolumeEntityID() ) };
            scene::WaterSurfaceSample surface{};
            core::f32 density{ kWaterDensity };

            if ( !water ) {
                // No volume: whatever water of the scene the body is in.
                const auto sample{ scene::SampleWater( mScene, center, entity ) };

                if ( !sample ) {
                    continue;
                }

                surface = *sample;
            }
            else {
                if ( !water->HasComponent<scene::WaterVolumeComponent>() || scene::IsInDryArea( mScene, center, entity ) ) {
                    continue;
                }

                const auto &volume{ water->GetComponent<scene::WaterVolumeComponent>() };

                if ( !volume.IsEnabled() || volume.GetDensity() <= 0 ) {
                    continue;
                }

                const auto &transform{ water->GetComponent<scene::TransformComponent>().GetWorldTransform() };
                const auto inverse{ glm::inverse( transform ) };
                const core::float3 local{ inverse * core::float4{ center, 1 } };
                const auto extent{ glm::abs( core::float3{ inverse[0] } ) * bounds.mExtent.x +
                                   glm::abs( core::float3{ inverse[1] } ) * bounds.mExtent.y +
                                   glm::abs( core::float3{ inverse[2] } ) * bounds.mExtent.z };

                if ( glm::any( glm::greaterThan( glm::abs( local ), volume.GetHalfExtents() + extent ) ) ) {
                    continue;
                }

                surface.mPoint = core::float3{ transform * core::float4{ 0, volume.GetSurfaceOffset(), 0, 1 } };
                surface.mNormal = glm::normalize( core::float3{ glm::transpose( inverse )[1] } );
                density = volume.GetDensity();

                // A referenced surface supplies its level and its waves or current at the body.
                if ( auto *referenced{ mScene.FindByID( volume.GetWaterSurfaceEntityID() ) } ) {
                    if ( const auto sample{ scene::SampleWater( mScene, referenced->Get(), center ) } ) {
                        surface = *sample;
                    }
                }

                surface.mFlow += core::float3{ transform * core::float4{ volume.GetFlowVelocity(), 0 } };
            }

            mBuoyancy->ApplyBuoyancy( found->second.mActor, PhysicsBuoyancyInput{
                .mSurfacePoint = ToAbsolute( surface.mPoint ),
                .mSurfaceNormal = surface.mNormal,
                .mBuoyancy = buoyancy.GetBuoyancyFactor() * density / kWaterDensity,
                .mLinearDrag = buoyancy.GetLinearDrag(),
                .mAngularDrag = buoyancy.GetAngularDrag(),
                .mFlowVelocity = surface.mFlow,
                .mStep = dt,
            } );
        }
    }
}// namespace mikoto::physics
