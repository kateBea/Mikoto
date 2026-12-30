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

#include <Physics/Box3D/Box3DPhysicsWorld.hh>

#if defined( MIKOTO_ENABLE_BOX3D )

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Physics/Box3D/Box3DShape.hh>
#include <Physics/Box3D/Box3DUtility.hh>

#include <Threading/Utility.hh>

namespace mikoto::physics {

    using namespace mikoto::core;

    // Box3D's recommended solver sub-steps per step ( b3World_Step ).
    static constexpr int kSubSteps{ 4 };

    // More workers than this only get in each other's way ( b3WorldDef::workerCount ).
    static constexpr u32 kMostWorkers{ 8 };

    // Shapes get unit density; the body is then scaled to the requested mass.
    static constexpr f32 kUnitDensity{ 1.0f };

    // A shape's bits: the 32 layers, the same again for ragdolls, and one in every mask, so a query meets
    // shapes that collide with nothing. That one leaves the last two layers a single bit for ragdolls.
    // Callbacks could tell more, but a recording can't be played back with them.
    static constexpr u32 kLastRagdollLayer{ 30 };
    static constexpr u32 kFirstRagdollBit{ 32 };
    static constexpr u64 kQueryBit{ u64{ 1 } << 63 };

    // Every body is swept against what stands still. Only what is faster than this, in metres per
    // second, is also swept against what moves, which Box3D asks to use sparingly.
    static constexpr f32 kBulletSpeed{ 15.0f };

    static auto ToBodyType( const PhysicsMotionType motion ) -> b3BodyType {
        switch ( motion ) {
            case PhysicsMotionType::eStatic:
                return b3_staticBody;
            case PhysicsMotionType::eKinematic:
                return b3_kinematicBody;
            default:
                return b3_dynamicBody;
        }
    }

    static auto ToMotion( const b3BodyType type ) -> PhysicsMotionType {
        switch ( type ) {
            case b3_staticBody:
                return PhysicsMotionType::eStatic;
            case b3_kinematicBody:
                return PhysicsMotionType::eKinematic;
            default:
                return PhysicsMotionType::eDynamic;
        }
    }

    static auto MakeLocks( const bool frozen ) -> b3MotionLocks {
        return {
            .angularX = frozen,
            .angularY = frozen,
            .angularZ = frozen,
        };
    }

    static auto IsStatic( const b3ShapeId shape ) -> bool {
        return b3Shape_IsValid( shape ) && b3Body_GetType( b3Shape_GetBody( shape ) ) == b3_staticBody;
    }

    static auto MustBeStatic( const ShapeHandle &shape ) -> bool {
        return shape && shape->MustBeStatic();
    }

    Box3DPhysicsWorld::Box3DPhysicsWorld( const PhysicsWorldDescription &description, const PhysicsCapabilityFlags capabilities )
        : mCapabilities{ capabilities } {
        auto definition{ b3DefaultWorldDef() };
        definition.gravity = ToBox3D( description.GetGravity() );
        definition.workerCount = glm::clamp( threading::GetThreadConcurrency() / 2u, 1u, kMostWorkers );
        mWorld = b3CreateWorld( &definition );

        if ( !b3World_IsValid( mWorld ) ) {
            MKT_THROW_RUNTIME_ERROR( "Box3D has no room for another world." );
        }

        mJoints = eastl::make_unique<Box3DJointSimulation>( mWorld );
        mCharacters = eastl::make_unique<Box3DCharacterSimulation>( *this );
        mRagdolls = eastl::make_unique<Box3DRagdollSimulation>( *this );
        mDestruction = eastl::make_unique<Box3DDestruction>( *this );
        mDebugDraw = eastl::make_unique<Box3DDebugDraw>( *this );
        mRecording = eastl::make_unique<Box3DRecording>( mWorld );
    }

    Box3DPhysicsWorld::~Box3DPhysicsWorld() {
        if ( mStep.valid() ) {
            mStep.wait();
        }

        // A recording that runs has to let go of the world first.
        mRecording.reset();
        b3DestroyWorld( mWorld );
    }

    auto Box3DPhysicsWorld::GetCapabilities() const -> PhysicsCapabilityFlags {
        return mCapabilities;
    }

    auto Box3DPhysicsWorld::GetId() const -> b3WorldId {
        return mWorld;
    }

    auto Box3DPhysicsWorld::GetBodies() const -> const ankerl::unordered_dense::map<u64, Body> & {
        return mBodies;
    }

    auto Box3DPhysicsWorld::Find( const PhysicsActorID actor ) -> Body * {
        const auto found{ mBodies.find( actor.mValue ) };
        return found == mBodies.end() ? nullptr : &found->second;
    }

    auto Box3DPhysicsWorld::Find( const PhysicsActorID actor ) const -> const Body * {
        const auto found{ mBodies.find( actor.mValue ) };
        return found == mBodies.end() ? nullptr : &found->second;
    }

    // ---------------------------------------------------------------- Whose a shape is

    auto Box3DPhysicsWorld::MakeFilter( const u32 layer, const Box3DShapeGroup group ) const -> b3Filter {
        const u64 collisions{ mLayerCollisions[layer] };
        b3Filter filter{
            .categoryBits = u64{ 1 } << layer,
            .maskBits = collisions | kQueryBit,
        };

        if ( group == Box3DShapeGroup::eRagdoll ) {
            filter.categoryBits = u64{ 1 } << ( kFirstRagdollBit + glm::min( layer, kLastRagdollLayer ) );
        }

        // Character controllers walk through ragdolls.
        if ( group != Box3DShapeGroup::eCharacter ) {
            const auto last{ collisions >> ( kLastRagdollLayer + 1 ) };
            const auto ragdolls{ ( collisions | last << kLastRagdollLayer ) & ~( u64{ 1 } << ( kLastRagdollLayer + 1 ) ) };
            filter.maskBits |= ragdolls << kFirstRagdollBit;
        }

        return filter;
    }

    auto Box3DPhysicsWorld::AddOwner( const b3ShapeId shape, const Box3DShapeOwner &owner ) -> void {
        mOwners[b3StoreShapeId( shape )] = owner;
    }

    auto Box3DPhysicsWorld::RetireOwner( const b3ShapeId shape ) -> void {
        mRetiredOwners.push_back( b3StoreShapeId( shape ) );
    }

    auto Box3DPhysicsWorld::SetOwnerLayer( const b3ShapeId shape, const u32 layer ) -> void {
        const auto found{ mOwners.find( b3StoreShapeId( shape ) ) };

        if ( found != mOwners.end() && found->second.mLayer != layer ) {
            found->second.mLayer = layer;
            b3Shape_SetFilter( shape, MakeFilter( layer, found->second.mGroup ), true );
        }
    }

    auto Box3DPhysicsWorld::FindOwner( const b3ShapeId shape ) const -> const Box3DShapeOwner * {
        const auto found{ mOwners.find( b3StoreShapeId( shape ) ) };
        return found == mOwners.end() ? nullptr : &found->second;
    }

    auto Box3DPhysicsWorld::SetActorLayer( const PhysicsActorID actor, const u32 layer ) -> void {
        if ( auto *body{ Find( actor ) }; body && body->mLayer != layer ) {
            body->mLayer = layer;

            for ( const auto shape: body->mShapes ) {
                SetOwnerLayer( shape, layer );
            }
        }
    }

    auto Box3DPhysicsWorld::SetLayerCollisions( const eastl::span<const u32> collisions ) -> void {
        eastl::copy_n( collisions.begin(), eastl::min( collisions.size(), mLayerCollisions.size() ), mLayerCollisions.begin() );

        for ( const auto &[key, owner]: mOwners ) {
            if ( const auto shape{ b3LoadShapeId( key ) }; b3Shape_IsValid( shape ) ) {
                b3Shape_SetFilter( shape, MakeFilter( owner.mLayer, owner.mGroup ), true );
            }
        }
    }

    // Joints ask for these, and Box3D's keep the bodies they connect from touching by themselves.
    auto Box3DPhysicsWorld::SetIgnoredContactPairs( BodyPairs ) -> bool {
        return false;
    }

    // ---------------------------------------------------------------- Actors

    auto Box3DPhysicsWorld::CreateShapes( Body &body ) -> void {
        if ( !body.mShape ) {
            return;
        }

        auto definition{ b3DefaultShapeDef() };
        definition.density = kUnitDensity;
        definition.baseMaterial.friction = body.mFriction;
        definition.baseMaterial.restitution = body.mRestitution;
        definition.filter = MakeFilter( body.mLayer, Box3DShapeGroup::eActor );
        definition.isSensor = body.mTrigger;

        // Sensors only see shapes that ask to be seen.
        definition.enableSensorEvents = true;
        definition.enableContactEvents = true;
        definition.invokeContactCreation = true;
        definition.updateBodyMass = false;

        const auto actor{ GetActorOf( body.mId ) };

        for ( const auto &primitive: static_cast<const Box3DShape &>( *body.mShape ).GetPrimitives() ) {
            b3ShapeId shape{};

            switch ( primitive.mKind ) {
                case Box3DPrimitive::Kind::eSphere:
                    shape = b3CreateSphereShape( body.mId, &definition, &primitive.mSphere );
                    break;
                case Box3DPrimitive::Kind::eCapsule:
                    shape = b3CreateCapsuleShape( body.mId, &definition, &primitive.mCapsule );
                    break;
                case Box3DPrimitive::Kind::eHull:
                    shape = b3CreateHullShape( body.mId, &definition, primitive.mHull.get() );
                    break;
                case Box3DPrimitive::Kind::eMesh:
                    shape = b3CreateMeshShape( body.mId, &definition, primitive.mMesh.get(), b3Vec3_one );
                    break;
                case Box3DPrimitive::Kind::eHeightField: {
                    auto place{ body.mId };

                    if ( primitive.mOffset != float3{} ) {
                        auto field{ b3DefaultBodyDef() };
                        field.position = b3Body_GetWorldPoint( body.mId, ToBox3D( primitive.mOffset ) );
                        field.rotation = b3Body_GetRotation( body.mId );
                        field.isEnabled = b3Body_IsEnabled( body.mId );
                        place = body.mFields.emplace_back( b3CreateBody( mWorld, &field ) );
                    }

                    shape = b3CreateHeightFieldShape( place, &definition, primitive.mHeightField.get() );
                    break;
                }
            }

            body.mShapes.push_back( shape );
            AddOwner( shape, { .mActor = actor, .mUserData = body.mUserData, .mLayer = body.mLayer } );
        }
    }

    auto Box3DPhysicsWorld::DestroyShapes( Body &body ) -> void {
        for ( const auto shape: body.mShapes ) {
            RetireOwner( shape );
            b3DestroyShape( shape, false );
        }

        for ( const auto field: body.mFields ) {
            b3DestroyBody( field );
        }

        body.mShapes.clear();
        body.mFields.clear();
    }

    auto Box3DPhysicsWorld::ApplyMass( const Body &body ) -> void {
        SetBox3DMass( body.mId, body.mMass, body.mShape ? static_cast<const Box3DShape &>( *body.mShape ).GetCenterOfMassOffset() : float3{} );
    }

    auto Box3DPhysicsWorld::SetEnabled( const Body &body, const bool enabled ) -> void {
        const auto apply{ enabled ? &b3Body_Enable : &b3Body_Disable };
        apply( body.mId );

        for ( const auto field: body.mFields ) {
            apply( field );
        }
    }

    auto Box3DPhysicsWorld::CreateActors( const eastl::span<const PhysicsActorDescription> descriptions, const eastl::span<PhysicsActorID> actors ) -> void {
        MKT_BEGIN_PROFILER();

        for ( usize index{}; index < descriptions.size() && index < actors.size(); ++index ) {
            const auto &description{ descriptions[index] };

            auto definition{ b3DefaultBodyDef() };
            definition.type = MustBeStatic( description.mShape ) ? b3_staticBody : ToBodyType( description.mMotion );
            definition.position = ToBox3D( description.mPose.mPosition );
            definition.rotation = ToBox3D( glm::normalize( description.mPose.mRotation ) );
            definition.linearVelocity = ToBox3D( description.mLinearVelocity );
            definition.angularVelocity = ToBox3D( description.mAngularVelocity );
            definition.gravityScale = description.mGravityFactor;
            definition.motionLocks = MakeLocks( description.mFreezeRotation );
            definition.isBullet = description.mIsSwept && glm::length( description.mLinearVelocity ) > kBulletSpeed;

            // Outside the simulation until committed.
            definition.isEnabled = false;

            Body body{
                .mId = b3CreateBody( mWorld, &definition ),
                .mShape = description.mShape,
                .mUserData = description.mUserData,
                .mLayer = description.mLayer,
                .mMass = description.mMass,
                .mFriction = description.mFriction,
                .mRestitution = description.mRestitution,
                .mTrigger = description.mTrigger,
                .mIsSwept = description.mIsSwept,
            };

            CreateShapes( body );
            ApplyMass( body );
            actors[index] = GetActorOf( body.mId );
            mBodies.emplace( actors[index].mValue, eastl::move( body ) );
        }
    }

    struct Box3DActorBatch final : PhysicsActorBatchState {
        eastl::vector<PhysicsActorID> mActors{};
    };

    auto Box3DPhysicsWorld::PrepareActors( const eastl::span<const PhysicsActorID> actors ) -> PhysicsActorBatch {
        auto state{ eastl::make_shared<Box3DActorBatch>() };
        state->mActors.assign( actors.begin(), actors.end() );
        return { .mState = state, .mCount = actors.size() };
    }

    auto Box3DPhysicsWorld::CommitActors( PhysicsActorBatch &batch, const PhysicsActivation activation ) -> void {
        MKT_BEGIN_PROFILER();

        if ( const auto *state{ static_cast<const Box3DActorBatch *>( batch.mState.get() ) } ) {
            for ( const auto actor: state->mActors ) {
                if ( const auto *body{ Find( actor ) } ) {
                    // Enabling wakes a body.
                    SetEnabled( *body, true );

                    if ( activation == PhysicsActivation::eLeaveAsleep && b3Body_GetType( body->mId ) != b3_staticBody ) {
                        b3Body_SetAwake( body->mId, false );
                    }
                }
            }
        }

        batch = {};
    }

    auto Box3DPhysicsWorld::AbortActors( PhysicsActorBatch &batch ) -> void {
        // The bodies stay created and disabled until destroyed, as the interface asks.
        batch = {};
    }

    auto Box3DPhysicsWorld::RemoveActors( const eastl::span<const PhysicsActorID> actors ) -> void {
        for ( const auto actor: actors ) {
            if ( const auto *body{ Find( actor ) } ) {
                SetEnabled( *body, false );
            }
        }
    }

    auto Box3DPhysicsWorld::DestroyActors( const eastl::span<const PhysicsActorID> actors ) -> void {
        for ( const auto actor: actors ) {
            if ( auto *body{ Find( actor ) } ) {
                DestroyShapes( *body );
                b3DestroyBody( body->mId );
                mBodies.erase( actor.mValue );
            }
        }
    }

    auto Box3DPhysicsWorld::ReadActor( const PhysicsActorID actor, PhysicsActorState &state ) const -> bool {
        const auto *body{ Find( actor ) };

        if ( !body ) {
            return false;
        }

        const auto id{ body->mId };
        state.mPose = ToPose( b3Body_GetTransform( id ) );
        state.mLinearVelocity = ToFloat3( b3Body_GetLinearVelocity( id ) );
        state.mAngularVelocity = ToFloat3( b3Body_GetAngularVelocity( id ) );
        state.mMotion = ToMotion( b3Body_GetType( id ) );
        state.mGravityFactor = b3Body_GetGravityScale( id );
        state.mInverseMass = b3Body_GetInverseMass( id );
        state.mFriction = body->mFriction;
        state.mRestitution = body->mRestitution;
        state.mLayer = body->mLayer;
        state.mActive = state.mMotion != PhysicsMotionType::eStatic && b3Body_IsAwake( id );
        state.mTrigger = body->mTrigger;
        state.mFreezeRotation = b3Body_GetMotionLocks( id ).angularX;
        state.mInSimulation = b3Body_IsEnabled( id );
        state.mMustBeStatic = MustBeStatic( body->mShape );
        return true;
    }

    auto Box3DPhysicsWorld::GetActorBounds( const PhysicsActorID actor ) const -> PhysicsBounds {
        const auto *body{ Find( actor ) };

        if ( !body || body->mShapes.empty() ) {
            return {};
        }

        auto lower{ float3{ eastl::numeric_limits<f32>::max() } };
        auto upper{ float3{ eastl::numeric_limits<f32>::lowest() } };

        for ( const auto shape: body->mShapes ) {
            const auto bounds{ b3Shape_GetAABB( shape ) };
            lower = glm::min( lower, ToFloat3( bounds.lowerBound ) );
            upper = glm::max( upper, ToFloat3( bounds.upperBound ) );
        }

        return { .mCenter = ( double3{ lower } + double3{ upper } ) * 0.5, .mExtent = ( upper - lower ) * 0.5f };
    }

    auto Box3DPhysicsWorld::GetActorCount() const -> usize {
        return mBodies.size();
    }

    auto Box3DPhysicsWorld::SetActorShape( const PhysicsActorID actor, const ShapeHandle &shape, const bool updateMass, const PhysicsActivation activation ) -> void {
        auto *body{ Find( actor ) };

        if ( !body ) {
            return;
        }

        DestroyShapes( *body );
        body->mShape = shape;

        if ( MustBeStatic( shape ) ) {
            b3Body_SetType( body->mId, b3_staticBody );
        }

        CreateShapes( *body );

        if ( updateMass ) {
            ApplyMass( *body );
        }

        if ( activation == PhysicsActivation::eActivate ) {
            ActivateActor( actor );
        }
    }

    // Box3D keeps heights packed between the field's lowest and highest, and its data can't change: cook again.
    auto Box3DPhysicsWorld::SetActorHeights( PhysicsActorID, const ColliderShapeDescription &, uint2, uint2 ) -> bool {
        return false;
    }

    auto Box3DPhysicsWorld::SetActorPose( const PhysicsActorID actor, const PhysicsPose &pose, const PhysicsActivation activation ) -> void {
        auto *body{ Find( actor ) };

        if ( !body ) {
            return;
        }

        const auto rotation{ ToBox3D( glm::normalize( pose.mRotation ) ) };
        b3Body_SetTransform( body->mId, ToBox3D( pose.mPosition ), rotation );

        // The bodies of height fields come along, in the order their shapes were made.
        auto field{ body->mFields.begin() };

        for ( usize index{}; field != body->mFields.end() && index < body->mShapes.size(); ++index ) {
            const auto &primitive{ static_cast<const Box3DShape &>( *body->mShape ).GetPrimitives()[index] };

            if ( primitive.mKind == Box3DPrimitive::Kind::eHeightField && primitive.mOffset != float3{} ) {
                b3Body_SetTransform( *field++, b3Body_GetWorldPoint( body->mId, ToBox3D( primitive.mOffset ) ), rotation );
            }
        }

        if ( activation == PhysicsActivation::eActivate ) {
            ActivateActor( actor );
        }
    }

    // Box3D sets the velocity that reaches the pose in one step, so bodies on the platform ride it.
    auto Box3DPhysicsWorld::MoveActorKinematic( const PhysicsActorID actor, const PhysicsPose &pose, const f32 step ) -> void {
        if ( const auto *body{ Find( actor ) }; body && step > 0.0f && b3Body_GetType( body->mId ) != b3_staticBody ) {
            const b3WorldTransform target{
                .p = ToBox3D( pose.mPosition ),
                .q = ToBox3D( glm::normalize( pose.mRotation ) ),
            };
            b3Body_SetTargetTransform( body->mId, target, step, true );
        }
    }

    auto Box3DPhysicsWorld::SetActorMotion( const PhysicsActorID actor, const PhysicsMotionType motion, const PhysicsActivation activation ) -> void {
        const auto *body{ Find( actor ) };

        if ( !body || ( motion != PhysicsMotionType::eStatic && MustBeStatic( body->mShape ) ) ) {
            return;
        }

        b3Body_SetType( body->mId, ToBodyType( motion ) );
        ApplyMass( *body );

        if ( activation == PhysicsActivation::eActivate ) {
            ActivateActor( actor );
        }
    }

    // Box3D fixes a shape's sensor flag at creation: recreate the shapes.
    auto Box3DPhysicsWorld::SetActorTrigger( const PhysicsActorID actor, const bool trigger ) -> void {
        if ( auto *body{ Find( actor ) }; body && body->mTrigger != trigger ) {
            body->mTrigger = trigger;
            DestroyShapes( *body );
            CreateShapes( *body );
            ApplyMass( *body );
        }
    }

    auto Box3DPhysicsWorld::SetActorVelocity( const PhysicsActorID actor, const float3 &linear, const float3 &angular ) -> void {
        SetActorLinearVelocity( actor, linear );
        SetActorAngularVelocity( actor, angular );
    }

    auto Box3DPhysicsWorld::SetActorLinearVelocity( const PhysicsActorID actor, const float3 &velocity ) -> void {
        if ( const auto *body{ Find( actor ) } ) {
            b3Body_SetLinearVelocity( body->mId, ToBox3D( velocity ) );
            b3Body_SetBullet( body->mId, body->mIsSwept && glm::length( velocity ) > kBulletSpeed );
        }
    }

    auto Box3DPhysicsWorld::SetActorAngularVelocity( const PhysicsActorID actor, const float3 &velocity ) -> void {
        if ( const auto *body{ Find( actor ) } ) {
            b3Body_SetAngularVelocity( body->mId, ToBox3D( velocity ) );
        }
    }

    auto Box3DPhysicsWorld::SetActorGravityFactor( const PhysicsActorID actor, const f32 factor ) -> void {
        if ( const auto *body{ Find( actor ) } ) {
            b3Body_SetGravityScale( body->mId, factor );
        }
    }

    auto Box3DPhysicsWorld::SetActorFreezeRotation( const PhysicsActorID actor, const bool frozen ) -> void {
        if ( const auto *body{ Find( actor ) } ) {
            b3Body_SetMotionLocks( body->mId, MakeLocks( frozen ) );

            if ( frozen ) {
                b3Body_SetAngularVelocity( body->mId, b3Vec3_zero );
            }
        }
    }

    auto Box3DPhysicsWorld::SetActorMass( const PhysicsActorID actor, const f32 mass ) -> void {
        if ( auto *body{ Find( actor ) } ) {
            body->mMass = mass;
            ApplyMass( *body );
        }
    }

    auto Box3DPhysicsWorld::SetActorMaterial( const PhysicsActorID actor, const f32 friction, const f32 restitution ) -> void {
        auto *body{ Find( actor ) };

        if ( !body || ( body->mFriction == friction && body->mRestitution == restitution ) ) {
            return;
        }

        body->mFriction = friction;
        body->mRestitution = restitution;

        for ( const auto shape: body->mShapes ) {
            b3Shape_SetFriction( shape, friction );
            b3Shape_SetRestitution( shape, restitution );
        }
    }

    auto Box3DPhysicsWorld::ActivateActor( const PhysicsActorID actor ) -> void {
        if ( const auto *body{ Find( actor ) }; body && b3Body_IsEnabled( body->mId ) && b3Body_GetType( body->mId ) != b3_staticBody ) {
            b3Body_SetAwake( body->mId, true );
        }
    }

    // Unity's ForceMode: accelerations and velocity changes are scaled by the mass, or for torques the
    // inertia, into forces and impulses.
    auto Box3DPhysicsWorld::AddActorForce( const PhysicsActorID actor, const float3 &force, const PhysicsForceMode mode ) -> void {
        const auto *body{ Find( actor ) };

        if ( !body || b3Body_GetType( body->mId ) != b3_dynamicBody ) {
            return;
        }

        const bool ignoresMass{ mode == PhysicsForceMode::eAcceleration || mode == PhysicsForceMode::eVelocityChange };
        const auto value{ ToBox3D( ignoresMass ? force * b3Body_GetMass( body->mId ) : force ) };
        const bool lasts{ mode == PhysicsForceMode::eForce || mode == PhysicsForceMode::eAcceleration };
        const auto apply{ lasts ? &b3Body_ApplyForceToCenter : &b3Body_ApplyLinearImpulseToCenter };
        apply( body->mId, value, true );
    }

    auto Box3DPhysicsWorld::AddActorTorque( const PhysicsActorID actor, const float3 &torque, const PhysicsForceMode mode ) -> void {
        const auto *body{ Find( actor ) };

        if ( !body || b3Body_GetType( body->mId ) != b3_dynamicBody ) {
            return;
        }

        auto value{ ToBox3D( torque ) };

        if ( mode == PhysicsForceMode::eAcceleration || mode == PhysicsForceMode::eVelocityChange ) {
            const auto local{ b3Body_GetLocalVector( body->mId, value ) };
            value = b3Body_GetWorldVector( body->mId, b3MulMV( b3Body_GetLocalRotationalInertia( body->mId ), local ) );
        }

        const bool lasts{ mode == PhysicsForceMode::eForce || mode == PhysicsForceMode::eAcceleration };
        const auto apply{ lasts ? &b3Body_ApplyTorque : &b3Body_ApplyAngularImpulse };
        apply( body->mId, value, true );
    }

    auto Box3DPhysicsWorld::SetGravity( const float3 &gravity ) -> void {
        b3World_SetGravity( mWorld, ToBox3D( gravity ) );
    }

    auto Box3DPhysicsWorld::GetGravity() const -> float3 {
        return ToFloat3( b3World_GetGravity( mWorld ) );
    }

    // ---------------------------------------------------------------- Steps and contacts

    auto Box3DPhysicsWorld::StartStep( const f32 step ) -> void {
        MKT_BEGIN_PROFILER();
        FinishStep();

        if ( step <= 0.0f ) {
            return;
        }

        mDestruction->StartStep();
        mStep = std::async( std::launch::async, [this, step] {
            b3World_Step( mWorld, step, kSubSteps );
        } );
    }

    auto Box3DPhysicsWorld::FinishStep() -> void {
        if ( !mStep.valid() ) {
            return;
        }

        MKT_BEGIN_PROFILER();
        mStep.get();
        ReadEvents();
        mCharacters->FinishStep();
        mDestruction->FinishStep();
    }

    auto Box3DPhysicsWorld::IsStepping() const -> bool {
        return mStep.valid();
    }

    auto Box3DPhysicsWorld::ReadEvents() -> void {
        const auto getUserData{ [this]( const b3ShapeId shape ) {
            const auto *owner{ FindOwner( shape ) };
            return owner ? owner->mUserData : 0;
        } };

        const auto contacts{ b3World_GetContactEvents( mWorld ) };

        for ( int index{}; index < contacts.beginCount; ++index ) {
            const auto &event{ contacts.beginEvents[index] };
            ContactEvent detail{};

            // The manifold's first point, from A's shape toward B's.
            if ( b3Contact_IsValid( event.contactId ) ) {
                const auto data{ b3Contact_GetData( event.contactId ) };

                if ( data.manifoldCount > 0 && data.manifolds[0].pointCount > 0 ) {
                    const auto a{ b3Shape_GetBody( event.shapeIdA ) };
                    const auto b{ b3Shape_GetBody( event.shapeIdB ) };
                    const auto point{ b3Body_GetWorldCenterOfMass( a ) + data.manifolds[0].points[0].anchorA };
                    detail.mPoint = ToDouble3( point );
                    detail.mNormal = ToFloat3( data.manifolds[0].normal );
                    detail.mRelativeVelocity = ToFloat3( b3Body_GetWorldPointVelocity( b, point ) - b3Body_GetWorldPointVelocity( a, point ) );
                }
            }

            mContacts.AddContact( getUserData( event.shapeIdA ), getUserData( event.shapeIdB ), false, detail );
        }

        for ( int index{}; index < contacts.endCount; ++index ) {
            const auto &event{ contacts.endEvents[index] };
            mContacts.RemoveContact( getUserData( event.shapeIdA ), getUserData( event.shapeIdB ), false );
        }

        const auto sensors{ b3World_GetSensorEvents( mWorld ) };

        for ( int index{}; index < sensors.beginCount; ++index ) {
            const auto &event{ sensors.beginEvents[index] };

            // A trigger doesn't notice the ground it was put on.
            if ( IsStatic( event.sensorShapeId ) && IsStatic( event.visitorShapeId ) ) {
                continue;
            }

            mContacts.AddContact( getUserData( event.sensorShapeId ), getUserData( event.visitorShapeId ), true );
        }

        for ( int index{}; index < sensors.endCount; ++index ) {
            const auto &event{ sensors.endEvents[index] };
            mContacts.RemoveContact( getUserData( event.sensorShapeId ), getUserData( event.visitorShapeId ), true );
        }

        mContacts.FinishStep();

        // Destroyed shapes have reported their last end events.
        for ( const auto key: mRetiredOwners ) {
            mOwners.erase( key );
        }

        mRetiredOwners.clear();
    }

    auto Box3DPhysicsWorld::GetContactBuffer() -> ContactEventBuffer & {
        return mContacts;
    }

    auto Box3DPhysicsWorld::GetContactEvents() -> eastl::vector<ContactEvent> {
        return mContacts.GetEvents();
    }

    auto Box3DPhysicsWorld::GetDroppedContactEventCount() const -> usize {
        return mContacts.GetDroppedEventCount();
    }

    auto Box3DPhysicsWorld::SetContactListeners( ContactListeners listeners ) -> void {
        mContacts.SetListeners( eastl::move( listeners ) );
    }

    auto Box3DPhysicsWorld::RestartContactNotifications() -> void {
        mContacts.RestartNotifications();
    }

    auto Box3DPhysicsWorld::ResetContacts() -> void {
        mContacts.Clear();
    }

    auto Box3DPhysicsWorld::FindFeature( const PhysicsCapabilityFlags capability ) -> PhysicsFeature * {
        using Bits = PhysicsCapabilityFlagsBits;

        if ( !HasCapabilities( mCapabilities, capability ) ) {
            return nullptr;
        }

        if ( capability == Bits::Joints ) {
            return mJoints.get();
        }

        if ( capability == Bits::CharacterControllers ) {
            return mCharacters.get();
        }

        if ( capability == Bits::Ragdolls ) {
            return mRagdolls.get();
        }

        if ( capability == Bits::Destruction ) {
            return mDestruction.get();
        }

        if ( capability == Bits::DebugDraw ) {
            return mDebugDraw.get();
        }

        if ( capability == Bits::Recording ) {
            return mRecording.get();
        }

        return nullptr;
    }
}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX3D
