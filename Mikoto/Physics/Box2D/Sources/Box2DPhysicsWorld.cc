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


#include <Physics/Box2D/Box2DPhysicsWorld.hh>

#if defined( MIKOTO_ENABLE_BOX2D )

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Core/Profiler.hh>

#include <Physics/Box2D/Box2DDebugDraw.hh>
#include <Physics/Box2D/Box2DJoints.hh>
#include <Physics/Box2D/Box2DShape.hh>

namespace mikoto::physics {

    // Box2D's recommended solver sub-steps per step ( b2World_Step ).
    static constexpr int kSubSteps{ 4 };

    // Shapes get unit density; ApplyMass then scales the body to the requested mass.
    static constexpr core::f32 kUnitDensity{ 1.0f };

    // A 2D body's bounds are this thick in Z, so 3D queries and debug boxes see it.
    static constexpr core::f32 kBoundsHalfDepth{ 0.5f };

    // Above the 32 layer bits, in every shape's mask: a query meets shapes that collide with nothing.
    static constexpr uint64_t kQueryBit{ uint64_t{ 1 } << 32 };

    // Queries see every shape; the static-only filter is applied in the callbacks.
    static constexpr b2QueryFilter kEverything{ .categoryBits = ~uint64_t{}, .maskBits = ~uint64_t{} };

    static constexpr core::float3 kZAxis{ 0.0f, 0.0f, 1.0f };

    using PositionScalar = decltype( b2Pos{}.x );

    static auto ToPos( const core::double3 &position ) -> b2Pos {
        return b2Pos{ static_cast<PositionScalar>( position.x ), static_cast<PositionScalar>( position.y ) };
    }

    static auto ToVec2( const core::float3 &value ) -> b2Vec2 {
        return b2Vec2{ value.x, value.y };
    }

    static auto ToRotation( const core::quat &rotation ) -> b2Rot {
        return b2MakeRot( GetAngleAboutZ( rotation ) );
    }

    static auto ToQuat( const b2Rot rotation ) -> core::quat {
        return glm::angleAxis( b2Rot_GetAngle( rotation ), kZAxis );
    }

    static auto ToBodyType( const PhysicsMotionType motion ) -> b2BodyType {
        switch ( motion ) {
            case PhysicsMotionType::eStatic:
                return b2_staticBody;
            case PhysicsMotionType::eKinematic:
                return b2_kinematicBody;
            default:
                return b2_dynamicBody;
        }
    }

    static auto ToMotion( const b2BodyType type ) -> PhysicsMotionType {
        switch ( type ) {
            case b2_staticBody:
                return PhysicsMotionType::eStatic;
            case b2_kinematicBody:
                return PhysicsMotionType::eKinematic;
            default:
                return PhysicsMotionType::eDynamic;
        }
    }

    Box2DPhysicsWorld::Box2DPhysicsWorld( const PhysicsWorldDescription &description, const PhysicsCapabilityFlags capabilities )
        : mCapabilities{ capabilities } {
        auto definition{ b2DefaultWorldDef() };
        definition.gravity = ToVec2( description.GetGravity() );
        mWorld = b2CreateWorld( &definition );

        // Pairs joined by a joint never touch ( SetIgnoredContactPairs ).
        b2World_SetCustomFilterCallback( mWorld, &Box2DPhysicsWorld::ShouldCollide, this );

        mJoints = eastl::make_unique<Box2DJointSimulation>( mWorld );
        mDebugDraw = eastl::make_unique<Box2DDebugDraw>( *this );
    }

    Box2DPhysicsWorld::~Box2DPhysicsWorld() {
        if ( b2World_IsValid( mWorld ) ) {
            b2DestroyWorld( mWorld );
        }
    }

    auto Box2DPhysicsWorld::GetCapabilities() const -> PhysicsCapabilityFlags {
        return mCapabilities;
    }

    auto Box2DPhysicsWorld::Find( const PhysicsActorID actor ) -> Body * {
        const auto found{ actor.IsValid() ? mBodies.find( actor.mValue ) : mBodies.end() };
        return found != mBodies.end() ? &found->second : nullptr;
    }

    auto Box2DPhysicsWorld::Find( const PhysicsActorID actor ) const -> const Body * {
        const auto found{ actor.IsValid() ? mBodies.find( actor.mValue ) : mBodies.end() };
        return found != mBodies.end() ? &found->second : nullptr;
    }

    auto Box2DPhysicsWorld::MakeFilter( const core::u32 layer ) const -> b2Filter {
        auto filter{ b2DefaultFilter() };
        filter.categoryBits = uint64_t{ 1 } << layer;
        filter.maskBits = mLayerCollisions[layer] | kQueryBit;
        return filter;
    }

    auto Box2DPhysicsWorld::ApplyFilter( const Body &body ) -> void {
        for ( const auto shape: body.mShapes ) {
            b2Shape_SetFilter( shape, MakeFilter( body.mLayer ) );
        }
    }

    auto Box2DPhysicsWorld::SetActorLayer( const PhysicsActorID actor, const core::u32 layer ) -> void {
        if ( auto *body{ Find( actor ) }; body && body->mLayer != layer ) {
            body->mLayer = layer;
            ApplyFilter( *body );
        }
    }

    auto Box2DPhysicsWorld::SetLayerCollisions( const eastl::span<const core::u32> collisions ) -> void {
        eastl::copy_n( collisions.begin(), eastl::min( collisions.size(), mLayerCollisions.size() ), mLayerCollisions.begin() );

        for ( const auto &[id, body]: mBodies ) {
            ApplyFilter( body );
        }
    }

    auto Box2DPhysicsWorld::CreateShapes( Body &body ) -> void {
        if ( !body.mShape ) {
            return;
        }

        auto definition{ b2DefaultShapeDef() };
        definition.density = kUnitDensity;
        definition.material.friction = body.mFriction;
        definition.material.restitution = body.mRestitution;
        definition.isSensor = body.mTrigger;
        // Sensors only see shapes that ask to be seen.
        definition.enableSensorEvents = true;
        definition.enableCustomFiltering = true;
        definition.updateBodyMass = false;
        definition.filter = MakeFilter( body.mLayer );

        for ( const auto &primitive: static_cast<const Box2DShape &>( *body.mShape ).GetPrimitives() ) {
            b2ShapeId shape{};

            switch ( primitive.mKind ) {
                case Box2DPrimitive::Kind::eCircle:
                    shape = b2CreateCircleShape( body.mId, &definition, &primitive.mCircle );
                    break;
                case Box2DPrimitive::Kind::eCapsule:
                    shape = b2CreateCapsuleShape( body.mId, &definition, &primitive.mCapsule );
                    break;
                case Box2DPrimitive::Kind::ePolygon:
                    shape = b2CreatePolygonShape( body.mId, &definition, &primitive.mPolygon );
                    break;
                case Box2DPrimitive::Kind::eSegment:
                    shape = b2CreateSegmentShape( body.mId, &definition, &primitive.mSegment );
                    break;
            }

            body.mShapes.push_back( shape );
            mShapeUserData[b2StoreShapeId( shape )] = body.mUserData;
        }

        b2Body_UpdateMassFromShapes( body.mId );
    }

    auto Box2DPhysicsWorld::DestroyShapes( Body &body ) -> void {
        for ( const auto shape: body.mShapes ) {
            if ( b2Shape_IsValid( shape ) ) {
                b2DestroyShape( shape, false );
            }

            // Kept until the next step's end events have named it.
            mRetiredShapes.push_back( b2StoreShapeId( shape ) );
        }

        body.mShapes.clear();
    }

    // Box2D computes mass from density and area; the scene gives a mass. Scale the computed
    // mass data so the mass matches, inertia with it ( both are linear in density ).
    auto Box2DPhysicsWorld::ApplyMass( Body &body ) -> void {
        if ( b2Body_GetType( body.mId ) != b2_dynamicBody ) {
            return;
        }

        auto data{ b2Body_GetMassData( body.mId ) };

        if ( data.mass <= 0.0f || body.mMass <= 0.0f ) {
            return;
        }

        const auto scale{ body.mMass / data.mass };
        data.mass = body.mMass;
        data.rotationalInertia *= scale;
        b2Body_SetMassData( body.mId, data );
    }

    auto Box2DPhysicsWorld::CreateActors( eastl::span<const PhysicsActorDescription> descriptions, eastl::span<PhysicsActorID> actors ) -> void {
        MKT_BEGIN_PROFILER();

        for ( core::usize index{}; index < descriptions.size() && index < actors.size(); ++index ) {
            const auto &description{ descriptions[index] };
            auto definition{ b2DefaultBodyDef() };
            definition.type = ToBodyType( description.mMotion );
            definition.position = ToPos( description.mPose.mPosition );
            definition.rotation = ToRotation( description.mPose.mRotation );
            definition.linearVelocity = ToVec2( description.mLinearVelocity );
            definition.angularVelocity = description.mAngularVelocity.z;
            definition.gravityScale = description.mGravityFactor;
            definition.motionLocks.angularZ = description.mFreezeRotation;
            // Outside the simulation until committed.
            definition.isEnabled = false;

            Body body{
                .mId = b2CreateBody( mWorld, &definition ),
                .mShape = description.mShape,
                .mUserData = description.mUserData,
                .mLayer = description.mLayer,
                .mDepth = description.mPose.mPosition.z,
                .mMass = description.mMass,
                .mFriction = description.mFriction,
                .mRestitution = description.mRestitution,
                .mTrigger = description.mTrigger,
            };

            CreateShapes( body );
            ApplyMass( body );

            const PhysicsActorID actor{ b2StoreBodyId( body.mId ) };
            mBodies.emplace( actor.mValue, eastl::move( body ) );
            actors[index] = actor;
        }
    }

    struct Box2DActorBatch final : PhysicsActorBatchState {
        eastl::vector<PhysicsActorID> mActors{};
    };

    auto Box2DPhysicsWorld::PrepareActors( eastl::span<const PhysicsActorID> actors ) -> PhysicsActorBatch {
        auto state{ eastl::make_shared<Box2DActorBatch>() };
        state->mActors.assign( actors.begin(), actors.end() );
        return { .mState = state, .mCount = actors.size() };
    }

    auto Box2DPhysicsWorld::CommitActors( PhysicsActorBatch &batch, const PhysicsActivation activation ) -> void {
        if ( const auto *state{ static_cast<const Box2DActorBatch *>( batch.mState.get() ) } ) {
            for ( const auto actor: state->mActors ) {
                if ( const auto *body{ Find( actor ) } ) {
                    b2Body_Enable( body->mId );

                    if ( activation == PhysicsActivation::eActivate ) {
                        b2Body_SetAwake( body->mId, true );
                    }
                }
            }
        }

        batch = {};
    }

    auto Box2DPhysicsWorld::AbortActors( PhysicsActorBatch &batch ) -> void {
        // The bodies stay created and disabled until destroyed, as the interface asks.
        batch = {};
    }

    auto Box2DPhysicsWorld::RemoveActors( eastl::span<const PhysicsActorID> actors ) -> void {
        for ( const auto actor: actors ) {
            if ( const auto *body{ Find( actor ) } ) {
                b2Body_Disable( body->mId );
            }
        }
    }

    auto Box2DPhysicsWorld::DestroyActors( eastl::span<const PhysicsActorID> actors ) -> void {
        for ( const auto actor: actors ) {
            if ( auto *body{ Find( actor ) } ) {
                DestroyShapes( *body );
                b2DestroyBody( body->mId );
                mBodies.erase( actor.mValue );
            }
        }
    }

    auto Box2DPhysicsWorld::ReadActor( const PhysicsActorID actor, PhysicsActorState &state ) const -> bool {
        const auto *body{ Find( actor ) };

        if ( body == nullptr ) {
            return false;
        }

        const auto position{ b2Body_GetPosition( body->mId ) };
        const auto velocity{ b2Body_GetLinearVelocity( body->mId ) };
        const auto mass{ b2Body_GetMass( body->mId ) };

        state.mPose = { core::double3{ position.x, position.y, body->mDepth }, ToQuat( b2Body_GetRotation( body->mId ) ) };
        state.mLinearVelocity = { velocity.x, velocity.y, 0.0f };
        state.mAngularVelocity = { 0.0f, 0.0f, b2Body_GetAngularVelocity( body->mId ) };
        state.mMotion = ToMotion( b2Body_GetType( body->mId ) );
        state.mGravityFactor = b2Body_GetGravityScale( body->mId );
        state.mInverseMass = mass > 0.0f ? 1.0f / mass : 0.0f;
        state.mFriction = body->mFriction;
        state.mRestitution = body->mRestitution;
        state.mLayer = body->mLayer;
        state.mActive = b2Body_IsAwake( body->mId );
        state.mTrigger = body->mTrigger;
        state.mFreezeRotation = b2Body_GetMotionLocks( body->mId ).angularZ;
        state.mInSimulation = b2Body_IsEnabled( body->mId );
        state.mMustBeStatic = body->mShape && body->mShape->MustBeStatic();
        return true;
    }

    auto Box2DPhysicsWorld::GetActorBounds( const PhysicsActorID actor ) const -> PhysicsBounds {
        const auto *body{ Find( actor ) };

        if ( body == nullptr || body->mShapes.empty() ) {
            return {};
        }

        const auto bounds{ b2Body_ComputeBounds( body->mId ) };
        const core::double3 lower{ bounds.lowerBound.x, bounds.lowerBound.y, body->mDepth };
        const core::double3 upper{ bounds.upperBound.x, bounds.upperBound.y, body->mDepth };
        const core::float3 extent{ core::float3{ upper - lower } * 0.5f };
        return { .mCenter = ( lower + upper ) * 0.5, .mExtent = { extent.x, extent.y, kBoundsHalfDepth } };
    }

    auto Box2DPhysicsWorld::GetActorCount() const -> core::usize {
        return mBodies.size();
    }

    auto Box2DPhysicsWorld::SetActorShape( const PhysicsActorID actor, const ShapeHandle &shape, const bool updateMass, const PhysicsActivation activation ) -> void {
        if ( auto *body{ Find( actor ) } ) {
            DestroyShapes( *body );
            body->mShape = shape;
            CreateShapes( *body );

            if ( updateMass ) {
                ApplyMass( *body );
            }

            if ( activation == PhysicsActivation::eActivate ) {
                b2Body_SetAwake( body->mId, true );
            }
        }
    }

    // 2D has no height fields.
    auto Box2DPhysicsWorld::SetActorHeights( PhysicsActorID, const ColliderShapeDescription &, core::uint2, core::uint2 ) -> bool {
        return false;
    }

    auto Box2DPhysicsWorld::SetActorPose( const PhysicsActorID actor, const PhysicsPose &pose, const PhysicsActivation activation ) -> void {
        if ( auto *body{ Find( actor ) } ) {
            body->mDepth = pose.mPosition.z;
            b2Body_SetTransform( body->mId, ToPos( pose.mPosition ), ToRotation( pose.mRotation ) );

            if ( activation == PhysicsActivation::eActivate && b2Body_GetType( body->mId ) != b2_staticBody ) {
                b2Body_SetAwake( body->mId, true );
            }
        }
    }

    // Box2D sets the velocity that reaches the pose in one step, so bodies on the platform ride it.
    auto Box2DPhysicsWorld::MoveActorKinematic( const PhysicsActorID actor, const PhysicsPose &pose, const core::f32 step ) -> void {
        if ( auto *body{ Find( actor ) }; body && step > 0.0f ) {
            body->mDepth = pose.mPosition.z;
            b2Body_SetTargetTransform( body->mId, b2WorldTransform{ .p = ToPos( pose.mPosition ), .q = ToRotation( pose.mRotation ) }, step, true );
        }
    }

    auto Box2DPhysicsWorld::SetActorMotion( const PhysicsActorID actor, const PhysicsMotionType motion, const PhysicsActivation activation ) -> void {
        if ( auto *body{ Find( actor ) } ) {
            b2Body_SetType( body->mId, ToBodyType( motion ) );
            b2Body_UpdateMassFromShapes( body->mId );
            ApplyMass( *body );

            if ( activation == PhysicsActivation::eActivate && motion != PhysicsMotionType::eStatic ) {
                b2Body_SetAwake( body->mId, true );
            }
        }
    }

    // Box2D fixes a shape's sensor flag at creation: recreate the shapes.
    auto Box2DPhysicsWorld::SetActorTrigger( const PhysicsActorID actor, const bool trigger ) -> void {
        if ( auto *body{ Find( actor ) }; body && body->mTrigger != trigger ) {
            body->mTrigger = trigger;
            DestroyShapes( *body );
            CreateShapes( *body );
            ApplyMass( *body );
        }
    }

    auto Box2DPhysicsWorld::SetActorVelocity( const PhysicsActorID actor, const core::float3 &linear, const core::float3 &angular ) -> void {
        SetActorLinearVelocity( actor, linear );
        SetActorAngularVelocity( actor, angular );
    }

    auto Box2DPhysicsWorld::SetActorLinearVelocity( const PhysicsActorID actor, const core::float3 &velocity ) -> void {
        if ( const auto *body{ Find( actor ) } ) {
            b2Body_SetLinearVelocity( body->mId, ToVec2( velocity ) );
        }
    }

    auto Box2DPhysicsWorld::SetActorAngularVelocity( const PhysicsActorID actor, const core::float3 &velocity ) -> void {
        if ( const auto *body{ Find( actor ) } ) {
            b2Body_SetAngularVelocity( body->mId, velocity.z );
        }
    }

    auto Box2DPhysicsWorld::SetActorGravityFactor( const PhysicsActorID actor, const core::f32 factor ) -> void {
        if ( const auto *body{ Find( actor ) } ) {
            b2Body_SetGravityScale( body->mId, factor );
        }
    }

    auto Box2DPhysicsWorld::SetActorFreezeRotation( const PhysicsActorID actor, const bool frozen ) -> void {
        if ( const auto *body{ Find( actor ) } ) {
            auto locks{ b2Body_GetMotionLocks( body->mId ) };
            locks.angularZ = frozen;
            b2Body_SetMotionLocks( body->mId, locks );

            if ( frozen ) {
                b2Body_SetAngularVelocity( body->mId, 0.0f );
            }
        }
    }

    auto Box2DPhysicsWorld::SetActorMass( const PhysicsActorID actor, const core::f32 mass ) -> void {
        if ( auto *body{ Find( actor ) } ) {
            body->mMass = mass;
            b2Body_UpdateMassFromShapes( body->mId );
            ApplyMass( *body );
        }
    }

    auto Box2DPhysicsWorld::SetActorMaterial( const PhysicsActorID actor, const core::f32 friction, const core::f32 restitution ) -> void {
        auto *body{ Find( actor ) };

        if ( body == nullptr || ( body->mFriction == friction && body->mRestitution == restitution ) ) {
            return;
        }

        body->mFriction = friction;
        body->mRestitution = restitution;

        for ( const auto shape: body->mShapes ) {
            b2Shape_SetFriction( shape, friction );
            b2Shape_SetRestitution( shape, restitution );
        }
    }

    auto Box2DPhysicsWorld::ActivateActor( const PhysicsActorID actor ) -> void {
        if ( const auto *body{ Find( actor ) }; body && b2Body_GetType( body->mId ) != b2_staticBody ) {
            b2Body_SetAwake( body->mId, true );
        }
    }

    auto Box2DPhysicsWorld::SetIgnoredContactPairs( BodyPairs pairs ) -> bool {
        if ( pairs == mIgnoredPairs ) {
            return false;
        }

        mIgnoredPairs = eastl::move( pairs );
        return true;
    }

    auto Box2DPhysicsWorld::ShouldCollide( const b2ShapeId shapeA, const b2ShapeId shapeB, void *context ) -> bool {
        const auto &world{ *static_cast<const Box2DPhysicsWorld *>( context ) };

        if ( world.mIgnoredPairs.empty() ) {
            return true;
        }

        const auto a{ world.GetShapeUserData( shapeA ) };
        const auto b{ world.GetShapeUserData( shapeB ) };
        return !world.mIgnoredPairs.contains( { a, b } ) && !world.mIgnoredPairs.contains( { b, a } );
    }

    auto Box2DPhysicsWorld::GetShapeUserData( const b2ShapeId shape ) const -> core::u64 {
        const auto found{ mShapeUserData.find( b2StoreShapeId( shape ) ) };
        return found != mShapeUserData.end() ? found->second : 0;
    }

    auto Box2DPhysicsWorld::GetBodies() const -> const ankerl::unordered_dense::map<core::u64, Body> & {
        return mBodies;
    }

    auto Box2DPhysicsWorld::GetContactEvents() -> eastl::vector<ContactEvent> {
        return mContacts.GetEvents();
    }

    auto Box2DPhysicsWorld::GetDroppedContactEventCount() const -> core::usize {
        return mContacts.GetDroppedEventCount();
    }

    auto Box2DPhysicsWorld::SetContactListeners( ContactListeners listeners ) -> void {
        mContacts.SetListeners( eastl::move( listeners ) );
    }

    auto Box2DPhysicsWorld::RestartContactNotifications() -> void {
        mContacts.RestartNotifications();
    }

    auto Box2DPhysicsWorld::ResetContacts() -> void {
        mContacts.Clear();
    }


    /** The nearest hit of a ray or a swept circle, honouring the query filter. */
    struct Box2DCastContext {
        const Box2DPhysicsWorld *mWorld{};
        const PhysicsQueryFilter *mFilter{};
        b2Pos mOrigin{};
        b2ShapeId mShape{};
        b2Pos mPoint{};
        b2Vec2 mNormal{};
        core::f32 mFraction{ 1.0f };
        bool mHit{};
    };

    static auto IsQueried( const Box2DPhysicsWorld &world, const b2ShapeId shape, const PhysicsQueryFilter &filter ) -> bool {
        // Triggers are never hit ( PhysicsQueryFilter ).
        if ( b2Shape_IsSensor( shape ) ) {
            return false;
        }

        return ( !filter.mStaticOnly || b2Body_GetType( b2Shape_GetBody( shape ) ) == b2_staticBody ) && filter.Accepts( world.GetShapeUserData( shape ) );
    }

    // Returning the fraction clips the cast there, so later calls only report nearer hits;
    // returning -1 ignores the shape ( b2CastResultCallbackFcn ).
    static auto OnCast( const b2ShapeId shape, const b2Pos point, const b2Vec2 normal, const float fraction, void *context ) -> float {
        auto &cast{ *static_cast<Box2DCastContext *>( context ) };

        // A ray leaves the shape it starts in without hitting it ( Unity's queriesStartInColliders
        // off ), so a character's ground ray from inside its own capsule finds the ground.
        if ( !IsQueried( *cast.mWorld, shape, *cast.mFilter ) || b2Shape_TestPoint( shape, cast.mOrigin ) ) {
            return -1.0f;
        }

        cast.mShape = shape;
        cast.mPoint = point;
        cast.mNormal = normal;
        cast.mFraction = fraction;
        cast.mHit = true;
        return fraction;
    }

    static auto MakeHit( const Box2DCastContext &cast, const PhysicsRay &ray, const core::u64 userData ) -> PhysicsRayHit {
        if ( !cast.mHit ) {
            return {};
        }

        const auto body{ b2Shape_GetBody( cast.mShape ) };
        const auto depth{ ray.mOrigin.z + static_cast<core::f64>( ray.mDirection.z * cast.mFraction ) };

        return {
            .mActor = PhysicsActorID{ b2StoreBodyId( body ) },
            .mUserData = userData,
            .mPosition = { cast.mPoint.x, cast.mPoint.y, depth },
            .mNormal = { cast.mNormal.x, cast.mNormal.y, 0.0f },
            .mFraction = cast.mFraction,
            .mHit = true,
        };
    }

    auto Box2DPhysicsWorld::CastRay( const PhysicsRay &ray, const PhysicsQueryFilter &filter ) const -> PhysicsRayHit {
        Box2DCastContext cast{ .mWorld = this, .mFilter = &filter, .mOrigin = ToPos( ray.mOrigin ) };
        ( void )b2World_CastRay( mWorld, ToPos( ray.mOrigin ), ToVec2( ray.mDirection ), kEverything, &OnCast, &cast );
        return MakeHit( cast, ray, cast.mHit ? GetShapeUserData( cast.mShape ) : 0 );
    }

    auto Box2DPhysicsWorld::CastSphere( const PhysicsRay &ray, const core::f32 radius, const PhysicsQueryFilter &filter ) const -> PhysicsRayHit {
        // A circle at the query origin ( proxies are relative to it ).
        const b2Vec2 centre{ 0.0f, 0.0f };
        const auto proxy{ b2MakeProxy( &centre, 1, radius ) };
        Box2DCastContext cast{ .mWorld = this, .mFilter = &filter, .mOrigin = ToPos( ray.mOrigin ) };
        ( void )b2World_CastShape( mWorld, ToPos( ray.mOrigin ), &proxy, ToVec2( ray.mDirection ), kEverything, &OnCast, &cast );
        return MakeHit( cast, ray, cast.mHit ? GetShapeUserData( cast.mShape ) : 0 );
    }

    struct Box2DOverlapContext {
        const Box2DPhysicsWorld *mWorld{};
        const PhysicsQueryFilter *mFilter{};
        eastl::vector<b2ShapeId> mShapes{};
    };

    static auto OnOverlap( const b2ShapeId shape, void *context ) -> bool {
        auto &overlap{ *static_cast<Box2DOverlapContext *>( context ) };

        if ( IsQueried( *overlap.mWorld, shape, *overlap.mFilter ) ) {
            overlap.mShapes.push_back( shape );
        }

        // Keep going: every shape is wanted.
        return true;
    }

    auto Box2DPhysicsWorld::OverlapSphere( const core::double3 &center, const core::f32 radius, const PhysicsQueryFilter &filter, eastl::vector<core::u64> &userData ) const -> void {
        const b2Vec2 origin{ 0.0f, 0.0f };
        const auto proxy{ b2MakeProxy( &origin, 1, radius ) };
        Box2DOverlapContext overlap{ .mWorld = this, .mFilter = &filter };
        ( void )b2World_OverlapShape( mWorld, ToPos( center ), &proxy, kEverything, &OnOverlap, &overlap );

        for ( const auto shape: overlap.mShapes ) {
            const auto data{ GetShapeUserData( shape ) };

            if ( eastl::find( userData.begin(), userData.end(), data ) == userData.end() ) {
                userData.push_back( data );
            }
        }
    }

    // Unity's ForceMode in 2D: accelerations and velocity changes are scaled by the mass ( or,
    // for torques, the rotational inertia ) into forces and impulses.
    auto Box2DPhysicsWorld::AddActorForce( const PhysicsActorID actor, const core::float3 &force, const PhysicsForceMode mode ) -> void {
        const auto *body{ Find( actor ) };

        if ( body == nullptr || b2Body_GetType( body->mId ) != b2_dynamicBody ) {
            return;
        }

        const auto mass{ b2Body_GetMass( body->mId ) };
        const auto value{ ToVec2( force ) };

        switch ( mode ) {
            case PhysicsForceMode::eForce:
                b2Body_ApplyForceToCenter( body->mId, value, true );
                break;
            case PhysicsForceMode::eAcceleration:
                b2Body_ApplyForceToCenter( body->mId, b2MulSV( mass, value ), true );
                break;
            case PhysicsForceMode::eImpulse:
                b2Body_ApplyLinearImpulseToCenter( body->mId, value, true );
                break;
            case PhysicsForceMode::eVelocityChange:
                b2Body_ApplyLinearImpulseToCenter( body->mId, b2MulSV( mass, value ), true );
                break;
        }
    }

    auto Box2DPhysicsWorld::AddActorTorque( const PhysicsActorID actor, const core::float3 &torque, const PhysicsForceMode mode ) -> void {
        const auto *body{ Find( actor ) };

        if ( body == nullptr || b2Body_GetType( body->mId ) != b2_dynamicBody ) {
            return;
        }

        const auto inertia{ b2Body_GetRotationalInertia( body->mId ) };

        switch ( mode ) {
            case PhysicsForceMode::eForce:
                b2Body_ApplyTorque( body->mId, torque.z, true );
                break;
            case PhysicsForceMode::eAcceleration:
                b2Body_ApplyTorque( body->mId, torque.z * inertia, true );
                break;
            case PhysicsForceMode::eImpulse:
                b2Body_ApplyAngularImpulse( body->mId, torque.z, true );
                break;
            case PhysicsForceMode::eVelocityChange:
                b2Body_ApplyAngularImpulse( body->mId, torque.z * inertia, true );
                break;
        }
    }

    auto Box2DPhysicsWorld::SetGravity( const core::float3 &gravity ) -> void {
        b2World_SetGravity( mWorld, ToVec2( gravity ) );
    }

    auto Box2DPhysicsWorld::GetGravity() const -> core::float3 {
        const auto gravity{ b2World_GetGravity( mWorld ) };
        return { gravity.x, gravity.y, 0.0f };
    }

    // Box2D steps on the calling thread ( no task system is given ), so the step runs here and
    // FinishStep reads its events back.
    auto Box2DPhysicsWorld::StartStep( const core::f32 step ) -> void {
        MKT_BEGIN_PROFILER();

        mStepping = true;
        b2World_Step( mWorld, step, kSubSteps );
    }

    auto Box2DPhysicsWorld::FinishStep() -> void {
        if ( !mStepping ) {
            return;
        }

        MKT_BEGIN_PROFILER();

        ReadEvents();
        mStepping = false;
    }

    auto Box2DPhysicsWorld::IsStepping() const -> bool {
        return mStepping;
    }

    auto Box2DPhysicsWorld::ReadEvents() -> void {
        const auto contacts{ b2World_GetContactEvents( mWorld ) };

        for ( int index{}; index < contacts.beginCount; ++index ) {
            const auto &event{ contacts.beginEvents[index] };
            const auto a{ GetShapeUserData( event.shapeIdA ) };
            const auto b{ GetShapeUserData( event.shapeIdB ) };
            ContactEvent detail{};

            // The manifold's first point, from A's shape toward B's ( b2Manifold ).
            if ( b2Contact_IsValid( event.contactId ) ) {
                const auto data{ b2Contact_GetData( event.contactId ) };

                if ( data.manifold.pointCount > 0 ) {
                    const auto origin{ b2Body_GetPosition( b2Shape_GetBody( event.shapeIdA ) ) };
                    const auto anchor{ data.manifold.points[0].anchorA };
                    detail.mPoint = { origin.x + anchor.x, origin.y + anchor.y, 0.0 };
                    detail.mNormal = { data.manifold.normal.x, data.manifold.normal.y, 0.0f };
                }
            }

            mContacts.AddContact( a, b, false, detail );
        }

        for ( int index{}; index < contacts.endCount; ++index ) {
            const auto &event{ contacts.endEvents[index] };
            mContacts.RemoveContact( GetShapeUserData( event.shapeIdA ), GetShapeUserData( event.shapeIdB ), false );
        }

        const auto sensors{ b2World_GetSensorEvents( mWorld ) };

        for ( int index{}; index < sensors.beginCount; ++index ) {
            const auto &event{ sensors.beginEvents[index] };
            mContacts.AddContact( GetShapeUserData( event.sensorShapeId ), GetShapeUserData( event.visitorShapeId ), true );
        }

        for ( int index{}; index < sensors.endCount; ++index ) {
            const auto &event{ sensors.endEvents[index] };
            mContacts.RemoveContact( GetShapeUserData( event.sensorShapeId ), GetShapeUserData( event.visitorShapeId ), true );
        }

        mContacts.FinishStep();

        // Destroyed shapes have reported their last end events.
        for ( const auto key: mRetiredShapes ) {
            mShapeUserData.erase( key );
        }

        mRetiredShapes.clear();
    }

    auto Box2DPhysicsWorld::FindFeature( const PhysicsCapabilityFlags capability ) -> PhysicsFeature * {
        if ( capability == PhysicsCapabilityFlagsBits::Joints ) {
            return mJoints.get();
        }

        if ( capability == PhysicsCapabilityFlagsBits::DebugDraw ) {
            return mDebugDraw.get();
        }

        return nullptr;
    }

}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX2D
