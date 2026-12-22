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

#include <glm/gtx/norm.hpp>

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/SoftBody/SoftBodyCreationSettings.h>
#include <Jolt/Physics/SoftBody/SoftBodyShape.h>

#include <Core/Profiler.hh>

#include <Physics/Jolt/JoltPhysicsWorldInternal.hh>

namespace mikoto::physics::jolt {

    using namespace mikoto::core;

    // Fine fabric needs a small particle radius to keep folds apart.
    static constexpr core::f32 kClothParticleRadius{ 0.008f };

    // Air at sea level ( kg/m^3 ); engine lengths are metres.
    static constexpr core::f32 kAirDensity{ 1.225f };

    // Aerodynamic coefficients are clamped to these, the gust share to [0, 1].
    static constexpr core::f32 kMaxAerodynamicCoefficient{ 4.0f };

    // Skin friction: a small share of the air flowing along a face still drags it.
    static constexpr core::f32 kSkinFriction{ 0.04f };

    // Gusts are a travelling sine: angular rate ( rad/s ) and spatial rates ( rad/m ) on X and Z.
    static constexpr core::f32 kGustRate{ 1.7f };
    static constexpr core::f32 kGustSpatialX{ 0.4f };
    static constexpr core::f32 kGustSpatialZ{ 0.6f };

    class SoftBodyPickFilter final : public JPH::BodyFilter {
    public:
        MKT_NODISCARD auto ShouldCollideLocked( const JPH::Body &body ) const -> bool override {
            return !body.IsSensor();
        }
    };

    JoltSoftBodySimulation::ClothWindListener::ClothWindListener( JoltSoftBodySimulation &simulation, const core::u64 body )
        : mSimulation{ simulation }, mBody{ body } {
    }

    // Runs before every internal step, so wind is spread over the step instead of applied as
    // one large kick per frame.
    auto JoltSoftBodySimulation::ClothWindListener::OnStep( const JPH::PhysicsStepListenerContext &context ) -> void {
        mSimulation.ApplyClothAerodynamics( mBody, context.mDeltaTime );
    }

    JoltSoftBodySimulation::JoltSoftBodySimulation( JoltPhysicsWorld &world )
        : mWorld{ world } {
    }

    JoltSoftBodySimulation::~JoltSoftBodySimulation() {
        while ( !mBodies.empty() ) {
            DestroySoftBody( PhysicsActorID{ mBodies.begin()->first } );
        }
    }

    auto JoltSoftBodySimulation::CreateSoftBody( const PhysicsSoftBodyDescription &description, eastl::string &error ) -> PhysicsActorID {
        MKT_BEGIN_PROFILER();
        error.clear();

        if ( description.mParticles.empty() || description.mParticles.size() != description.mInverseMasses.size() || description.mTriangles.size() % 3 != 0 ) {
            error = "Soft-body particles or triangles are malformed.";
            return {};
        }

        SoftBodyRecord record{};
        record.mCloth = description.mCloth;
        record.mSettings = new JPH::SoftBodySharedSettings{};
        auto &settings{ *record.mSettings };

        for ( core::usize index{}; index < description.mParticles.size(); ++index ) {
            const auto &point{ description.mParticles[index] };
            settings.mVertices.emplace_back( JPH::Float3{ point.x, point.y, point.z }, JPH::Float3{ 0, 0, 0 }, description.mInverseMasses[index] );
        }

        for ( core::usize index{}; index < description.mTriangles.size(); index += 3 ) {
            const JPH::SoftBodySharedSettings::Face face{ description.mTriangles[index], description.mTriangles[index + 1], description.mTriangles[index + 2] };

            if ( face.mVertex[0] >= settings.mVertices.size() || face.mVertex[1] >= settings.mVertices.size() || face.mVertex[2] >= settings.mVertices.size() ) {
                error = "Soft-body triangle references a missing particle.";
                return {};
            }

            if ( !face.IsDegenerate() ) {
                settings.AddFace( face );
            }
        }

        if ( settings.mFaces.empty() ) {
            error = "Soft body has no nondegenerate triangles.";
            return {};
        }

        // Jolt Samples/Utils/SoftBodyCreator.cpp: build edge and bend constraints, then optimize.
        // Distance bending is robust for light, densely tessellated fabric; closed soft bodies
        // keep their angle constraints.
        // https://github.com/jrouwe/JoltPhysics/blob/master/Samples/Utils/SoftBodyCreator.cpp
        JPH::SoftBodySharedSettings::VertexAttributes attributes{};
        attributes.mCompliance = attributes.mShearCompliance = description.mEdgeCompliance;
        attributes.mBendCompliance = description.mBendCompliance;

        // Long-range attachments tie every particle of pinned cloth to its nearest pin by the
        // distance along the fabric, so a hanging flag can't stretch past its length however few
        // iterations it gets. Cloth without pins gets none.
        if ( description.mCloth ) {
            attributes.mLRAType = JPH::SoftBodySharedSettings::ELRAType::GeodesicDistance;
        }
        settings.CreateConstraints( &attributes, 1, description.mCloth ? JPH::SoftBodySharedSettings::EBendType::Distance : JPH::SoftBodySharedSettings::EBendType::Dihedral );
        settings.Optimize();

        JPH::SoftBodyCreationSettings bodySettings{ &settings, ToJolt( description.mPose.mPosition ), ToJolt( description.mPose.mRotation ), ToObjectLayer( CollisionLayer::eMoving, description.mLayer ) };
        bodySettings.mPressure = description.mPressure;
        bodySettings.mGravityFactor = description.mGravityFactor;
        bodySettings.mLinearDamping = description.mLinearDamping;
        bodySettings.mMakeRotationIdentity = false;
        bodySettings.mUpdatePosition = description.mUpdatePosition;
        bodySettings.mUserData = description.mUserData;
        bodySettings.mFacesDoubleSided = description.mCloth;
        bodySettings.mNumIterations = description.mSolverIterations;

        if ( description.mCloth ) {
            bodySettings.mVertexRadius = kClothParticleRadius;
        }

        auto &bodyInterface{ mWorld.GetBodyInterface() };
        record.mBody = bodyInterface.CreateSoftBody( bodySettings );

        if ( !record.mBody ) {
            error = "Soft-body capacity exceeded.";
            return {};
        }

        bodyInterface.AddBody( record.mBody->GetID(), JPH::EActivation::Activate );

        const auto id{ JoltPhysicsWorld::ToActorID( record.mBody->GetID() ) };

        if ( record.mCloth ) {
            record.mListener = eastl::make_unique<ClothWindListener>( *this, id.mValue );
            mWorld.GetSystem().AddStepListener( record.mListener.get() );
        }

        mBodies.emplace( id.mValue, eastl::move( record ) );

        return id;
    }

    auto JoltSoftBodySimulation::DestroySoftBody( const PhysicsActorID body ) -> void {
        const auto found{ mBodies.find( body.mValue ) };

        if ( found == mBodies.end() ) {
            return;
        }

        if ( auto *native{ found->second.mBody } ) {
            if ( mGrab.mBody == native->GetID() ) {
                mGrab = {};
            }

            if ( found->second.mListener ) {
                mWorld.GetSystem().RemoveStepListener( found->second.mListener.get() );
            }

            mWorld.GetBodyInterface().RemoveBody( native->GetID() );
            mWorld.GetBodyInterface().DestroyBody( native->GetID() );
        }

        mBodies.erase( found );
    }

    auto JoltSoftBodySimulation::SetSoftBodyPose( const PhysicsActorID body, const PhysicsPose &pose ) -> void {
        if ( mBodies.contains( body.mValue ) ) {
            mWorld.GetBodyInterface().SetPositionAndRotation( JoltPhysicsWorld::ToBodyID( body ), ToJolt( pose.mPosition ), ToJolt( pose.mRotation ), JPH::EActivation::Activate );
        }
    }

    auto JoltSoftBodySimulation::ReadSoftBody( const PhysicsActorID body, PhysicsSoftBodyState &state ) const -> bool {
        const auto found{ mBodies.find( body.mValue ) };

        if ( found == mBodies.end() || !found->second.mBody ) {
            return false;
        }

        const auto &native{ *found->second.mBody };
        const auto &motion{ static_cast<const JPH::SoftBodyMotionProperties &>( *native.GetMotionProperties() ) };
        const auto centerOfMass{ native.GetCenterOfMassTransform() };

        state.mPose = ToPose( native.GetPosition(), native.GetRotation() );
        state.mCenterOfMass = ToPose( centerOfMass.GetTranslation(), centerOfMass.GetQuaternion() );
        state.mParticles.resize( motion.GetVertices().size() );
        state.mInverseMasses.resize( motion.GetVertices().size() );

        for ( core::usize index{}; index < motion.GetVertices().size(); ++index ) {
            const auto &vertex{ motion.GetVertex( static_cast<JPH::uint>( index ) ) };
            state.mParticles[index] = ToFloat3( vertex.mPosition );
            state.mInverseMasses[index] = vertex.mInvMass;
        }

        return true;
    }

    auto JoltSoftBodySimulation::SetClothWind( const PhysicsActorID body, const PhysicsClothWind &wind ) -> void {
        if ( const auto found{ mBodies.find( body.mValue ) }; found != mBodies.end() ) {
            found->second.mWind = wind;
        }
    }

    auto JoltSoftBodySimulation::SetWindField( const scene::WindField &field, const core::double3 &origin ) -> void {
        mField = field;
        mOrigin = origin;
    }

    auto JoltSoftBodySimulation::Pick( const PhysicsRay &ray ) const -> PhysicsSoftBodyHit {
        const JPH::RRayCast query{ ToJolt( ray.mOrigin ), ToJolt( ray.mDirection ) };
        const auto &system{ mWorld.GetSystem() };
        JPH::RayCastResult hit{};

        if ( !system.GetNarrowPhaseQuery().CastRay( query, hit, {}, {}, SoftBodyPickFilter{} ) ) {
            return {};
        }

        const JPH::BodyLockRead lock{ system.GetBodyLockInterface(), hit.mBodyID };

        if ( !lock.Succeeded() || !lock.GetBody().IsSoftBody() ) {
            return {};
        }

        const auto &body{ lock.GetBody() };
        const auto &motion{ static_cast<const JPH::SoftBodyMotionProperties &>( *body.GetMotionProperties() ) };
        const auto &shape{ static_cast<const JPH::SoftBodyShape &>( *body.GetShape() ) };
        const auto &face{ motion.GetSettings()->mFaces[shape.GetFaceIndex( hit.mSubShapeID2 )] };
        const JPH::Vec3 localHit{ body.GetInverseCenterOfMassTransform() * query.GetPointOnRay( hit.mFraction ) };

        // Restrict the grab to the hit triangle so overlapping cloth layers stay distinct.
        auto nearest{ face.mVertex[0] };
        auto distance{ ( motion.GetVertex( nearest ).mPosition - localHit ).LengthSq() };

        for ( const auto index: face.mVertex ) {
            const auto candidate{ ( motion.GetVertex( index ).mPosition - localHit ).LengthSq() };

            if ( candidate < distance ) {
                nearest = index;
                distance = candidate;
            }
        }

        return PhysicsSoftBodyHit{
            .mActor = JoltPhysicsWorld::ToActorID( body.GetID() ),
            .mUserData = body.GetUserData(),
            .mParticle = nearest,
            .mPosition = ToDouble3( body.GetCenterOfMassTransform() * motion.GetVertex( nearest ).mPosition ),
            .mHit = true,
        };
    }

    // Adapted from Jolt's interactive soft-body grab. Save and restore the original pin state.
    // https://github.com/jrouwe/JoltPhysics/blob/v5.6.0/Samples/SamplesApp.cpp#L1864-L1978
    auto JoltSoftBodySimulation::BeginGrab( const PhysicsSoftBodyHit &hit ) -> bool {
        if ( IsGrabActive() || !hit.mHit || !mBodies.contains( hit.mActor.mValue ) ) {
            return false;
        }

        const JPH::BodyLockWrite lock{ mWorld.GetSystem().GetBodyLockInterface(), JoltPhysicsWorld::ToBodyID( hit.mActor ) };

        if ( !lock.Succeeded() ) {
            return false;
        }

        auto &body{ lock.GetBody() };
        auto &motion{ static_cast<JPH::SoftBodyMotionProperties &>( *body.GetMotionProperties() ) };

        if ( hit.mParticle >= motion.GetVertices().size() ) {
            return false;
        }

        auto &vertex{ motion.GetVertex( hit.mParticle ) };
        mGrab = Grab{ .mBody = body.GetID(), .mParticle = hit.mParticle, .mInverseMass = vertex.mInvMass, .mTarget = hit.mPosition };
        vertex.mInvMass = 0.0f;

        return true;
    }

    auto JoltSoftBodySimulation::SetGrabTarget( const core::double3 &target ) -> void {
        mGrab.mTarget = target;
    }

    auto JoltSoftBodySimulation::EndGrab() -> void {
        if ( !IsGrabActive() ) {
            return;
        }

        const JPH::BodyLockWrite lock{ mWorld.GetSystem().GetBodyLockInterface(), mGrab.mBody };

        if ( lock.Succeeded() ) {
            auto &motion{ static_cast<JPH::SoftBodyMotionProperties &>( *lock.GetBody().GetMotionProperties() ) };
            auto &vertex{ motion.GetVertex( mGrab.mParticle ) };
            vertex.mInvMass = mGrab.mInverseMass;

            if ( vertex.mInvMass == 0.0f ) {
                vertex.mVelocity = JPH::Vec3::sZero();
            }
        }

        mGrab = {};
    }

    auto JoltSoftBodySimulation::IsGrabActive() const -> bool {
        return !mGrab.mBody.IsInvalid();
    }

    auto JoltSoftBodySimulation::PrepareStep( const core::f32 step ) -> void {
        if ( IsGrabActive() ) {
            const auto id{ mGrab.mBody };
            bool moved{};

            {
                const JPH::BodyLockWrite lock{ mWorld.GetSystem().GetBodyLockInterface(), id };

                if ( lock.Succeeded() ) {
                    auto &body{ lock.GetBody() };
                    auto &motion{ static_cast<JPH::SoftBodyMotionProperties &>( *body.GetMotionProperties() ) };
                    auto &vertex{ motion.GetVertex( mGrab.mParticle ) };

                    // Advance through the solver so connected particles react during the step.
                    const JPH::Vec3 localTarget{ body.GetInverseCenterOfMassTransform() * ToJolt( mGrab.mTarget ) };
                    vertex.mVelocity = ( localTarget - vertex.mPosition ) / step;
                    moved = true;
                }
            }

            if ( moved ) {
                mWorld.GetBodyInterface().ActivateBody( id );
            }
            else {
                mGrab = {};
            }
        }

        for ( auto &[id, record]: mBodies ) {
            if ( !record.mCloth || !record.mBody ) {
                continue;
            }

            // The field is relative to the world's origin, like the scene's matrices.
            const auto bounds{ record.mBody->GetWorldSpaceBounds() };
            const core::float3 boundsMin{ core::double3{ ToFloat3( bounds.mMin ) } - mOrigin };
            const core::float3 boundsMax{ core::double3{ ToFloat3( bounds.mMax ) } - mOrigin };

            record.mSubStep = 0;
            record.mInWind = mField.Reaches( boundsMin, boundsMax );

            // Cloth in moving air stays awake; cloth the wind can't reach may settle and sleep.
            if ( record.mWind.mEnabled && ( record.mInWind || glm::length2( record.mWind.mVelocity ) > 0.0f ) ) {
                mWorld.GetBodyInterface().ActivateBody( record.mBody->GetID() );
            }
        }
    }

    /** Air drag and lift per cloth face, fed into particle velocities before Jolt solves
     * stretch, bend and contacts ( never by overwriting solved positions ). Per face, with
     * relative air velocity v, its normal speed v_n and area A:
     *   pressure q = ½ ρ A
     *   drag = c_d ( n v_n |v_n| + k_skin v |v| ),  lift = c_l v_n ( ( v × n ) × v ) / |v|
     * shared equally by the face's three particles. Two-sided pressure is invariant to the
     * triangle's winding. The resistance term makes the velocity update semi-implicit, so a
     * hitch or a very light particle cannot reverse its velocity. The field is sampled at time;
     * a null field ( it doesn't reach the cloth ) leaves only the cloth's own wind and still air.
     */
    static auto ApplyClothWind( JPH::SoftBodyMotionProperties &motion, eastl::vector<core::float4> &forces, const scene::WindField *field,
        const core::f32 time, const core::float4x4 &localToWorld, const PhysicsClothWind &wind, const core::f32 dt ) -> void {
        auto &vertices{ motion.GetVertices() };
        forces.assign( vertices.size(), core::float4{ 0 } );

        const auto worldToLocal{ glm::inverse( glm::mat3{ localToWorld } ) };
        const auto drag{ glm::clamp( wind.mDrag, 0.0f, kMaxAerodynamicCoefficient ) };
        const auto lift{ glm::clamp( wind.mLift, 0.0f, kMaxAerodynamicCoefficient ) };
        const auto gust{ glm::clamp( wind.mGust, 0.0f, 1.0f ) };

        const auto point{ []( JPH::Vec3Arg value ) {
            return core::float3{ value.GetX(), value.GetY(), value.GetZ() };
        } };

        for ( const auto &face: motion.GetFaces() ) {
            const auto &a{ vertices[face.mVertex[0]] };
            const auto &b{ vertices[face.mVertex[1]] };
            const auto &c{ vertices[face.mVertex[2]] };

            const auto cross{ glm::cross( point( b.mPosition - a.mPosition ), point( c.mPosition - a.mPosition ) ) };
            const float twiceArea{ glm::length( cross ) };

            if ( twiceArea < 1e-8f ) {
                continue;
            }

            const auto normal{ cross / twiceArea };
            const auto localCenter{ point( ( a.mPosition + b.mPosition + c.mPosition ) / 3.0f ) };
            const core::float3 worldCenter{ localToWorld * core::float4{ localCenter, 1.0f } };
            const float localGust{ 1.0f + gust * std::sin( time * kGustRate + worldCenter.x * kGustSpatialX + worldCenter.z * kGustSpatialZ ) };
            const core::float3 fieldWind{ field ? field->Sample( worldCenter, time ) : core::float3{} };
            const auto air{ worldToLocal * ( fieldWind + wind.mVelocity * localGust ) };
            const auto relative{ air - point( ( a.mVelocity + b.mVelocity + c.mVelocity ) / 3.0f ) };
            const float speed{ glm::length( relative ) };

            if ( speed < 1e-5f || !std::isfinite( speed ) ) {
                continue;
            }

            const float normalSpeed{ glm::dot( relative, normal ) };
            const float pressure{ .5f * kAirDensity * twiceArea * .5f };
            const auto dragForce{ drag * ( normal * normalSpeed * glm::abs( normalSpeed ) + relative * speed * kSkinFriction ) };
            const auto liftForce{ lift * normalSpeed * glm::cross( glm::cross( relative, normal ), relative ) / speed };
            const auto force{ pressure * ( dragForce + liftForce ) / 3.0f };
            const float resistance{ pressure * ( drag * ( glm::abs( normalSpeed ) + speed * kSkinFriction ) + lift * glm::abs( normalSpeed ) ) / 3.0f };

            for ( const auto index: face.mVertex ) {
                forces[index] += core::float4{ force, resistance };
            }
        }

        for ( core::usize index{}; index < vertices.size(); ++index ) {
            auto &vertex{ vertices[index] };

            // Pinned particles remain untouched.
            if ( vertex.mInvMass == 0.0f ) {
                continue;
            }

            const auto &force{ forces[index] };
            const float factor{ dt * vertex.mInvMass / ( 1.0f + dt * vertex.mInvMass * force.w ) };
            vertex.mVelocity += JPH::Vec3{ force.x, force.y, force.z } * factor;
        }
    }

    auto JoltSoftBodySimulation::ApplyClothAerodynamics( const core::u64 body, const core::f32 dt ) -> void {
        MKT_BEGIN_PROFILER();

        // Jolt holds every body mutex during its step-listener callbacks, which run in parallel,
        // one per cloth. This cloth's particles and record are exclusively ours here; taking
        // another lock deadlocks, and the map and the field are only read.
        // https://github.com/jrouwe/JoltPhysics/blob/master/Jolt/Physics/PhysicsStepListener.h
        const auto found{ mBodies.find( body ) };

        if ( found == mBodies.end() ) {
            return;
        }

        auto &record{ found->second };

        if ( !record.mBody || !record.mBody->IsActive() || !record.mWind.mEnabled ) {
            return;
        }

        auto &native{ *record.mBody };
        auto &motion{ *static_cast<JPH::SoftBodyMotionProperties *>( native.GetMotionProperties() ) };

        // The field is sampled relative to the world's origin, like the scene's matrices.
        const auto transform{ native.GetCenterOfMassTransform() };
        core::float4x4 localToWorld{ 1.0f };

        for ( core::i32 column{}; column < 3; ++column ) {
            localToWorld[column] = core::float4{ ToFloat3( transform.GetColumn3( column ) ), 0.0f };
        }

        localToWorld[3] = core::float4{ core::float3{ ToDouble3( transform.GetTranslation() ) - mOrigin }, 1.0f };

        // The field holds the time of this fixed step's start; each internal step samples it later.
        const auto time{ mField.GetTime() + static_cast<core::f32>( record.mSubStep ) * dt };
        ++record.mSubStep;

        ApplyClothWind( motion, record.mForces, record.mInWind ? &mField : nullptr, time, localToWorld, record.mWind, dt );
    }
}// namespace mikoto::physics::jolt
