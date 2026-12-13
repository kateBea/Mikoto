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

#include <Physics/PhysicsWorldInternal.hh>

namespace mikoto::physics {

    using namespace mikoto::core;
    using namespace mikoto::scene;

    auto PhysicsWorld::SynchronizeRagdolls() -> void {
        auto &registry{ mScene->GetRegistry() };
        eastl::vector<entt::entity> removed{};

        for ( const auto &[entity, state]: mRagdolls ) {
            if ( !registry.valid( entity ) || !registry.all_of<scene::RagdollComponent>( entity ) || !registry.get<scene::RagdollComponent>( entity ).IsEnabled() || registry.get<scene::RagdollComponent>( entity ).GetRevision() != state.mRevision ) {
                removed.push_back( entity );
            }
        }

        for ( auto entity: removed ) {
            if ( auto *animator{ mScene->GetAnimation().Find( mRagdolls.at( entity ).mAnimatorID ) } ) {
                animator->EvaluatePose();
            }

            mRagdolls.erase( entity );
        }

        for ( auto [entity, component, transform]: registry.view<scene::RagdollComponent, scene::TransformComponent>().each() ) {
            if ( !component.IsEnabled() || mRagdolls.contains( entity ) ) {
                continue;
            }

            RagdollState state{};
            state.mRevision = component.GetRevision();

            try {
                if ( auto *owner{ registry.try_get<scene::AnimatorComponent>( entity ) } ) {
                    state.mAnimatorID = owner->GetAnimatorID();
                }

                auto *animator{ mScene->GetAnimation().Find( state.mAnimatorID ) };

                if ( !component.GetSkeleton().GetPath().IsEmpty() ) {
                    state.mSkeleton = asset::AssetRegistryService::Get()->LoadNow<asset::Skeleton>( component.GetSkeleton().GetPath() );
                    const auto skeleton{ state.mSkeleton.GetIfReady() };

                    if ( !skeleton || !animator || skeleton->GetResource() != animator->GetModel()->GetSkeleton() ) {
                        MKT_THROW_RUNTIME_ERROR( "Ragdoll skeleton must match its owner's animator rig." );
                    }
                }

                if ( animator ) {
                    animator->CopyAnimationPose( state.mAnimationPose );
                }

                for ( const auto &bone: component.GetBoneMappings() ) {
                    auto *body{ FindEntityBody( bone.mBodyEntityID ) };

                    if ( !body || !bone.mBodyEntityID || !body->IsDynamic() ) {
                        MKT_THROW_RUNTIME_ERROR( "Ragdoll bone needs an authored dynamic body." );
                    }

                    if ( bone.mJointEntityID ) {
                        auto *joint{ mScene->FindByID( bone.mJointEntityID ) };

                        if ( !joint || !mJoints.contains( joint->Get() ) || !mJoints.at( joint->Get() ).mConstraint ) {
                            MKT_THROW_RUNTIME_ERROR( "Ragdoll bone references a missing joint." );
                        }
                    }

                    if ( animator ) {
                        const auto index{ animator->FindJoint( bone.mBoneName ) };

                        if ( index < 0 || static_cast<core::usize>( index ) >= state.mAnimationPose.size() ) {
                            MKT_THROW_RUNTIME_ERROR( "Ragdoll mapping references a missing skeleton bone." );
                        }

                        state.mBindings.push_back( { bone.mBodyEntityID, index,
                            glm::inverse( ToRelativeMatrix( body->GetWorldTransform() ) ) * transform.GetWorldTransform() * state.mAnimationPose[index] } );
                    }
                }

                state.mPhysicsPose.resize( state.mAnimationPose.size() );
            } catch ( const std::exception &error ) {
                state.mError = error.what();
                MKT_CORE_LOGGER_WARN( "Ragdoll binding disabled: {}", error.what() );
            }

            mRagdolls.emplace( entity, eastl::move( state ) );
        }
    }

    auto PhysicsWorld::UpdateRagdollPoses( const core::f32 blend ) -> void {
        auto &registry{ mScene->GetRegistry() };

        // A bone body's world transform between the last two steps ( rotation and translation, as Jolt's ).
        const auto blendedBody{ [&]( core::u64 guid ) -> eastl::optional<core::float4x4> {
            const auto *entity{ guid ? mScene->FindByID( guid ) : nullptr };
            const auto found{ entity ? mEntityBodies.find( entity->Get() ) : mEntityBodies.end() };

            if ( found == mEntityBodies.end() || found->second.mBodyID.IsInvalid() ) {
                return {};
            }

            const auto &body{ found->second };

            // Relative to the world's origin, like the entity matrices it is combined with.
            const auto position{ glm::mix( body.mPreviousPose.mPosition, body.mSimulatedPose.mPosition, core::f64{ blend } ) };

            return glm::translate( core::float4x4{ 1 }, core::float3{ position - mScene->GetOrigin() } ) *
                   glm::mat4_cast( glm::slerp( body.mPreviousPose.mRotation, body.mSimulatedPose.mRotation, blend ) );
        } };

        for ( auto &[entity, state]: mRagdolls ) {
            auto *animator{ mScene->GetAnimation().Find( state.mAnimatorID ) };

            if ( !animator || !state.mError.empty() ) {
                continue;
            }

            const auto &component{ registry.get<scene::RagdollComponent>( entity ) };
            animator->CopyAnimationPose( state.mAnimationPose );
            state.mPhysicsPose = state.mAnimationPose;
            const auto inverse{ glm::inverse( registry.get<scene::TransformComponent>( entity ).GetWorldTransform() ) };

            // Jolt Ragdoll::GetPose exposes body world transforms. Here the ECS already owns
            // those bodies/constraints, so map them to skinning bones without creating duplicate bodies.
            for ( const auto &binding: state.mBindings ) {
                if ( const auto body{ blendedBody( binding.mEntityID ) } ) {
                    state.mPhysicsPose[binding.mJoint] = inverse * *body * binding.mBodyToJoint;
                }
            }

            const auto parents{ animator->GetModel()->GetSkeleton()->GetOzzSkeleton()->joint_parents() };

            for ( core::usize i{}; i < state.mPhysicsPose.size(); ++i ) {
                const bool mapped{ eastl::any_of( state.mBindings.begin(), state.mBindings.end(), [&]( const auto &binding ) {
                    return binding.mJoint == i;
                } ) };

                if ( !mapped && parents[i] >= 0 ) {
                    state.mPhysicsPose[i] = state.mPhysicsPose[parents[i]] * glm::inverse( state.mAnimationPose[parents[i]] ) * state.mAnimationPose[i];
                }
            }

            animator->PublishPhysicsPose( state.mPhysicsPose, component.GetSimulationBlend() );
        }
    }
}// namespace mikoto::physics
