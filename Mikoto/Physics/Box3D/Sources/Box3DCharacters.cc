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

#include <Physics/Box3D/Box3DCharacters.hh>

#if defined( MIKOTO_ENABLE_BOX3D )

#include <EASTL/algorithm.h>
#include <EASTL/numeric_limits.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <Core/Profiler.hh>

#include <Physics/Box3D/Box3DPhysicsWorld.hh>
#include <Physics/Box3D/Box3DUtility.hh>

namespace mikoto::physics {

    using namespace mikoto::core;

    // A character keeps this far from what surrounds it, in metres, and stands on what is this close.
    static constexpr f32 kSkin{ 0.02f };
    static constexpr f32 kGroundReach{ 0.04f };

    // How far it follows ground that drops away under it, in metres; more where it may climb more.
    static constexpr f32 kStickReach{ 0.5f };

    // Box3D's plane solver lets things sink in by its slop; asking for twice that keeps the capsule outside.
    static constexpr f32 kPlaneMargin{ 0.01f };

    // Rising slower than this, in metres per second, still counts as standing.
    static constexpr f32 kStandingSpeed{ 0.1f };

    // Finding a way around corners takes a few tries.
    static constexpr u32 kMostSlides{ 5 };
    static constexpr f32 kSmallestMove2{ 1.0e-8f };

    // The ball that feels for the ground is a little thinner than the capsule, so walls don't count.
    static constexpr f32 kProbeShare{ 0.9f };

    // An edge has no slope of its own; a ray this far behind it, in metres, meets the face it belongs to.
    static constexpr f32 kEdgeInset{ 0.01f };
    static constexpr f32 kEdgeReach{ 0.05f };

    // Rigid characters: friction, how fast they follow the wanted speed per step, and their weight.
    static constexpr f32 kRigidFriction{ 0.5f };
    static constexpr f32 kRigidFollow{ 0.25f };
    static constexpr f32 kMass{ 70.0f };

    static constexpr f32 kRigid{ eastl::numeric_limits<f32>::max() };
    static constexpr float3 kUp{ 0.0f, 1.0f, 0.0f };

    Box3DCharacterSimulation::Box3DCharacterSimulation( Box3DPhysicsWorld &world )
        : mWorld{ world } {
    }

    auto Box3DCharacterSimulation::CreateCharacter( const PhysicsCharacterDescription &description, eastl::string &error ) -> PhysicsCharacterID {
        MKT_BEGIN_PROFILER();
        error.clear();

        const auto &settings{ *description.mSettings };
        const auto radius{ settings.GetRadius() };
        const auto halfHeight{ settings.GetHalfHeight() };

        if ( radius <= 0.0f || halfHeight <= 0.0f || settings.GetMaxSlopeAngle() < 0.0f || settings.GetMaxSlopeAngle() >= glm::half_pi<f32>() ||
             settings.GetMaxStepHeight() < 0.0f || settings.GetMaxStrength() < 0.0f || settings.GetGravityFactor() < 0.0f ) {
            error = "Invalid character capsule or movement settings.";
            return {};
        }

        Character character{
            .mCapsule = {
                .center1 = { 0.0f, radius, 0.0f },
                .center2 = { 0.0f, radius + 2.0f * halfHeight, 0.0f },
                .radius = radius,
            },
            .mUserData = description.mUserData,
            .mLayer = description.mLayer,
            .mPose = description.mPose,
            .mWalkableUp = glm::cos( settings.GetMaxSlopeAngle() ),
        };

        if ( settings.GetControllerType() == scene::CharacterControllerType::eRigidBody ) {
            auto body{ b3DefaultBodyDef() };
            body.type = b3_dynamicBody;
            body.position = ToBox3D( description.mPose.mPosition );
            body.rotation = ToBox3D( glm::normalize( description.mPose.mRotation ) );
            body.gravityScale = settings.GetGravityFactor();
            body.motionLocks = {
                .angularX = true,
                .angularY = true,
                .angularZ = true,
            };
            body.enableSleep = false;
            // Reused contacts would catch it on seams between floors.
            body.enableContactRecycling = false;
            character.mBody = b3CreateBody( mWorld.GetId(), &body );

            auto shape{ b3DefaultShapeDef() };
            shape.baseMaterial.friction = kRigidFriction;
            shape.filter = mWorld.MakeFilter( description.mLayer, Box3DShapeGroup::eCharacter );
            shape.enableSensorEvents = true;
            shape.enableContactEvents = true;
            character.mShape = b3CreateCapsuleShape( character.mBody, &shape, &character.mCapsule );
            SetBox3DMass( character.mBody, kMass );

            mWorld.AddOwner( character.mShape, {
                .mActor = GetActorOf( character.mBody ),
                .mUserData = description.mUserData,
                .mLayer = description.mLayer,
                .mGroup = Box3DShapeGroup::eCharacter,
            } );
        }

        const PhysicsCharacterID id{ mNextID++ };
        mCharacters.emplace( id.mValue, eastl::move( character ) );
        return id;
    }

    auto Box3DCharacterSimulation::DestroyCharacter( const PhysicsCharacterID id ) -> void {
        const auto found{ mCharacters.find( id.mValue ) };

        if ( found == mCharacters.end() ) {
            return;
        }

        const auto &character{ found->second };

        for ( const auto &contact: character.mContacts ) {
            mWorld.GetContactBuffer().RemoveContact( contact.mEntityA, contact.mEntityB, contact.mIsTrigger );
        }

        if ( b3Body_IsValid( character.mBody ) ) {
            mWorld.RetireOwner( character.mShape );
            b3DestroyBody( character.mBody );
        }

        mCharacters.erase( found );
    }

    auto Box3DCharacterSimulation::SetCharacterPose( const PhysicsCharacterID id, const PhysicsPose &pose ) -> void {
        const auto found{ mCharacters.find( id.mValue ) };

        if ( found == mCharacters.end() ) {
            return;
        }

        auto &character{ found->second };
        character.mPose = pose;

        if ( b3Body_IsValid( character.mBody ) ) {
            b3Body_SetTransform( character.mBody, ToBox3D( pose.mPosition ), ToBox3D( glm::normalize( pose.mRotation ) ) );
        }
    }

    auto Box3DCharacterSimulation::SetCharacterRotation( const PhysicsCharacterID id, const quat &rotation ) -> void {
        const auto found{ mCharacters.find( id.mValue ) };

        if ( found == mCharacters.end() ) {
            return;
        }

        auto &character{ found->second };
        character.mPose.mRotation = rotation;

        if ( b3Body_IsValid( character.mBody ) ) {
            b3Body_SetTransform( character.mBody, b3Body_GetPosition( character.mBody ), ToBox3D( glm::normalize( rotation ) ) );
        }
    }

    auto Box3DCharacterSimulation::SetCharacterState( const PhysicsCharacterID id, const PhysicsCharacterState &state ) -> void {
        const auto found{ mCharacters.find( id.mValue ) };

        if ( found == mCharacters.end() ) {
            return;
        }

        auto &character{ found->second };
        SetCharacterPose( id, state.mPose );

        if ( b3Body_IsValid( character.mBody ) ) {
            b3Body_SetLinearVelocity( character.mBody, ToBox3D( state.mVelocity ) );
            return;
        }

        character.mVelocity = state.mVelocity;
        character.mGround = FindGround( character, kGroundReach );
    }

    auto Box3DCharacterSimulation::ReadCharacter( const PhysicsCharacterID id ) const -> PhysicsCharacterState {
        const auto found{ mCharacters.find( id.mValue ) };

        if ( found == mCharacters.end() ) {
            return {};
        }

        const auto &character{ found->second };
        return {
            .mPose = character.mPose,
            .mVelocity = b3Body_IsValid( character.mBody ) ? ToFloat3( b3Body_GetLinearVelocity( character.mBody ) ) : character.mVelocity,
            .mGrounded = character.mGround.mIsWalkable,
        };
    }

    auto Box3DCharacterSimulation::MoveCharacter( const PhysicsCharacterID id, const scene::CharacterControllerComponent &settings, const PhysicsCharacterMove &move, const f32 step ) -> void {
        const auto found{ mCharacters.find( id.mValue ) };

        if ( found == mCharacters.end() || step <= 0.0f ) {
            return;
        }

        auto &character{ found->second };
        character.mLayer = move.mLayer;

        if ( b3Body_IsValid( character.mBody ) ) {
            MoveRigid( character, move );
        }
        else {
            MoveVirtual( character, settings, move, step );
        }
    }

    // ---------------------------------------------------------------- What is around

    auto Box3DCharacterSimulation::MakeFilter( const Character &character ) const -> b3QueryFilter {
        const auto filter{ mWorld.MakeFilter( character.mLayer, Box3DShapeGroup::eCharacter ) };
        return {
            .categoryBits = filter.categoryBits,
            .maskBits = filter.maskBits,
            .id = character.mUserData,
            .name = "character",
        };
    }

    auto Box3DCharacterSimulation::CastCapsule( const Character &character, const float3 &way ) const -> f32 {
        const auto accept{ []( const b3ShapeId shape, void * ) { return !b3Shape_IsSensor( shape ); } };
        return b3World_CastMover( mWorld.GetId(), ToBox3D( character.mPose.mPosition ), &character.mCapsule, ToBox3D( way ), MakeFilter( character ), accept, nullptr );
    }

    auto Box3DCharacterSimulation::Look( const Character &character, const f32 reach ) const -> Surroundings {
        Surroundings found{};

        const auto add{ []( const b3ShapeId shape, const b3PlaneResult *results, const int count, void *context ) {
            auto &surroundings{ *static_cast<Surroundings *>( context ) };

            for ( int index{}; index < count; ++index ) {
                // Triggers are noticed, but stop nobody.
                surroundings.mPlanes.push_back( {
                    .plane = results[index].plane,
                    .pushLimit = b3Shape_IsSensor( shape ) ? 0.0f : kRigid,
                    .clipVelocity = true,
                } );
                surroundings.mShapes.push_back( shape );
                surroundings.mPoints.push_back( ToFloat3( results[index].point ) );
            }

            return true;
        } };

        // Box3D tells of what the capsule reaches; a thicker one sees what it is about to touch.
        auto capsule{ character.mCapsule };
        capsule.radius += reach;
        b3World_CollideMover( mWorld.GetId(), ToBox3D( character.mPose.mPosition ), &capsule, MakeFilter( character ), add, &found );

        // Other virtual characters are no shapes: two upright capsules, side by side or on top of each other.
        for ( const auto &[key, other]: mCharacters ) {
            if ( &other == &character || b3Body_IsValid( other.mBody ) ) {
                continue;
            }

            const float3 between{ other.mPose.mPosition - character.mPose.mPosition };
            const auto lowest{ between.y + other.mCapsule.center1.y };
            const auto highest{ between.y + other.mCapsule.center2.y };
            const auto mine{ glm::clamp( glm::clamp( character.mCapsule.center1.y, lowest, highest ), character.mCapsule.center1.y, character.mCapsule.center2.y ) };
            const auto theirs{ glm::clamp( mine, lowest, highest ) };
            const float3 away{ -between.x, mine - theirs, -between.z };
            const auto distance{ glm::length( away ) };
            const auto together{ capsule.radius + other.mCapsule.radius };

            if ( distance < together && distance > 0.0f ) {
                const auto normal{ away / distance };
                found.mPlanes.push_back( {
                    .plane = {
                        .normal = ToBox3D( normal ),
                        .offset = together - distance,
                    },
                    .pushLimit = kRigid,
                    .clipVelocity = true,
                } );
                found.mShapes.push_back( {} );
                found.mPoints.push_back( float3{ between.x, theirs, between.z } + normal * other.mCapsule.radius );
            }
        }

        for ( auto &plane: found.mPlanes ) {
            found.mGaps.push_back( reach - plane.plane.offset );
            plane.plane.offset -= reach - kPlaneMargin;
        }

        return found;
    }

    auto Box3DCharacterSimulation::FindGround( const Character &character, const f32 reach ) const -> Ground {
        const auto &capsule{ character.mCapsule };
        const auto radius{ capsule.radius * kProbeShare };
        const auto lift{ capsule.radius };
        const auto start{ character.mPose.mPosition + double3{ 0.0, capsule.radius + lift, 0.0 } };
        const auto space{ capsule.radius - radius };

        // The same things that stop the capsule carry it.
        const Box3DQueryFilter filter{
            .mLayers = MakeFilter( character ),
            .mIgnored = character.mBody,
        };

        constexpr b3ShapeProxy kPoint{
            .points = &b3Vec3_zero,
            .count = 1,
        };
        auto ball{ kPoint };
        ball.radius = radius;
        const auto way{ -kUp * ( lift + space + reach ) };
        const auto hit{ mWorld.Cast( start, ball, way, filter ) };

        if ( !hit.mHit ) {
            return {};
        }

        const auto body{ GetBodyOf( hit.mActor ) };
        Ground ground{
            .mBody = body,
            .mNormal = hit.mNormal,
            .mDistance = hit.mFraction * ( lift + space + reach ) - lift - space,
            .mIsHit = true,
            .mIsWalkable = hit.mNormal.y >= character.mWalkableUp,
        };

        // Standing on an edge: what counts is the face behind it.
        if ( !ground.mIsWalkable ) {
            const float3 outward{ hit.mNormal.x, 0.0f, hit.mNormal.z };
            const auto length{ glm::length( outward ) };
            const auto inward{ length > 0.0f ? outward / length * -kEdgeInset : float3{} };
            const auto above{ hit.mPosition + double3{ inward + kUp * kEdgeReach } };
            const auto face{ mWorld.Cast( above, kPoint, -kUp * ( 2.0f * kEdgeReach ), filter ) };

            if ( face.mHit && face.mNormal.y >= character.mWalkableUp ) {
                ground.mNormal = face.mNormal;
                ground.mIsWalkable = true;
            }
        }

        return ground;
    }

    auto Box3DCharacterSimulation::GetGroundVelocity( const Character &character, const Ground &ground ) const -> float3 {
        if ( !ground.mIsHit || !b3Body_IsValid( ground.mBody ) ) {
            return {};
        }

        return ToFloat3( b3Body_GetWorldPointVelocity( ground.mBody, ToBox3D( character.mPose.mPosition ) ) );
    }

    // ---------------------------------------------------------------- Virtual characters

    auto Box3DCharacterSimulation::Slide( Character &character, const float3 &way ) const -> Surroundings {
        const auto target{ character.mPose.mPosition + double3{ way } };
        Surroundings around{};

        for ( u32 slide{}; slide < kMostSlides; ++slide ) {
            around = Look( character, kSkin );

            // Slopes too steep to stand on are walls from the side. They come first, so nothing is pushed up.
            eastl::vector<b3CollisionPlane> walls{};

            for ( const auto &plane: around.mPlanes ) {
                const auto normal{ ToFloat3( plane.plane.normal ) };
                const float3 level{ normal.x, 0.0f, normal.z };
                const auto length{ glm::length( level ) };

                if ( normal.y > 0.0f && normal.y < character.mWalkableUp && glm::dot( way, level ) < 0.0f ) {
                    auto &wall{ walls.emplace_back( plane ) };
                    wall.plane.normal = ToBox3D( level / length );
                    wall.plane.offset /= length;
                }
            }

            around.mPlanes.insert( around.mPlanes.begin(), walls.begin(), walls.end() );

            const float3 wanted{ target - character.mPose.mPosition };
            const auto solved{ b3SolvePlanes( ToBox3D( wanted ), around.mPlanes.data(), static_cast<int>( around.mPlanes.size() ) ) };
            const auto free{ ToFloat3( solved.delta ) };
            const auto moved{ free * CastCapsule( character, free ) };
            character.mPose.mPosition += double3{ moved };

            if ( glm::dot( moved, moved ) < kSmallestMove2 ) {
                break;
            }
        }

        return around;
    }

    auto Box3DCharacterSimulation::ClimbStep( Character &character, const double3 &from, const float3 &way, const f32 height ) const -> void {
        const float3 level{ way.x, 0.0f, way.z };
        const auto wanted{ glm::length( level ) };

        if ( wanted <= 0.0f || height <= 0.0f ) {
            return;
        }

        const auto direction{ level / wanted };
        const auto getAdvance{ [&]( const double3 &position ) { return glm::dot( float3{ position - from }, direction ); } };
        const auto stopped{ character };

        // Nothing in the way.
        if ( getAdvance( stopped.mPose.mPosition ) >= wanted * kProbeShare ) {
            return;
        }

        // Up, along, and down again.
        character.mPose.mPosition = from;
        const auto risen{ height * CastCapsule( character, kUp * height ) };
        character.mPose.mPosition.y += risen;
        Slide( character, level );

        const auto ground{ FindGround( character, risen + kSkin ) };
        const bool isBetter{ ground.mIsWalkable && getAdvance( character.mPose.mPosition ) > getAdvance( stopped.mPose.mPosition ) + kSkin * 0.1f };

        if ( !isBetter ) {
            character = stopped;
            return;
        }

        character.mPose.mPosition.y -= glm::max( ground.mDistance - kSkin * 0.5f, 0.0f );
    }

    auto Box3DCharacterSimulation::MoveVirtual( Character &character, const scene::CharacterControllerComponent &settings, const PhysicsCharacterMove &move, const f32 step ) -> void {
        MKT_BEGIN_PROFILER();

        // The ground may have moved, or be gone, since the last step.
        const auto before{ FindGround( character, kGroundReach ) };
        const auto groundVelocity{ GetGroundVelocity( character, before ) };
        const bool stands{ before.mIsWalkable && character.mVelocity.y - groundVelocity.y < kStandingSpeed };
        const bool jumps{ stands && move.mJump > 0.0f };
        const auto gravity{ mWorld.GetGravity() * settings.GetGravityFactor() };
        float3 wanted{ move.mVelocity.x, 0.0f, move.mVelocity.z };

        // The character's own speed is what the ground gives it, or what is left of it in the air; where
        // it is told to go comes on top.
        if ( stands ) {
            character.mVelocity = groundVelocity;
        }

        if ( jumps ) {
            character.mVelocity.y += move.mJump;
        }
        else if ( stands ) {
            // Along the ground, as fast up and down a slope as on the flat.
            wanted.y = -( wanted.x * before.mNormal.x + wanted.z * before.mNormal.z ) / before.mNormal.y;
        }

        if ( !stands || jumps ) {
            character.mVelocity += gravity * step;
        }

        const auto motion{ character.mVelocity + wanted };
        const auto from{ character.mPose.mPosition };
        const auto way{ motion * step };
        const auto around{ Slide( character, way ) };

        if ( stands && !jumps ) {
            ClimbStep( character, from, way, settings.GetMaxStepHeight() );

            // Down with the ground instead of off it.
            if ( settings.DoesStickToFloor() ) {
                const auto reach{ glm::max( settings.GetMaxStepHeight(), kStickReach ) };

                if ( const auto below{ FindGround( character, reach ) }; below.mIsWalkable && below.mDistance > kSkin ) {
                    character.mPose.mPosition.y -= below.mDistance - kSkin * 0.5f;
                }
            }
        }

        // What it fell against takes its share: a steep slope turns falling into sliding.
        character.mVelocity = ToFloat3( b3ClipVector( ToBox3D( character.mVelocity ), around.mPlanes.data(), static_cast<int>( around.mPlanes.size() ) ) );
        character.mGround = FindGround( character, kGroundReach );

        // At the start of a jump the ground is still near.
        character.mGround.mIsWalkable = character.mGround.mIsWalkable && !jumps;

        Push( character, motion, settings.GetMaxStrength(), gravity, step );
        UpdateContacts( character, motion );
    }

    // What it runs into gets moving, as far as its strength goes, and what it stands on bears its weight.
    auto Box3DCharacterSimulation::Push( const Character &character, const float3 &velocity, const f32 strength, const float3 &gravity, const f32 step ) const -> void {
        const auto around{ Look( character, kSkin ) };

        for ( usize index{}; index < around.mPlanes.size(); ++index ) {
            if ( B3_IS_NULL( around.mShapes[index] ) || b3Shape_IsSensor( around.mShapes[index] ) ) {
                continue;
            }

            const auto body{ b3Shape_GetBody( around.mShapes[index] ) };

            if ( b3Body_GetType( body ) != b3_dynamicBody ) {
                continue;
            }

            const auto normal{ ToFloat3( around.mPlanes[index].plane.normal ) };
            const auto place{ ToBox3D( character.mPose.mPosition + double3{ around.mPoints[index] } ) };
            const auto speed{ glm::dot( ToFloat3( b3Body_GetWorldPointVelocity( body, place ) ) - velocity, normal ) };

            if ( speed > 0.0f && normal.y < character.mWalkableUp ) {
                const auto impulse{ glm::min( speed * b3Body_GetMass( body ), strength * step ) };
                b3Body_ApplyLinearImpulse( body, ToBox3D( -normal * impulse ), place, true );
            }
        }

        if ( const auto body{ character.mGround.mBody }; character.mGround.mIsWalkable && b3Body_IsValid( body ) && b3Body_GetType( body ) == b3_dynamicBody ) {
            b3Body_ApplyForce( body, ToBox3D( gravity * kMass ), ToBox3D( character.mPose.mPosition ), true );
        }
    }

    // It has no body, so its contacts are told from what surrounds it now and what did before.
    auto Box3DCharacterSimulation::UpdateContacts( Character &character, const float3 &velocity ) -> void {
        const auto around{ Look( character, kGroundReach ) };
        eastl::vector<ContactEvent> contacts{};

        const auto isKnown{ []( const eastl::vector<ContactEvent> &known, const ContactEvent &contact ) {
            return eastl::any_of( known.begin(), known.end(), [&]( const ContactEvent &candidate ) {
                return candidate.mEntityB == contact.mEntityB && candidate.mIsTrigger == contact.mIsTrigger;
            } );
        } };

        for ( usize index{}; index < around.mShapes.size(); ++index ) {
            const auto shape{ around.mShapes[index] };
            const auto *owner{ mWorld.FindOwner( shape ) };

            if ( !owner || owner->mUserData == 0 ) {
                continue;
            }

            const bool isTrigger{ b3Shape_IsSensor( shape ) };

            if ( isTrigger && around.mGaps[index] > 0.0f ) {
                continue;
            }

            const auto point{ character.mPose.mPosition + double3{ around.mPoints[index] } };
            const ContactEvent contact{
                .mEntityA = character.mUserData,
                .mEntityB = owner->mUserData,
                .mIsTrigger = isTrigger,
                .mPoint = point,
                .mNormal = -ToFloat3( around.mPlanes[index].plane.normal ),
                .mRelativeVelocity = ToFloat3( b3Body_GetWorldPointVelocity( b3Shape_GetBody( shape ), ToBox3D( point ) ) ) - velocity,
            };

            if ( !isKnown( contacts, contact ) ) {
                contacts.push_back( contact );
            }
        }

        auto &buffer{ mWorld.GetContactBuffer() };

        for ( const auto &contact: contacts ) {
            if ( isKnown( character.mContacts, contact ) ) {
                buffer.UpdateContact( contact.mEntityA, contact.mEntityB, contact.mIsTrigger, contact );
            }
            else {
                buffer.AddContact( contact.mEntityA, contact.mEntityB, contact.mIsTrigger, contact );
            }
        }

        for ( const auto &contact: character.mContacts ) {
            if ( !isKnown( contacts, contact ) ) {
                buffer.RemoveContact( contact.mEntityA, contact.mEntityB, contact.mIsTrigger );
            }
        }

        character.mContacts = eastl::move( contacts );
    }

    // ---------------------------------------------------------------- Rigid characters

    auto Box3DCharacterSimulation::MoveRigid( Character &character, const PhysicsCharacterMove &move ) -> void {
        mWorld.SetOwnerLayer( character.mShape, move.mLayer );

        const auto &ground{ character.mGround };
        const auto current{ ToFloat3( b3Body_GetLinearVelocity( character.mBody ) ) };
        const auto carried{ GetGroundVelocity( character, ground ) };
        float3 wanted{ move.mVelocity.x + carried.x, 0.0f, move.mVelocity.z + carried.z };

        // Not up a slope it can't stand on.
        if ( ground.mIsHit && !ground.mIsWalkable ) {
            const float3 level{ ground.mNormal.x, 0.0f, ground.mNormal.z };
            const auto length2{ glm::dot( level, level ) };
            const auto into{ glm::dot( wanted, level ) };

            if ( into < 0.0f && length2 > 0.0f ) {
                wanted -= level * ( into / length2 );
            }
        }

        wanted.y = current.y;
        auto velocity{ glm::mix( current, wanted, kRigidFollow ) };

        if ( ground.mIsWalkable ) {
            velocity.y += move.mJump;
        }

        b3Body_SetLinearVelocity( character.mBody, ToBox3D( velocity ) );
    }

    auto Box3DCharacterSimulation::FinishStep() -> void {
        for ( auto &[id, character]: mCharacters ) {
            if ( b3Body_IsValid( character.mBody ) ) {
                character.mPose = ToPose( b3Body_GetTransform( character.mBody ) );
                character.mGround = FindGround( character, kGroundReach );
            }
        }
    }
}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX3D
