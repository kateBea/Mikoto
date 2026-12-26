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

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Core/Profiler.hh>

#include <Multiplayer/ActorBinding.hh>
#include <Multiplayer/HitHistory.hh>

#include <Physics/PhysicsSceneBridge.hh>
#include <Physics/PhysicsWorld.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::multiplayer {

    using namespace mikoto::core;

    /** Two thirds of a second at 60 steps per second; no shot goes back that far. */
    static constexpr usize kMostMoments{ 40 };

    /** A body that has moved less, in metres, can stay where it is. */
    static constexpr f64 kSamePlace{ 0.01 };

    HitHistory::HitHistory( scene::World &world )
        : mWorld{ world } {
    }

    auto HitHistory::Reset() -> void {
        mMoments.clear();
    }

    auto HitHistory::Record( const Tick tick ) -> void {
        Moment moment{ .mTick = tick };

        for ( auto [entity, network, tag]: mWorld.GetRegistry().view<scene::NetworkActorComponent, scene::TagComponent>().each() ) {
            const bool moves{ mWorld.GetRegistry().any_of<scene::CharacterControllerComponent, scene::RigidBodyComponent>( entity ) };

            if ( auto *actor{ moves && network.mSendsMovement && tag.IsActive() ? mWorld.FindByHandle( entity ) : nullptr } ) {
                moment.mPlaces.push_back( { .mActor = tag.GetGuid(), .mMovement = CaptureMovement( mWorld, *actor ) } );
            }
        }

        mMoments.push_back( eastl::move( moment ) );

        while ( mMoments.size() > kMostMoments ) {
            mMoments.pop_front();
        }
    }

    auto HitHistory::FindMovement( const u64 actor, const f64 tick ) const -> eastl::optional<Movement> {
        const auto find{ [&]( const Moment &moment ) -> const Movement * {
            const auto found{ eastl::find_if( moment.mPlaces.begin(), moment.mPlaces.end(), [&]( const Place &place ) { return place.mActor == actor; } ) };
            return found != moment.mPlaces.end() ? &found->mMovement : nullptr;
        } };

        const auto after{ eastl::find_if( mMoments.begin(), mMoments.end(), [&]( const Moment &moment ) { return moment.mTick > tick; } ) };

        if ( after == mMoments.end() || after == mMoments.begin() ) {
            return eastl::nullopt;
        }

        const auto &before{ *( after - 1 ) };
        const auto *from{ find( before ) };
        const auto *to{ find( *after ) };

        if ( !from || !to ) {
            return eastl::nullopt;
        }

        const auto share{ ( tick - before.mTick ) / ( after->mTick - before.mTick ) };
        return Movement{
            .mPosition = glm::mix( from->mPosition, to->mPosition, share ),
            .mRotation = glm::slerp( from->mRotation, to->mRotation, static_cast<f32>( share ) ),
        };
    }

    auto HitHistory::Cast( const HitQuery &query ) -> eastl::optional<Hit> {
        MKT_BEGIN_PROFILER();

        auto *physics{ mWorld.GetPhysics() };

        if ( !physics || physics->IsStepping() ) {
            return eastl::nullopt;
        }

        /** A body that is somewhere else for the shot. */
        struct Moved {
            physics::PhysicsActorID mBody{};
            physics::PhysicsPose mPose{};
        };

        eastl::vector<Moved> moved{};
        auto &simulation{ physics->GetWorld() };

        if ( query.mTick ) {
            for ( auto [entity, network, body, tag]: mWorld.GetRegistry().view<scene::NetworkActorComponent, scene::RigidBodyComponent, scene::TagComponent>().each() ) {
                const auto then{ tag.GetGuid() != query.mIgnored ? FindMovement( tag.GetGuid(), *query.mTick ) : eastl::nullopt };
                const auto id{ then ? physics->FindActorBody( tag.GetGuid() ) : physics::PhysicsActorID{} };
                physics::PhysicsActorState state{};

                if ( !id.IsValid() || !simulation.ReadActor( id, state ) || glm::distance( state.mPose.mPosition, then->mPosition ) < kSamePlace ) {
                    continue;
                }

                moved.push_back( { .mBody = id, .mPose = state.mPose } );
                simulation.SetActorPose( id, { .mPosition = then->mPosition, .mRotation = then->mRotation }, physics::PhysicsActivation::eLeaveAsleep );
            }
        }

        auto hit{ CastBodies( query ) };
        const auto character{ CastCharacters( query ) };

        if ( character && ( !hit || character->mFraction < hit->mFraction ) ) {
            hit = character;
        }

        for ( const auto &[body, pose]: moved ) {
            simulation.SetActorPose( body, pose, physics::PhysicsActivation::eLeaveAsleep );
        }

        return hit;
    }

    auto HitHistory::CastBodies( const HitQuery &query ) const -> eastl::optional<Hit> {
        struct Filter {
            scene::World &mWorld;
            const HitQuery &mQuery;
        };

        const Filter filter{ .mWorld = mWorld, .mQuery = query };
        const auto accept{ []( const void *context, const u64 actor ) -> bool {
            const auto &[world, asked]{ *static_cast<const Filter *>( context ) };
            const auto *found{ actor != asked.mIgnored ? world.FindByID( actor ) : nullptr };
            return found && ( asked.mLayers & ( 1u << found->GetComponent<scene::TagComponent>().GetLayer() ) ) != 0;
        } };

        const auto hit{ mWorld.GetPhysics()->GetWorld().CastRay( {
            .mOrigin = query.mOrigin,
            .mDirection = query.mDirection,
        }, {
            .mAccept = accept,
            .mAcceptContext = &filter,
        } ) };

        if ( !hit.mHit ) {
            return eastl::nullopt;
        }

        return Hit{
            .mActor = hit.mUserData,
            .mPosition = hit.mPosition,
            .mNormal = hit.mNormal,
            .mFraction = hit.mFraction,
        };
    }

    /** Where a ray first meets a capsule from @p a to @p b, as a share of it; below 0 for none.
     * https://iquilezles.org/articles/intersectors/
     */
    MKT_NODISCARD static auto CastCapsule( const float3 &origin, const float3 &ray, const float3 &a, const float3 &b, const f32 radius ) -> f32 {
        const auto length{ glm::length( ray ) };
        const auto direction{ ray / length };
        const auto ba{ b - a };
        const auto oa{ origin - a };
        const auto baba{ glm::dot( ba, ba ) };
        const auto bard{ glm::dot( ba, direction ) };
        const auto baoa{ glm::dot( ba, oa ) };
        const auto rdoa{ glm::dot( direction, oa ) };
        const auto oaoa{ glm::dot( oa, oa ) };
        const auto across{ baba - bard * bard };
        const auto half{ baba * rdoa - baoa * bard };
        const auto rest{ baba * oaoa - baoa * baoa - radius * radius * baba };

        // Its side. Along the axis there is only one of the ends to meet.
        if ( across > 1.0e-6f ) {
            const auto root{ half * half - across * rest };

            if ( root < 0.0f ) {
                return -1.0f;
            }

            const auto distance{ ( -half - glm::sqrt( root ) ) / across };
            const auto along{ baoa + distance * bard };

            if ( along > 0.0f && along < baba ) {
                return distance / length;
            }

            const auto fromEnd{ along <= 0.0f ? oa : origin - b };
            const auto toEnd{ glm::dot( direction, fromEnd ) };
            const auto endRoot{ toEnd * toEnd - glm::dot( fromEnd, fromEnd ) + radius * radius };
            return endRoot > 0.0f ? ( -toEnd - glm::sqrt( endRoot ) ) / length : -1.0f;
        }

        const auto fromEnd{ bard > 0.0f ? oa : origin - b };
        const auto toEnd{ glm::dot( direction, fromEnd ) };
        const auto endRoot{ toEnd * toEnd - glm::dot( fromEnd, fromEnd ) + radius * radius };
        return endRoot > 0.0f ? ( -toEnd - glm::sqrt( endRoot ) ) / length : -1.0f;
    }

    auto HitHistory::CastCharacters( const HitQuery &query ) const -> eastl::optional<Hit> {
        eastl::optional<Hit> nearest{};

        for ( auto [entity, controller, tag]: mWorld.GetRegistry().view<scene::CharacterControllerComponent, scene::TagComponent>().each() ) {
            auto *actor{ mWorld.FindByHandle( entity ) };
            const bool isAsked{ ( query.mLayers & ( 1u << tag.GetLayer() ) ) != 0 && tag.GetGuid() != query.mIgnored };

            if ( !actor || !isAsked || !tag.IsActive() || !controller.IsEnabled() ) {
                continue;
            }

            const auto then{ query.mTick ? FindMovement( tag.GetGuid(), *query.mTick ) : eastl::nullopt };
            const auto place{ then ? *then : CaptureMovement( mWorld, *actor ) };

            // From its feet, relative to where the ray starts: floats are exact there.
            const float3 feet{ place.mPosition - query.mOrigin };
            const auto up{ place.mRotation * float3{ 0.0f, 1.0f, 0.0f } };
            const auto radius{ controller.GetRadius() };
            const auto a{ feet + up * radius };
            const auto b{ a + up * ( 2.0f * controller.GetHalfHeight() ) };
            const auto fraction{ CastCapsule( {}, query.mDirection, a, b, radius ) };

            if ( fraction < 0.0f || fraction > 1.0f || ( nearest && fraction >= nearest->mFraction ) ) {
                continue;
            }

            const auto point{ query.mDirection * fraction };
            const auto along{ glm::clamp( glm::dot( point - a, b - a ) / glm::dot( b - a, b - a ), 0.0f, 1.0f ) };
            nearest = {
                .mActor = tag.GetGuid(),
                .mPosition = query.mOrigin + double3{ point },
                .mNormal = glm::normalize( point - glm::mix( a, b, along ) ),
                .mFraction = fraction,
            };
        }

        return nearest;
    }

}// namespace mikoto::multiplayer
