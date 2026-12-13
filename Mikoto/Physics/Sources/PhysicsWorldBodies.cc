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

#include <Scene/WaterSurface.hh>

#include <Physics/PhysicsWorldInternal.hh>

namespace mikoto::physics {

    // A scene pose closer than 0.1 mm to the body's is not an edit ( squared metres ).
    static constexpr core::f64 kPoseEpsilonSquared{ 1e-8 };

    using namespace mikoto::core;
    using namespace mikoto::scene;

    auto PhysicsWorld::ReadColliderDescription( entt::entity entity, bool &trigger, eastl::vector<entt::entity> *ancestry ) -> ColliderShapeDescription {
        auto &registry{ mScene->GetRegistry() };
        auto &state{ mEntityBodies.at( entity ) };
        ColliderShapeDescription desc{};

        if ( const auto *vehicle{ registry.try_get<scene::VehicleComponent>( entity ) } ) {
            desc.mCenterOfMassOffset.y = vehicle->mCenterOfMassOffsetY;
        }

        if ( auto *collider{ registry.try_get<scene::CompoundColliderComponent>( entity ) } ) {
            desc.mKind = ColliderShapeKind::eCompound;
            desc.mOffset = collider->GetOffset();
            desc.mMutable = collider->GetMode() == scene::CompoundColliderMode::eMutable;
            trigger = collider->IsTrigger();
            eastl::vector<entt::entity> ancestors{};
            ReadCompound( entity, desc, ancestry ? *ancestry : ancestors );
        }
        else if ( auto *collider{ registry.try_get<scene::HeightFieldColliderComponent>( entity ) } ) {
            desc.mKind = ColliderShapeKind::eHeightField;
            trigger = collider->IsTrigger();
            ReadHeightField( entity, desc );
        }
        else if ( auto *collider{ registry.try_get<scene::PlaneColliderComponent>( entity ) } ) {
            desc.mKind = ColliderShapeKind::ePlane;
            desc.mDimensions = collider->GetNormal();
            desc.mPlaneDistance = collider->GetDistance();
            desc.mOffset = collider->GetOffset();
            trigger = collider->IsTrigger();
        }
        else if ( auto *collider{ registry.try_get<scene::CylinderColliderComponent>( entity ) } ) {
            desc.mKind = ColliderShapeKind::eCylinder;
            desc.mDimensions = { collider->GetRadius(), collider->GetHalfHeight(), 0 };
            desc.mOffset = collider->GetOffset();
            trigger = collider->IsTrigger();
        }
        else if ( auto *collider{ registry.try_get<scene::TaperedCapsuleColliderComponent>( entity ) } ) {
            desc.mKind = ColliderShapeKind::eTaperedCapsule;
            desc.mDimensions = { collider->GetTopRadius(), collider->GetHalfHeight(), collider->GetBottomRadius() };
            desc.mOffset = collider->GetOffset();
            trigger = collider->IsTrigger();
        }
        else if ( auto *collider{ registry.try_get<scene::TaperedCylinderColliderComponent>( entity ) } ) {
            desc.mKind = ColliderShapeKind::eTaperedCylinder;
            desc.mDimensions = { collider->GetTopRadius(), collider->GetHalfHeight(), collider->GetBottomRadius() };
            desc.mOffset = collider->GetOffset();
            trigger = collider->IsTrigger();
        }
        else if ( auto *collider = registry.try_get<scene::MeshColliderComponent>( entity ) ) {
            desc.mKind = ColliderShapeKind::eMesh;
            desc.mOffset = collider->GetOffset();
            desc.mIsConvex = collider->IsConvex();

            trigger = collider->IsTrigger();

            if ( auto *mesh = registry.try_get<scene::MeshComponent>( entity ); mesh && mesh->GetMesh() ) {
                state.mModel = mesh->GetModel();
                desc.mVertices = mesh->GetMesh()->GetCollisionVertices();
                desc.mIndices = mesh->GetMesh()->GetCollisionIndices();
            }
        }
        else if ( auto *collider{ registry.try_get<scene::CapsuleColliderComponent>( entity ) } ) {
            desc.mKind = ColliderShapeKind::eCapsule;
            desc.mDimensions = { collider->GetRadius(), collider->GetHalfHeight(), 0 };
            desc.mOffset = collider->GetOffset();
            trigger = collider->IsTrigger();
        }
        else if ( auto *collider{ registry.try_get<scene::SphereColliderComponent>( entity ) } ) {
            desc.mKind = ColliderShapeKind::eSphere;
            desc.mDimensions.x = collider->GetRadius();
            desc.mOffset = collider->GetOffset();
            trigger = collider->IsTrigger();
        }
        else if ( auto *collider{ registry.try_get<scene::BoxColliderComponent>( entity ) } ) {
            desc.mDimensions = collider->GetHalfExtents();
            desc.mOffset = collider->GetOffset();
            trigger = collider->IsTrigger();
        }

        return desc;
    }

    // Jolt's batch insert ( AddBodiesPrepare builds the broadphase nodes, AddBodiesFinalize
    // attaches them under the tree roots ): one insert for every body this synchronization
    // created, instead of one each. Scene loads, spawns and streamed cells all come through
    // here. Rouwe, "Architecting Jolt Physics for Horizon Forbidden West", GDC 2022.
    auto PhysicsWorld::AddPendingBodies() -> void {
        MKT_BEGIN_PROFILER();
        auto *bodyInterface{ mSimulationInfo->mBodyInterface };

        const auto add = [&]( eastl::vector<JPH::BodyID> &bodies, const JPH::EActivation activation ) {
            if ( bodies.empty() ) {
                return;
            }

            const auto count{ static_cast<int>( bodies.size() ) };
            const auto state{ bodyInterface->AddBodiesPrepare( bodies.data(), count ) };
            bodyInterface->AddBodiesFinalize( bodies.data(), count, state, activation );
            bodies.clear();
        };

        add( mPendingStaticBodies, JPH::EActivation::DontActivate );
        add( mPendingMovingBodies, JPH::EActivation::Activate );
    }

    auto PhysicsWorld::ReleaseBody( const JPH::BodyID id ) -> void {
        auto *bodyInterface{ mSimulationInfo->mBodyInterface };

        // A body still waiting for its batch was never added.
        const auto pending = [id]( eastl::vector<JPH::BodyID> &bodies ) {
            const auto found{ eastl::find( bodies.begin(), bodies.end(), id ) };

            if ( found == bodies.end() ) {
                return false;
            }

            bodies.erase( found );
            return true;
        };

        if ( !pending( mPendingMovingBodies ) && !pending( mPendingStaticBodies ) ) {
            bodyInterface->RemoveBody( id );
        }

        bodyInterface->DestroyBody( id );
    }

    auto PhysicsWorld::DisableBody( entt::entity entity, const char *message ) -> void {
        auto &state{ mEntityBodies.at( entity ) };
        auto *body{ GetJoltBody( state.mBodyID ) };
        auto *rb{ mScene->GetRegistry().try_get<scene::RigidBodyComponent>( entity ) };
        const bool changed = state.mError != message;

        if ( body ) {
            RemoveJoints( entity );
            RemoveBridges( entity );
            RemoveVehicle( entity );
            ReleaseBody( body->GetID() );
            body = nullptr;
        }

        state.mBodyID = {};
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

    auto PhysicsWorld::SynchronizeEntity( entt::entity entity ) -> void {
        MKT_BEGIN_PROFILER();
        auto &registry{ mScene->GetRegistry() };
        mEntityBodies.reserve( mEntityBodies.size() + registry.view<scene::TransformComponent>().size() );
        auto &tr{ registry.get<scene::TransformComponent>( entity ) };
        auto *rb{ registry.try_get<scene::RigidBodyComponent>( entity ) };
        auto &state{ mEntityBodies[entity] };
        auto *body{ GetJoltBody( state.mBodyID ) };
        auto *bodyInterface{ mSimulationInfo->mBodyInterface };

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

        const auto motion{ rb ? GetJoltMotionType( rb->GetBodyType() ) : JPH::EMotionType::Static };
        const bool triangleMesh{ ( desc.mKind == ColliderShapeKind::eMesh && !desc.mIsConvex ) || desc.mKind == ColliderShapeKind::eHeightField || desc.mKind == ColliderShapeKind::ePlane };

        if ( !validTransform || glm::length2( skew ) > 0.000001f ) {
            DisableBody( entity, "Physics requires a transform without shear. Use uniform scale on rotated parents." );
            return;
        }

        if ( triangleMesh && motion != JPH::EMotionType::Static ) {
            DisableBody( entity, "Triangle mesh, plane and heightfield colliders require a static body." );
            return;
        }

        rotation = glm::normalize( rotation );

        // While the world partition streams, height fields load per tile ( 30d ).
        if ( desc.mKind == ColliderShapeKind::eHeightField && IsTerrainStreaming() ) {
            SynchronizeTerrainTiles( entity, desc, position, rotation, trigger );
            return;
        }

        // Back to one body: the tile compound must not pass for the cooked shape.
        if ( mTerrainTiles.erase( entity ) != 0 ) {
            if ( body ) {
                ReleaseBody( body->GetID() );
                body = nullptr;
            }

            state.mBodyID = {};
            state.mShapeValid = false;
        }

        const auto activation = motion == JPH::EMotionType::Static ? JPH::EActivation::DontActivate : JPH::EActivation::Activate;

        // Sensors must be in the moving broadphase layer to overlap kinematic bodies, even when static.
        const auto layer{ motion == JPH::EMotionType::Static && !trigger ? kStaticLayer : kMovingLayer };
        const bool shapeChanged{ !state.mShapeValid || !( state.mDescription == desc ) };

        if ( shapeChanged ) {
            RemoveJoints( entity );
            RemoveBridges( entity );
            RemoveVehicle( entity );

            if ( state.mCookingFailed && state.mDescription == desc ) {
                return;
            }

            eastl::string cookingError{};
            auto cooked{ Shape::Create( desc, cookingError ) };

            if ( !cooked ) {
                state.mDescription = desc;
                DisableBody( entity, cookingError.c_str() );
                state.mCookingFailed = true;
                return;
            }

            state.mCookingFailed = false;

            if ( body ) {
                // Static triangle meshes have no motion properties. Recreate only when crossing that boundary.
                const bool wasTriangle{ body->GetShape()->MustBeStatic() };

                if ( triangleMesh != wasTriangle ) {
                    RemoveBridges( entity );
                    RemoveVehicle( entity );
                    ReleaseBody( body->GetID() );

                    body = nullptr;
                }
                else {
                    bodyInterface->SetShape( body->GetID(), cooked->GetNativeShape(), !triangleMesh, activation );
                }
            }

            if ( !body ) {
                JPH::BodyCreationSettings settings{ cooked->GetNativeShape(), ToJolt( position ), GetQuatF( rotation ), motion, layer };
                settings.mIsSensor = trigger;
                settings.mCollideKinematicVsNonDynamic = true;
                settings.mAllowDynamicOrKinematic = !triangleMesh;
                settings.mMotionQuality = JPH::EMotionQuality::LinearCast;

                if ( rb ) {
                    settings.mFriction = rb->GetFriction();
                    settings.mRestitution = rb->GetRestitution();
                    settings.mGravityFactor = rb->UseGravity() ? 1.0f : 0.0f;
                    settings.mLinearVelocity = GetFloat3F( rb->GetLinearVelocity() );
                    settings.mAngularVelocity = GetFloat3F( rb->GetAngularVelocity() );

                    if ( !triangleMesh ) {
                        settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
                        settings.mMassPropertiesOverride.mMass = rb->GetMass();
                    }
                }

                if ( auto *tag{ registry.try_get<scene::TagComponent>( entity ) } ) {
                    settings.mUserData = tag->GetGuid();
                }

                body = bodyInterface->CreateBody( settings );

                if ( !body ) {
                    DisableBody( entity, "Physics body capacity exceeded." );
                    return;
                }

                state.mBodyID = body->GetID();

                // Into the broadphase with this synchronization's other new bodies.
                ( activation == JPH::EActivation::Activate ? mPendingMovingBodies : mPendingStaticBodies ).push_back( body->GetID() );
                state.mPosition = position;
                state.mRotation = rotation;
                state.mPreviousPose = state.mSimulatedPose = BodyPose{ position, rotation };
                state.mLinearVelocity = rb ? rb->GetLinearVelocity() : core::float3{};
                state.mAngularVelocity = rb ? rb->GetAngularVelocity() : core::float3{};
            }

            state.mDescription = desc;
            state.mShape = eastl::move( cooked );
            state.mShapeValid = true;
        }

        SynchronizeBodyProperties( entity, position, rotation, trigger, shapeChanged );
    }

    auto PhysicsWorld::SynchronizeBodyProperties( entt::entity entity, const core::double3 &position,
        const core::quat &rotation, bool trigger, bool shapeChanged ) -> void {
        auto &state{ mEntityBodies.at( entity ) };
        auto *body{ GetJoltBody( state.mBodyID ) };
        auto *rb{ mScene->GetRegistry().try_get<scene::RigidBodyComponent>( entity ) };
        auto *bodyInterface{ mSimulationInfo->mBodyInterface };
        const auto motion{ rb ? GetJoltMotionType( rb->GetBodyType() ) : JPH::EMotionType::Static };
        const auto activation{ motion == JPH::EMotionType::Static ? JPH::EActivation::DontActivate : JPH::EActivation::Activate };
        const auto layer{ motion == JPH::EMotionType::Static && !trigger ? kStaticLayer : kMovingLayer };
        state.mError.clear();
        const bool motionChanged{ body->GetMotionType() != motion };
        bool propertiesEdited{};

        if ( motionChanged ) {
            RemoveBridges( entity );
            RemoveVehicle( entity );
            bodyInterface->SetMotionType( body->GetID(), motion, activation );
        }

        if ( body->GetObjectLayer() != layer ) {
            bodyInterface->SetObjectLayer( body->GetID(), layer );
        }

        if ( body->IsSensor() != trigger ) {
            RemoveBridges( entity );
            RemoveVehicle( entity );
            body->SetIsSensor( trigger );// Main thread only; no simulation jobs are running here.
            bodyInterface->InvalidateContactCache( body->GetID() );
            propertiesEdited = true;
        }

        const bool poseEdited = glm::length2( position - state.mPosition ) > kPoseEpsilonSquared ||
                                glm::abs( glm::dot( rotation, state.mRotation ) ) < 0.999999f;

        if ( motion == JPH::EMotionType::Static || poseEdited || motionChanged ) {
            bodyInterface->SetPositionAndRotationWhenChanged( body->GetID(), ToJolt( position ), GetQuatF( rotation ), activation );

            // A moved body restarts from its new pose instead of blending from the old one.
            state.mPreviousPose = state.mSimulatedPose = BodyPose{ position, rotation };
        }

        if ( rb ) {
            rb->SetBodyID( ToBodyHandle( state.mBodyID ) );

            if ( motion != JPH::EMotionType::Static ) {
                if ( rb->GetLinearVelocity() != state.mLinearVelocity || motionChanged ) {
                    bodyInterface->SetLinearVelocity( body->GetID(), GetFloat3F( rb->GetLinearVelocity() ) );
                }

                if ( rb->GetAngularVelocity() != state.mAngularVelocity || motionChanged ) {
                    bodyInterface->SetAngularVelocity( body->GetID(), GetFloat3F( rb->GetAngularVelocity() ) );
                }

                const core::f32 gravityFactor{ rb->UseGravity() ? 1.0f : 0.0f };

                if ( body->GetMotionProperties()->GetGravityFactor() != gravityFactor ) {
                    bodyInterface->SetGravityFactor( body->GetID(), gravityFactor );
                    propertiesEdited = true;
                }
            }

            if ( motion == JPH::EMotionType::Dynamic && ( shapeChanged || motionChanged ||
                                                            glm::abs( body->GetMotionProperties()->GetInverseMass() - 1.0f / rb->GetMass() ) > 0.0000001f ) ) {
                auto massProperties = body->GetShape()->GetMassProperties();
                massProperties.ScaleToMass( rb->GetMass() );
                body->GetMotionProperties()->SetMassProperties( body->GetMotionProperties()->GetAllowedDOFs(), massProperties );
                propertiesEdited = true;
            }

            propertiesEdited |= body->GetFriction() != rb->GetFriction() || body->GetRestitution() != rb->GetRestitution();
            bodyInterface->SetFriction( body->GetID(), rb->GetFriction() );
            bodyInterface->SetRestitution( body->GetID(), rb->GetRestitution() );
            state.mLinearVelocity = rb->GetLinearVelocity();
            state.mAngularVelocity = rb->GetAngularVelocity();
        }

        // Let settled bodies sleep; edits that change their response must wake them.
        if ( propertiesEdited && motion != JPH::EMotionType::Static ) {
            bodyInterface->ActivateBody( body->GetID() );
        }

        state.mPosition = position;
        state.mRotation = rotation;
        state.mTrigger = trigger;
    }

    auto PhysicsWorld::GetJoltBody( const JPH::BodyID id ) const -> JPH::Body * {
        if ( id.IsInvalid() ) {
            return nullptr;
        }

        return mSimulationInfo->mPhysicsSystem.GetBodyLockInterfaceNoLock().TryGetBody( id );
    }

    auto PhysicsWorld::GetJoltBody( const core::u64 handle ) const -> JPH::Body * {
        return GetJoltBody( JPH::BodyID{ static_cast<JPH::uint32>( handle ) } );
    }

    auto PhysicsWorld::ToBodyHandle( const JPH::BodyID id ) -> core::u64 {
        return id.GetIndexAndSequenceNumber();
    }

    auto PhysicsWorld::RemoveEntityBody( entt::entity entity ) -> void {
        RemoveJoints( entity );
        RemoveBridges( entity );
        RemoveVehicle( entity );
        MKT_BEGIN_PROFILER();
        const auto it = mEntityBodies.find( entity );

        if ( it != mEntityBodies.end() ) {
            if ( auto *body = GetJoltBody( it->second.mBodyID ) ) {
                ReleaseBody( body->GetID() );
            }

            mEntityBodies.erase( it );
        }

        mTerrainTiles.erase( entity );

        auto &registry = mScene->GetRegistry();

        if ( registry.valid( entity ) ) {
            if ( auto *rb = registry.try_get<scene::RigidBodyComponent>( entity ) ) {
                rb->RemoveBodyID();
            }
        }
    }

    auto PhysicsWorld::GetColliderError( entt::entity entity ) const -> const char * {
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

        const auto it = mEntityBodies.find( entity );

        return it == mEntityBodies.end() ? "" : it->second.mError.c_str();
    }

    auto PhysicsWorld::RemoveRigidBody( scene::Actor *entity ) -> void {
        MKT_BEGIN_PROFILER();

        if ( entity ) {
            RemoveEntityBody( entity->Get() );
        }
    }

    auto PhysicsWorld::RemoveColliderBody( scene::Actor *entity ) -> void {
        MKT_BEGIN_PROFILER();
        RemoveRigidBody( entity );
    }

    auto PhysicsWorld::AddRigidBody( scene::Actor *entity ) -> void {
        MKT_BEGIN_PROFILER();
        AddCollider( entity );
    }

    auto PhysicsWorld::AddCollider( scene::Actor *entity ) -> void {
        MKT_BEGIN_PROFILER();

        // Creation callbacks run before a newly created entity is registered in the scene.
        // Synchronize after all ECS mutations have finished, never recurse into a signal.
        if ( entity ) {
            if ( auto it = mEntityBodies.find( entity->Get() ); it != mEntityBodies.end() ) {
                it->second.mShapeValid = false;
                it->second.mCookingFailed = false;
            }
        }
    }

    auto PhysicsWorld::GetBodyCount() const -> core::usize {
        MKT_BEGIN_PROFILER();

        return mSimulationInfo->mPhysicsSystem.GetNumBodies();
    }

    auto PhysicsWorld::ReadHeightField( entt::entity entity, ColliderShapeDescription &desc ) -> void {
        auto &registry{ mScene->GetRegistry() };
        auto &state{ mEntityBodies.at( entity ) };
        const auto &collider{ registry.get<scene::HeightFieldColliderComponent>( entity ) };
        scene::LandscapeComponent *landscape{};

        if ( collider.GetLandscapeEntityID() ) {
            auto *source{ mScene->FindByID( collider.GetLandscapeEntityID() ) };

            if ( !source || !source->HasComponent<scene::LandscapeComponent>() ) {
                MKT_THROW_RUNTIME_ERROR( "Heightfield references a missing landscape." );
            }

            landscape = &source->GetComponent<scene::LandscapeComponent>();
        }

        const auto map{ landscape ? landscape->GetHeightmap() : nullptr };
        const auto revision{ landscape ? landscape->GetRevision() : 0 };
        const bool changed{ !state.mHeightSamples || state.mHeightRevision != collider.GetRevision() || state.mLandscapeRevision != revision ||
                            state.mHeightAssetID != collider.GetHeightmap().GetID() || ( landscape && state.mHeightmap != map ) };
        renderer::WorldDescription terrain{};
        core::u32 width{}, height{};

        if ( landscape ) {
            terrain = landscape->GetWorldDescription();
            width = terrain.GetResolutionX();
            height = terrain.GetResolutionY();
        }

        if ( changed ) {
            state.mHeightmap = map;

            if ( !landscape && !collider.GetHeightmap().GetPath().IsEmpty() ) {
                state.mHeightmap = eastl::make_shared<asset::Heightmap>( asset::ProcessImage2D( collider.GetHeightmap().GetPath(), true ) );
            }
        }

        if ( !landscape ) {
            if ( !state.mHeightmap ) {
                MKT_THROW_RUNTIME_ERROR( "Heightfield needs a landscape or heightmap." );
            }

            width = state.mHeightmap->mWidth;
            height = state.mHeightmap->mHeight;
        }

        const auto count{ eastl::max( 4u, eastl::max( width, height ) ) };

        if ( count > 4096 || width < 2 || height < 2 ) {
            MKT_THROW_RUNTIME_ERROR( "Heightfield dimensions must be between 2 and 4096 samples." );
        }

        if ( changed ) {
            // HeightFieldShapeTest: square numerical grid, with no-collision samples padding a rectangle.
            auto samples{ eastl::make_shared<eastl::vector<core::f32>>( core::usize{ count } * count, JPH::HeightFieldShapeConstants::cNoCollisionValue ) };

            for ( core::u32 z{}; z < height; ++z ) {
                for ( core::u32 x{}; x < width; ++x ) {
                    const auto uv{ core::float2{ static_cast<float>( x ) / ( width - 1 ), static_cast<float>( z ) / ( height - 1 ) } };
                    ( *samples )[core::usize{ z } * count + x] = state.mHeightmap ? state.mHeightmap->Sample( uv ) : 0.0f;
                }
            }

            state.mHeightSamples = eastl::move( samples );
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

    auto PhysicsWorld::ReadCompound( entt::entity entity, ColliderShapeDescription &desc, eastl::vector<entt::entity> &ancestors ) -> void {
        if ( ancestors.size() >= 32 || eastl::find( ancestors.begin(), ancestors.end(), entity ) != ancestors.end() ) {
            MKT_THROW_RUNTIME_ERROR( "Compound collider references form a cycle or exceed 32 levels." );
        }

        ancestors.push_back( entity );
        auto &registry{ mScene->GetRegistry() };
        const auto &compound{ registry.get<scene::CompoundColliderComponent>( entity ) };
        const auto inverse{ glm::inverse( registry.get<scene::TransformComponent>( entity ).GetWorldTransform() ) };

        for ( auto guid: compound.GetColliderEntities() ) {
            auto *child{ mScene->FindByID( guid ) };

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

            if ( !glm::decompose( local, childDesc.mScale, rotation, position, skew, perspective ) || glm::length2( skew ) > .000001f ) {
                MKT_THROW_RUNTIME_ERROR( "Compound child transform contains shear." );
            }

            if ( !state.mShape || !( state.mDescription == childDesc ) ) {
                eastl::string error{};
                state.mShape = Shape::Create( childDesc, error );

                if ( !state.mShape ) {
                    MKT_THROW_RUNTIME_ERROR( error.c_str() );
                }

                if ( state.mShape->GetNativeShape()->MustBeStatic() ) {
                    MKT_THROW_RUNTIME_ERROR( "Compound children must have volume; use a separate static heightfield, plane or triangle mesh." );
                }

                state.mDescription = childDesc;
            }

            desc.mParts.push_back( { state.mShape, position, glm::normalize( rotation ) } );
        }

        ancestors.pop_back();
    }

    auto PhysicsWorld::FindEntityBody( core::u64 guid ) -> JPH::Body * {
        if ( guid == 0 ) {
            return &JPH::Body::sFixedToWorld;
        }

        auto *entity{ mScene->FindByID( guid ) };

        if ( !entity ) {
            return nullptr;
        }

        const auto found{ mEntityBodies.find( entity->Get() ) };

        return found == mEntityBodies.end() ? nullptr : GetJoltBody( found->second.mBodyID );
    }

    auto PhysicsWorld::SetEntityWorldPose( entt::entity entity, const core::double3 &position, const core::quat &rotation, const core::float3 &scale ) -> void {
        mScene->SetActorWorldPose( entity, position, rotation, scale );
    }

    auto PhysicsWorld::ApplyBuoyancy( core::f32 dt ) -> void {
        auto &registry{ mScene->GetRegistry() };

        for ( auto [entity, buoyancy]: registry.view<scene::BuoyancyComponent>().each() ) {
            if ( !buoyancy.IsEnabled() ) {
                continue;
            }

            const auto found{ mEntityBodies.find( entity ) };
            auto *body{ found == mEntityBodies.end() ? nullptr : GetJoltBody( found->second.mBodyID ) };
            auto *water{ mScene->FindByID( buoyancy.GetWaterVolumeEntityID() ) };

            if ( !body || !body->IsDynamic() || !water || !water->HasComponent<scene::WaterVolumeComponent>() ) {
                continue;
            }

            const auto &volume{ water->GetComponent<scene::WaterVolumeComponent>() };

            if ( !volume.IsEnabled() || volume.GetDensity() <= 0 ) {
                continue;
            }

            const auto &transform{ water->GetComponent<scene::TransformComponent>().GetWorldTransform() };
            const auto inverse{ glm::inverse( transform ) };
            // Jolt's bounds are absolute; the water's matrix is relative to the world's origin.
            const auto bounds{ body->GetWorldSpaceBounds() };
            const auto boundsCenter{ ToRelative( JPH::RVec3{ bounds.GetCenter() } ) };
            const auto center{ core::float3{ inverse * core::float4{ boundsCenter, 1 } } };
            const auto extent{ glm::abs( core::float3{ inverse[0] } ) * bounds.GetExtent().GetX() +
                               glm::abs( core::float3{ inverse[1] } ) * bounds.GetExtent().GetY() +
                               glm::abs( core::float3{ inverse[2] } ) * bounds.GetExtent().GetZ() };

            if ( glm::any( glm::greaterThan( glm::abs( center ), volume.GetHalfExtents() + extent ) ) ) {
                continue;
            }

            core::float3 normal{ glm::normalize( core::float3{ glm::transpose( glm::inverse( transform ) )[1] } ) };
            auto point{ core::float3{ transform * core::float4{ 0, volume.GetSurfaceOffset(), 0, 1 } } };

            if ( auto *surface{ mScene->FindByID( volume.GetWaterSurfaceEntityID() ) } ) {
                // A referenced surface supplies its plane, or the simulated waves at the body.
                const auto &world{ surface->GetComponent<scene::TransformComponent>().GetWorldTransform() };
                point = core::float3{ world[3] };
                normal = glm::normalize( core::float3{ world[1] } );

                if ( surface->HasComponent<scene::WaterSimulationComponent>() ) {
                    // FFT water uses the renderer's latest read-back displacement, when there is one.
                    const auto fft{ mScene->GetWaterSurfaces().Find( surface->Get() ) };
                    const auto sample{ scene::SampleWaterSurface( surface->GetComponent<scene::WaterSimulationComponent>(), world,
                        boundsCenter, fft.get() ) };

                    if ( sample ) {
                        point = sample->mPoint;
                        normal = sample->mNormal;
                    }
                }
            }

            const auto flow{ core::float3{ transform * core::float4{ volume.GetFlowVelocity(), 0 } } };

            // WaterShapeTest: Jolt computes submerged volume, drag and the resulting impulse.
            body->ApplyBuoyancyImpulse( FromRelative( point ), GetFloat3F( normal ), buoyancy.GetBuoyancyFactor() * volume.GetDensity() / 1000.0f,
                buoyancy.GetLinearDrag(), buoyancy.GetAngularDrag(), GetFloat3F( flow ), mSimulationInfo->mPhysicsSystem.GetGravity(), dt );
        }
    }
}// namespace mikoto::physics
