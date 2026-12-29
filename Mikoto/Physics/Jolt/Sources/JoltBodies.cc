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

#include <EASTL/algorithm.h>

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/Shape/DecoratedShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Physics/Jolt/JoltPhysicsWorldInternal.hh>
#include <Physics/Jolt/JoltUtility.hh>

namespace mikoto::physics::jolt {

    using namespace mikoto::core;

    static constexpr auto kTranslationDofs{ JPH::EAllowedDOFs::TranslationX | JPH::EAllowedDOFs::TranslationY | JPH::EAllowedDOFs::TranslationZ };

    static auto GetAllowedDofs( const bool frozenRotation ) -> JPH::EAllowedDOFs {
        return frozenRotation ? kTranslationDofs : JPH::EAllowedDOFs::All;
    }

    static auto ToBodyIDs( eastl::span<const PhysicsActorID> actors ) -> eastl::vector<JPH::BodyID> {
        eastl::vector<JPH::BodyID> bodies{};
        bodies.reserve( actors.size() );

        for ( const auto actor: actors ) {
            if ( actor.IsValid() ) {
                bodies.push_back( JoltPhysicsWorld::ToBodyID( actor ) );
            }
        }

        return bodies;
    }

    auto JoltPhysicsWorld::CreateActors( eastl::span<const PhysicsActorDescription> descriptions, eastl::span<PhysicsActorID> actors ) -> void {
        MKT_BEGIN_PROFILER();
        auto &bodyInterface{ GetBodyInterface() };

        for ( core::usize index{}; index < descriptions.size() && index < actors.size(); ++index ) {
            const auto &description{ descriptions[index] };
            const auto *shape{ GetNativeShape( description.mShape ) };
            actors[index] = {};

            if ( !shape ) {
                continue;
            }

            const auto motion{ GetJoltMotionType( description.mMotion ) };
            const bool mustBeStatic{ shape->MustBeStatic() };

            JPH::BodyCreationSettings settings{ shape, ToJolt( description.mPose.mPosition ), ToJolt( description.mPose.mRotation ), motion,
                GetObjectLayer( motion, description.mTrigger, description.mLayer ) };

            settings.mIsSensor = description.mTrigger;
            settings.mCollideKinematicVsNonDynamic = true;
            settings.mAllowDynamicOrKinematic = !mustBeStatic;
            settings.mMotionQuality = description.mIsSwept ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete;
            settings.mFriction = description.mFriction;
            settings.mRestitution = description.mRestitution;
            settings.mGravityFactor = description.mGravityFactor;
            settings.mLinearVelocity = ToJolt( description.mLinearVelocity );
            settings.mAngularVelocity = ToJolt( description.mAngularVelocity );
            settings.mAllowedDOFs = GetAllowedDofs( description.mFreezeRotation );
            settings.mUserData = description.mUserData;

            if ( !mustBeStatic ) {
                settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
                settings.mMassPropertiesOverride.mMass = description.mMass;
            }

            // Thread-safe: the body manager locks its own list. Null when out of bodies.
            if ( const auto *body{ bodyInterface.CreateBody( settings ) } ) {
                actors[index] = ToActorID( body->GetID() );
            }
            else if ( !mReportedFull.exchange( true ) ) {
                MKT_CORE_LOGGER_ERROR( "Physics: the scene has more than {} bodies, and the rest stay without one. Raise 'Bodies at most' in Simulation Settings.",
                    mSimulation->mPhysicsSystem.GetMaxBodies() );
            }
        }
    }

    // Jolt's batch insert ( AddBodiesPrepare builds the broadphase nodes on any thread,
    // AddBodiesFinalize attaches them under the tree roots ). Rouwe, "Architecting Jolt Physics
    // for Horizon Forbidden West", GDC 2022.
    auto JoltPhysicsWorld::PrepareActors( eastl::span<const PhysicsActorID> actors ) -> PhysicsActorBatch {
        MKT_BEGIN_PROFILER();
        auto state{ eastl::make_shared<JoltActorBatchState>() };
        state->mBodies = ToBodyIDs( actors );

        if ( state->mBodies.empty() ) {
            return {};
        }

        state->mState = GetBodyInterface().AddBodiesPrepare( state->mBodies.data(), static_cast<int>( state->mBodies.size() ) );

        return PhysicsActorBatch{ .mState = state, .mCount = state->mBodies.size() };
    }

    auto JoltPhysicsWorld::CommitActors( PhysicsActorBatch &batch, const PhysicsActivation activation ) -> void {
        MKT_BEGIN_PROFILER();
        auto *state{ static_cast<JoltActorBatchState *>( batch.mState.get() ) };

        if ( state && !state->mBodies.empty() ) {
            GetBodyInterface().AddBodiesFinalize( state->mBodies.data(), static_cast<int>( state->mBodies.size() ), state->mState, ToJolt( activation ) );
        }

        batch = {};
    }

    auto JoltPhysicsWorld::AbortActors( PhysicsActorBatch &batch ) -> void {
        auto *state{ static_cast<JoltActorBatchState *>( batch.mState.get() ) };

        if ( state && !state->mBodies.empty() ) {
            GetBodyInterface().AddBodiesAbort( state->mBodies.data(), static_cast<int>( state->mBodies.size() ), state->mState );
        }

        batch = {};
    }

    auto JoltPhysicsWorld::RemoveActors( eastl::span<const PhysicsActorID> actors ) -> void {
        auto bodies{ ToBodyIDs( actors ) };
        auto &bodyInterface{ GetBodyInterface() };

        // Only what is in the simulation; RemoveBodies reorders its input.
        bodies.erase( eastl::remove_if( bodies.begin(), bodies.end(), [&]( const JPH::BodyID &id ) {
            return !bodyInterface.IsAdded( id );
        } ), bodies.end() );

        if ( !bodies.empty() ) {
            bodyInterface.RemoveBodies( bodies.data(), static_cast<int>( bodies.size() ) );
        }
    }

    auto JoltPhysicsWorld::DestroyActors( eastl::span<const PhysicsActorID> actors ) -> void {
        const auto bodies{ ToBodyIDs( actors ) };

        if ( !bodies.empty() ) {
            GetBodyInterface().DestroyBodies( bodies.data(), static_cast<int>( bodies.size() ) );
        }
    }

    auto JoltPhysicsWorld::ReadActor( const PhysicsActorID actor, PhysicsActorState &state ) const -> bool {
        const auto *body{ GetBody( actor ) };

        if ( !body ) {
            return false;
        }

        // The entity origin, never the centre of mass.
        state.mPose = ToPose( body->GetPosition(), body->GetRotation() );
        state.mActive = body->IsActive();
        state.mTrigger = body->IsSensor();
        state.mInSimulation = body->IsInBroadPhase();
        state.mMustBeStatic = body->GetShape()->MustBeStatic();
        state.mFriction = body->GetFriction();
        state.mRestitution = body->GetRestitution();
        state.mLayer = GetActorLayer( body->GetObjectLayer() );

        switch ( body->GetMotionType() ) {
            case JPH::EMotionType::Static:
                state.mMotion = PhysicsMotionType::eStatic;
                break;
            case JPH::EMotionType::Kinematic:
                state.mMotion = PhysicsMotionType::eKinematic;
                break;
            case JPH::EMotionType::Dynamic:
                state.mMotion = PhysicsMotionType::eDynamic;
                break;
        }

        if ( const auto *motion{ body->GetMotionProperties() } ) {
            state.mLinearVelocity = ToFloat3( motion->GetLinearVelocity() );
            state.mAngularVelocity = ToFloat3( motion->GetAngularVelocity() );
            state.mGravityFactor = motion->GetGravityFactor();
            state.mInverseMass = motion->GetInverseMassUnchecked();
            state.mFreezeRotation = motion->GetAllowedDOFs() == kTranslationDofs;
        }
        else {
            state.mLinearVelocity = {};
            state.mAngularVelocity = {};
            state.mGravityFactor = 1.0f;
            state.mInverseMass = 0.0f;
            state.mFreezeRotation = false;
        }

        return true;
    }

    auto JoltPhysicsWorld::GetActorBounds( const PhysicsActorID actor ) const -> PhysicsBounds {
        const auto *body{ GetBody( actor ) };

        if ( !body ) {
            return {};
        }

        // Jolt's world bounds are float, absolute.
        const auto bounds{ body->GetWorldSpaceBounds() };

        return PhysicsBounds{ .mCenter = core::double3{ ToFloat3( bounds.GetCenter() ) }, .mExtent = ToFloat3( bounds.GetExtent() ) };
    }

    auto JoltPhysicsWorld::GetActorCount() const -> core::usize {
        return mSimulation->mPhysicsSystem.GetNumBodies();
    }

    auto JoltPhysicsWorld::UpdateLayer( JPH::Body &body ) -> void {
        const auto layer{ GetObjectLayer( body.GetMotionType(), body.IsSensor(), GetActorLayer( body.GetObjectLayer() ) ) };

        if ( body.GetObjectLayer() != layer ) {
            GetBodyInterface().SetObjectLayer( body.GetID(), layer );
        }
    }

    auto JoltPhysicsWorld::SetActorShape( const PhysicsActorID actor, const ShapeHandle &shape, const bool updateMass, const PhysicsActivation activation ) -> void {
        if ( const auto *native{ GetNativeShape( shape ) }; native && GetBody( actor ) ) {
            GetBodyInterface().SetShape( ToBodyID( actor ), native, updateMass, ToJolt( activation ) );
        }
    }

    // The height field under the shapes that move it.
    static auto FindHeightField( const JPH::Shape *shape ) -> const JPH::HeightFieldShape * {
        while ( shape && shape->GetType() == JPH::EShapeType::Decorated ) {
            shape = static_cast<const JPH::DecoratedShape *>( shape )->GetInnerShape();
        }

        return shape && shape->GetSubType() == JPH::EShapeSubType::HeightField ? static_cast<const JPH::HeightFieldShape *>( shape ) : nullptr;
    }

    auto JoltPhysicsWorld::SetActorHeights( const PhysicsActorID actor, const ColliderShapeDescription &field, const core::uint2 first, const core::uint2 end ) -> bool {
        const auto *body{ GetBody( actor ) };
        const auto *shape{ body ? FindHeightField( body->GetShape() ) : nullptr };

        if ( !shape || !field.mHeights ) {
            return false;
        }

        // Jolt stores blocks, and rounds the whole field up to them.
        const auto block{ static_cast<core::u32>( shape->GetBlockSize() ) };
        const auto count{ static_cast<core::u32>( shape->GetSampleCount() ) };
        const auto start{ first / block * block };
        const auto stop{ glm::min( ( end + block - 1u ) / block * block, core::uint2{ count } ) };

        if ( stop.x <= start.x || stop.y <= start.y ) {
            return true;
        }

        const auto size{ stop - start };
        const auto scale{ field.mDimensions * glm::abs( field.mScale ) };
        const auto lowest{ shape->GetMinHeightValue() };
        const auto highest{ shape->GetMaxHeightValue() };
        eastl::vector<core::f32> heights( static_cast<core::usize>( size.x ) * size.y, JPH::HeightFieldShapeConstants::cNoCollisionValue );

        for ( core::u32 y{}; y < size.y && start.y + y < field.mSampleCount; ++y ) {
            for ( core::u32 x{}; x < size.x && start.x + x < field.mSampleCount; ++x ) {
                const auto height{ ( *field.mHeights )[static_cast<core::usize>( start.y + y ) * field.mSampleCount + start.x + x] };

                if ( height == kHeightFieldNoCollision ) {
                    continue;
                }

                const auto metres{ height * scale.y };

                if ( metres < lowest || metres > highest ) {
                    return false;
                }

                heights[static_cast<core::usize>( y ) * size.x + x] = metres;
            }
        }

        // The world owns the body and nothing steps now, so the shape can change in place.
        JPH::TempAllocatorMalloc allocator{};
        const auto center{ body->GetShape()->GetCenterOfMass() };
        const_cast<JPH::HeightFieldShape *>( shape )->SetHeights( start.x, start.y, size.x, size.y, heights.data(), static_cast<intptr_t>( size.x ), allocator );

        auto &bodyInterface{ GetBodyInterface() };
        bodyInterface.NotifyShapeChanged( body->GetID(), center, false, JPH::EActivation::DontActivate );

        // What rests on the edited ground has to move with it.
        JPH::AABox box{
            JPH::Vec3{ static_cast<core::f32>( start.x ) * scale.x, lowest, static_cast<core::f32>( start.y ) * scale.z },
            JPH::Vec3{ static_cast<core::f32>( stop.x ) * scale.x, highest, static_cast<core::f32>( stop.y ) * scale.z }
        };
        box.Translate( ToJolt( field.mOffset * field.mScale ) );
        bodyInterface.ActivateBodiesInAABox( box.Transformed( body->GetWorldTransform().ToMat44() ), {}, {} );
        return true;
    }

    auto JoltPhysicsWorld::SetActorPose( const PhysicsActorID actor, const PhysicsPose &pose, const PhysicsActivation activation ) -> void {
        if ( GetBody( actor ) ) {
            GetBodyInterface().SetPositionAndRotationWhenChanged( ToBodyID( actor ), ToJolt( pose.mPosition ), ToJolt( pose.mRotation ), ToJolt( activation ) );
        }
    }

    // Jolt sets the velocity that reaches the pose in one step; CharacterVirtual reads it as ground velocity.
    auto JoltPhysicsWorld::MoveActorKinematic( const PhysicsActorID actor, const PhysicsPose &pose, const core::f32 step ) -> void {
        if ( GetBody( actor ) && step > 0.0f ) {
            GetBodyInterface().MoveKinematic( ToBodyID( actor ), ToJolt( pose.mPosition ), ToJolt( pose.mRotation ), step );
        }
    }

    auto JoltPhysicsWorld::SetActorMotion( const PhysicsActorID actor, const PhysicsMotionType motion, const PhysicsActivation activation ) -> void {
        if ( auto *body{ GetBody( actor ) } ) {
            GetBodyInterface().SetMotionType( body->GetID(), GetJoltMotionType( motion ), ToJolt( activation ) );
            UpdateLayer( *body );
        }
    }

    auto JoltPhysicsWorld::SetActorTrigger( const PhysicsActorID actor, const bool trigger ) -> void {
        auto *body{ GetBody( actor ) };

        if ( !body ) {
            return;
        }

        if ( body->IsSensor() != trigger ) {
            body->SetIsSensor( trigger );// World thread only; no simulation jobs are running here.
            GetBodyInterface().InvalidateContactCache( body->GetID() );
        }

        UpdateLayer( *body );
    }

    auto JoltPhysicsWorld::SetActorVelocity( const PhysicsActorID actor, const core::float3 &linear, const core::float3 &angular ) -> void {
        if ( GetBody( actor ) ) {
            GetBodyInterface().SetLinearAndAngularVelocity( ToBodyID( actor ), ToJolt( linear ), ToJolt( angular ) );
        }
    }

    auto JoltPhysicsWorld::SetActorLinearVelocity( const PhysicsActorID actor, const core::float3 &velocity ) -> void {
        if ( GetBody( actor ) ) {
            GetBodyInterface().SetLinearVelocity( ToBodyID( actor ), ToJolt( velocity ) );
        }
    }

    auto JoltPhysicsWorld::SetActorAngularVelocity( const PhysicsActorID actor, const core::float3 &velocity ) -> void {
        if ( GetBody( actor ) ) {
            GetBodyInterface().SetAngularVelocity( ToBodyID( actor ), ToJolt( velocity ) );
        }
    }

    auto JoltPhysicsWorld::SetActorGravityFactor( const PhysicsActorID actor, const core::f32 factor ) -> void {
        if ( GetBody( actor ) ) {
            GetBodyInterface().SetGravityFactor( ToBodyID( actor ), factor );
        }
    }

    auto JoltPhysicsWorld::SetActorMass( const PhysicsActorID actor, const core::f32 mass ) -> void {
        auto *body{ GetBody( actor ) };
        auto *motion{ body ? body->GetMotionProperties() : nullptr };

        if ( !motion || mass <= 0.0f ) {
            return;
        }

        auto properties{ body->GetShape()->GetMassProperties() };
        properties.ScaleToMass( mass );
        motion->SetMassProperties( motion->GetAllowedDOFs(), properties );
    }

    // The inertia comes back from the shape when the lock is lifted: a locked body has none.
    auto JoltPhysicsWorld::SetActorFreezeRotation( const PhysicsActorID actor, const bool frozen ) -> void {
        auto *body{ GetBody( actor ) };
        auto *motion{ body ? body->GetMotionProperties() : nullptr };
        const auto inverseMass{ motion ? motion->GetInverseMassUnchecked() : 0.0f };

        if ( inverseMass <= 0.0f ) {
            return;
        }

        auto properties{ body->GetShape()->GetMassProperties() };
        properties.ScaleToMass( 1.0f / inverseMass );
        motion->SetMassProperties( GetAllowedDofs( frozen ), properties );

        if ( frozen ) {
            motion->SetAngularVelocity( JPH::Vec3::sZero() );
        }
    }

    auto JoltPhysicsWorld::SetActorLayer( const PhysicsActorID actor, const core::u32 layer ) -> void {
        if ( const auto *body{ GetBody( actor ) } ) {
            GetBodyInterface().SetObjectLayer( body->GetID(), GetObjectLayer( body->GetMotionType(), body->IsSensor(), layer ) );
        }
    }

    auto JoltPhysicsWorld::SetLayerCollisions( const eastl::span<const core::u32> collisions ) -> void {
        mSimulation->mObjectLayerPairFilter.SetActorLayers( collisions );
    }

    auto JoltPhysicsWorld::SetActorMaterial( const PhysicsActorID actor, const core::f32 friction, const core::f32 restitution ) -> void {
        if ( GetBody( actor ) ) {
            GetBodyInterface().SetFriction( ToBodyID( actor ), friction );
            GetBodyInterface().SetRestitution( ToBodyID( actor ), restitution );
        }
    }

    // Acceleration and VelocityChange are a force and an impulse per unit mass ( per unit inertia
    // for torques ), so all four modes become Jolt's force or impulse. Each wakes the body.
    auto JoltPhysicsWorld::AddActorForce( const PhysicsActorID actor, const core::float3 &force, const PhysicsForceMode mode ) -> void {
        const auto *body{ GetBody( actor ) };

        if ( !body || !body->IsDynamic() || body->GetMotionProperties()->GetInverseMass() <= 0.0f ) {
            return;
        }

        auto &bodies{ GetBodyInterface() };
        const auto id{ ToBodyID( actor ) };
        const auto mass{ 1.0f / body->GetMotionProperties()->GetInverseMass() };
        const auto value{ ToJolt( force ) };

        switch ( mode ) {
            case PhysicsForceMode::eForce: bodies.AddForce( id, value ); break;
            case PhysicsForceMode::eAcceleration: bodies.AddForce( id, value * mass ); break;
            case PhysicsForceMode::eImpulse: bodies.AddImpulse( id, value ); break;
            case PhysicsForceMode::eVelocityChange: bodies.AddImpulse( id, value * mass ); break;
        }
    }

    auto JoltPhysicsWorld::AddActorTorque( const PhysicsActorID actor, const core::float3 &torque, const PhysicsForceMode mode ) -> void {
        const auto *body{ GetBody( actor ) };

        if ( !body || !body->IsDynamic() ) {
            return;
        }

        auto &bodies{ GetBodyInterface() };
        const auto id{ ToBodyID( actor ) };
        const auto value{ ToJolt( torque ) };

        // The world-space inertia turns an angular acceleration into a torque: tau = I * alpha.
        const auto scaledByInertia{ [&] { return body->GetInverseInertia().Inversed3x3().Multiply3x3( value ); } };

        switch ( mode ) {
            case PhysicsForceMode::eForce: bodies.AddTorque( id, value ); break;
            case PhysicsForceMode::eAcceleration: bodies.AddTorque( id, scaledByInertia() ); break;
            case PhysicsForceMode::eImpulse: bodies.AddAngularImpulse( id, value ); break;
            case PhysicsForceMode::eVelocityChange: bodies.AddAngularImpulse( id, scaledByInertia() ); break;
        }
    }

    auto JoltPhysicsWorld::ActivateActor( const PhysicsActorID actor ) -> void {
        if ( GetBody( actor ) ) {
            GetBodyInterface().ActivateBody( ToBodyID( actor ) );
        }
    }

    JoltBuoyancy::JoltBuoyancy( JoltPhysicsWorld &world )
        : mWorld{ world } {
    }

    // WaterShapeTest: Jolt computes the submerged volume, drag and the resulting impulse.
    auto JoltBuoyancy::ApplyBuoyancy( const PhysicsActorID actor, const PhysicsBuoyancyInput &input ) -> void {
        auto *body{ mWorld.GetBody( actor ) };

        if ( !body || !body->IsDynamic() ) {
            return;
        }

        body->ApplyBuoyancyImpulse( ToJolt( input.mSurfacePoint ), ToJolt( input.mSurfaceNormal ), input.mBuoyancy, input.mLinearDrag,
            input.mAngularDrag, ToJolt( input.mFlowVelocity ), mWorld.GetSystem().GetGravity(), input.mStep );
    }
}// namespace mikoto::physics::jolt
