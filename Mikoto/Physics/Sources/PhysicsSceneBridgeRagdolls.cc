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

#include <glm/gtc/constants.hpp>

#include <Animation/Humanoid.hh>

#include <Physics/PhysicsSceneBridgeInternal.hh>

namespace mikoto::physics {

    using namespace mikoto::core;

    static constexpr float3 kUp{ 0.0f, 1.0f, 0.0f };
    static constexpr float3 kUsualFacing{ 0.0f, 0.0f, 1.0f };

    // How fast a part at half strength comes back: its square times this, a second.
    static constexpr f32 kFollowRate{ 60.0f };

    // The ground is looked for this far above and below the hips when a character gets up, in meters.
    static constexpr f32 kGroundAbove{ 0.5f };
    static constexpr f32 kGroundBelow{ 3.0f };

    // The matrix's rotation, whatever it scales by.
    static auto GetRotation( const float4x4 &matrix ) -> quat {
        return glm::normalize( glm::quat_cast( float3x3{
            glm::normalize( float3{ matrix[0] } ), glm::normalize( float3{ matrix[1] } ), glm::normalize( float3{ matrix[2] } ) } ) );
    }

    static auto GetScale( const float4x4 &matrix ) -> float3 {
        return { glm::length( float3{ matrix[0] } ), glm::length( float3{ matrix[1] } ), glm::length( float3{ matrix[2] } ) };
    }

    static auto GetWorldMatrix( const entt::registry &registry, const entt::entity entity ) -> const float4x4 & {
        return registry.get<scene::TransformComponent>( entity ).GetWorldTransform();
    }

    static auto ComputeLevel( const float3 &direction ) -> float3 {
        const float3 level{ direction.x, 0.0f, direction.z };
        const auto length{ glm::length( level ) };
        return length > 0.0f ? level / length : kUsualFacing;
    }

    // ---------------------------------------------------------------- Making one

    auto PhysicsSceneBridge::CreateRagdollState( const entt::entity entity, animation::Animator &animator ) const -> RagdollState {
        const auto &skeleton{ *animator.GetModel()->GetSkeleton() };
        const auto &runtime{ *skeleton.GetOzzSkeleton() };
        const animation::SkeletonPose rest{ runtime, animation::GetRestPose( runtime ) };

        RagdollState state{};
        state.mRig = animator.GetRig()->GetRig();
        state.mScale = GetScale( GetWorldMatrix( mScene.GetRegistry(), entity ) ).y;

        // Parts in the skeleton's order, so each comes after the one it hangs from.
        eastl::vector<const animation::RigBody *> bodies{};

        for ( const auto &body: state.mRig->mBodies ) {
            if ( const auto joint{ skeleton.ResolveJoint( body.mJoint ) }; joint != animation::kInvalidJointID ) {
                const auto place{ eastl::upper_bound( state.mJoints.begin(), state.mJoints.end(), joint ) };
                bodies.insert( bodies.begin() + ( place - state.mJoints.begin() ), &body );
                state.mJoints.insert( place, joint );
            }
        }

        for ( usize index{}; index < bodies.size(); ++index ) {
            const auto &body{ *bodies[index] };
            const auto &joint{ rest.GetModel( state.mJoints[index] ) };
            const auto size{ joint.mScale * state.mScale };
            const auto along{ joint.mRotation * ( body.mEnd - body.mStart ) };
            const auto hinge{ glm::normalize( joint.mRotation * body.mBendAxis ) };
            const auto direction{ glm::length( along ) > 0.0f ? glm::normalize( along ) : glm::normalize( glm::cross( hinge, kUp ) ) };
            // The hinge has to be square to the part.
            const auto square{ glm::normalize( hinge - direction * glm::dot( hinge, direction ) ) };

            PhysicsRagdollPart part{
                .mRest = { .mPosition = double3{ joint.mPosition * state.mScale }, .mRotation = joint.mRotation },
                .mStart = body.mStart * size,
                .mEnd = body.mEnd * size,
                .mRadius = body.mRadius * state.mScale,
                .mMass = body.mMass,
                .mAlong = direction,
                .mMiddle = glm::angleAxis( glm::radians( body.mBend ), square ) * direction,
                .mHinge = square,
                .mSwing = glm::radians( body.mSwing ),
                .mSide = glm::radians( body.mSide ),
                .mTwist = glm::radians( body.mTwist ),
            };

            // It hangs from the nearest part above; what has none hangs from the first.
            for ( usize above{ index }; above-- > 0 && part.mParent < 0; ) {
                if ( skeleton.IsBelow( state.mJoints[index], state.mJoints[above] ) || above == 0 ) {
                    part.mParent = static_cast<i32>( above );
                }
            }

            state.mParts.push_back( part );
        }

        const auto person{ animation::Humanoid::Find( skeleton ) };
        const auto facing{ person ? person->GetFacing( rest ) : kUsualFacing };
        const auto count{ state.mParts.size() };
        state.mFacing = count > 0 ? glm::inverse( state.mParts.front().mRest.mRotation ) * facing : facing;
        state.mStrengths.assign( count, 1.0f );
        state.mRecoveries.assign( count, 0.0f );
        state.mAnimated.resize( count );
        state.mPreviousPoses.resize( count );
        state.mSimulatedPoses.resize( count );

        if ( count == 0 ) {
            state.mError = "The character's rig has no ragdoll. Open the rig and add bodies to its joints.";
        }

        return state;
    }

    auto PhysicsSceneBridge::ReadAnimatedParts( const entt::entity entity, RagdollState &state ) -> void {
        const auto *animator{ mScene.GetAnimation().Find( state.mAnimatorID ) };
        const auto world{ GetWorldMatrix( mScene.GetRegistry(), entity ) };
        eastl::vector<float4x4> pose{};
        animator->CopyAnimationPose( pose );
        state.mLastAnimated = state.mAnimated;

        for ( usize part{}; part < state.mJoints.size(); ++part ) {
            const auto matrix{ world * pose[state.mJoints[part]] };
            state.mAnimated[part] = { .mPosition = ToAbsolute( float3{ matrix[3] } ), .mRotation = GetRotation( matrix ) };
        }
    }

    auto PhysicsSceneBridge::StartRagdoll( const entt::entity entity, RagdollState &state ) -> void {
        const auto &tag{ mScene.GetRegistry().get<scene::TagComponent>( entity ) };
        state.mRagdoll = mRagdollSimulation->CreateRagdoll( {
            .mParts = state.mParts,
            .mUserData = static_cast<u64>( tag.GetGuid() ),
            .mLayer = tag.GetLayer(),
        } );

        if ( !state.mRagdoll.IsValid() ) {
            state.mError = "There is no room in the physics world for another ragdoll.";
            return;
        }

        // It goes on the way the animation moved it.
        mRagdollSimulation->PlaceRagdoll( state.mRagdoll, state.mAnimated, state.mLastAnimated, mScene.GetTime().mDelta );
        state.mPreviousPoses = state.mAnimated;
        state.mSimulatedPoses = state.mAnimated;
        state.mFadeSeconds = 0.0f;
    }

    auto PhysicsSceneBridge::RemoveRagdoll( const entt::entity entity ) -> void {
        const auto found{ mRagdolls.find( entity ) };

        if ( found == mRagdolls.end() ) {
            return;
        }

        if ( found->second.mRagdoll.IsValid() ) {
            mRagdollSimulation->DestroyRagdoll( found->second.mRagdoll );
        }

        if ( auto *animator{ mScene.GetAnimation().Find( found->second.mAnimatorID ) } ) {
            animator->EvaluatePose();
        }

        mRagdolls.erase( found );
    }

    // ---------------------------------------------------------------- Every frame

    auto PhysicsSceneBridge::SynchronizeRagdolls() -> void {
        auto &registry{ mScene.GetRegistry() };
        const auto view{ registry.view<scene::RagdollComponent, scene::AnimatorComponent, scene::TransformComponent, scene::TagComponent>() };

        // Editing shows the animation; the bodies are Play's.
        const auto running{ mScene.IsPlaying() };
        const auto wanted{ running && view.begin() != view.end() && CheckSupported<scene::RagdollComponent>( "RagdollComponent" ) && mRagdollSimulation };

        eastl::vector<entt::entity> removed{};

        for ( const auto &[entity, state]: mRagdolls ) {
            const auto alive{ wanted && registry.valid( entity ) && view.contains( entity ) && view.get<scene::RagdollComponent>( entity ).IsEnabled() &&
                              view.get<scene::TagComponent>( entity ).IsActive() };
            const auto *animator{ alive ? mScene.GetAnimation().Find( state.mAnimatorID ) : nullptr };

            // An edited rig makes a ragdoll of its own.
            if ( !animator || view.get<scene::AnimatorComponent>( entity ).GetAnimatorID() != state.mAnimatorID || !animator->GetRig() ||
                 animator->GetRig()->GetRig() != state.mRig ) {
                removed.push_back( entity );
            }
        }

        for ( const auto entity: removed ) {
            RemoveRagdoll( entity );
        }

        if ( !wanted ) {
            return;
        }

        for ( const auto [entity, component, animated, transform, tag]: view.each() ) {
            auto *animator{ component.IsEnabled() && tag.IsActive() ? mScene.GetAnimation().Find( animated.GetAnimatorID() ) : nullptr };

            if ( !animator || !animator->GetRig() ) {
                continue;
            }

            if ( !mRagdolls.contains( entity ) ) {
                auto made{ CreateRagdollState( entity, *animator ) };
                made.mAnimatorID = animated.GetAnimatorID();
                mRagdolls.emplace( entity, eastl::move( made ) );
                ReadAnimatedParts( entity, mRagdolls.at( entity ) );
            }

            auto &state{ mRagdolls.at( entity ) };

            if ( !state.mError.empty() ) {
                continue;
            }

            ReadAnimatedParts( entity, state );

            for ( const auto &change: component.TakePartStrengths() ) {
                const auto *mask{ state.mRig->FindMask( change.mMask ) };
                const auto weights{ mask ? animation::RigInstance::GetMaskWeights( *animator->GetModel()->GetSkeleton(), *mask ) : eastl::vector<f32>{} };

                for ( usize part{}; part < state.mJoints.size(); ++part ) {
                    // No name means the whole body.
                    const auto weight{ change.mMask.empty() ? 1.0f : mask ? weights[state.mJoints[part]] : 0.0f };

                    if ( weight > 0.0f ) {
                        state.mStrengths[part] = glm::mix( 1.0f, glm::clamp( change.mStrength, 0.0f, 1.0f ), weight );
                        state.mRecoveries[part] = change.mRecovery > 0.0f ? ( 1.0f - state.mStrengths[part] ) / change.mRecovery : 0.0f;
                    }
                }
            }

            if ( const auto seconds{ component.TakeGetUp() } ) {
                StandUp( entity, state, component, *seconds );
            }

            const auto simulated{ component.GetMode() != scene::RagdollMode::eAnimated };

            if ( simulated && !state.mRagdoll.IsValid() ) {
                StartRagdoll( entity, state );
            }
            else if ( !simulated && state.mRagdoll.IsValid() ) {
                // Switched back without getting up: the short way.
                constexpr f32 kUsualFade{ 0.25f };
                mRagdollSimulation->DestroyRagdoll( state.mRagdoll );
                state.mRagdoll = {};
                state.mFade = 0.0f;
                state.mFadeSeconds = kUsualFade;
            }

            const auto pushes{ component.TakePushes() };

            for ( const auto &push: pushes ) {
                if ( state.mRagdoll.IsValid() ) {
                    mRagdollSimulation->PushRagdoll( state.mRagdoll, push.mPoint, push.mImpulse );
                }
            }
        }
    }

    auto PhysicsSceneBridge::DriveRagdolls( const f32 step ) -> void {
        for ( auto &[entity, state]: mRagdolls ) {
            if ( !state.mRagdoll.IsValid() ) {
                continue;
            }

            const auto &component{ mScene.GetRegistry().get<scene::RagdollComponent>( entity ) };
            const auto powered{ component.GetMode() == scene::RagdollMode::ePowered };
            eastl::vector<f32> shares( state.mStrengths.size() );

            for ( usize part{}; part < shares.size(); ++part ) {
                auto &strength{ state.mStrengths[part] };
                strength = glm::min( strength + state.mRecoveries[part] * step, 1.0f );
                const auto pull{ powered ? strength * component.GetStrength() : 0.0f };
                shares[part] = pull >= 1.0f ? 1.0f : 1.0f - glm::exp( -step * kFollowRate * pull * pull );
            }

            if ( powered ) {
                mRagdollSimulation->DriveRagdoll( state.mRagdoll, state.mAnimated, shares, step );
            }
        }
    }

    auto PhysicsSceneBridge::ReadRagdolls() -> void {
        for ( auto &[entity, state]: mRagdolls ) {
            if ( !state.mRagdoll.IsValid() ) {
                continue;
            }

            auto &component{ mScene.GetRegistry().get<scene::RagdollComponent>( entity ) };
            state.mPreviousPoses = state.mSimulatedPoses;
            const auto moving{ mRagdollSimulation->ReadRagdoll( state.mRagdoll, state.mSimulatedPoses ) };
            const auto facing{ state.mSimulatedPoses.front().mRotation * state.mFacing };
            component.SetLying( !moving && component.GetMode() == scene::RagdollMode::eLimp, facing.y < 0.0f );
        }
    }

    auto PhysicsSceneBridge::UpdateRagdollPoses( const f32 blend ) -> void {
        for ( auto &[entity, state]: mRagdolls ) {
            auto *animator{ mScene.GetAnimation().Find( state.mAnimatorID ) };
            const auto fading{ state.mFade < state.mFadeSeconds };

            if ( !animator || ( !state.mRagdoll.IsValid() && !fading ) ) {
                continue;
            }

            auto weight{ 1.0f };

            if ( !state.mRagdoll.IsValid() ) {
                state.mFade += mScene.GetTime().mDelta;
                weight = 1.0f - glm::smoothstep( 0.0f, state.mFadeSeconds, state.mFade );
            }

            eastl::vector<float4x4> animated{};
            animator->CopyAnimationPose( animated );
            auto pose{ animated };
            eastl::vector<f32> weights( pose.size() );

            const auto toModel{ glm::inverse( GetWorldMatrix( mScene.GetRegistry(), entity ) ) };
            const auto turn{ GetRotation( toModel ) };
            const auto parents{ animator->GetModel()->GetSkeleton()->GetOzzSkeleton()->joint_parents() };

            // Each part's joint is where its body is; the joints between and below go along with theirs.
            for ( usize joint{}, part{}; joint < pose.size(); ++joint ) {
                if ( part < state.mJoints.size() && state.mJoints[part] == static_cast<i32>( joint ) ) {
                    const auto position{ glm::mix( state.mPreviousPoses[part].mPosition, state.mSimulatedPoses[part].mPosition, f64{ blend } ) };
                    const auto rotation{ glm::slerp( state.mPreviousPoses[part].mRotation, state.mSimulatedPoses[part].mRotation, blend ) };
                    pose[joint] = glm::translate( float4x4{ 1.0f }, float3{ toModel * float4{ ToRelative( position ), 1.0f } } ) *
                                  glm::mat4_cast( turn * rotation ) * glm::scale( float4x4{ 1.0f }, GetScale( animated[joint] ) );
                    weights[joint] = weight;
                    ++part;
                }
                else if ( const auto parent{ parents[joint] }; parent >= 0 ) {
                    pose[joint] = pose[parent] * glm::inverse( animated[parent] ) * animated[joint];
                    weights[joint] = weights[parent];
                }
            }

            animator->PublishPhysicsPose( pose, weights );
        }
    }

    // ---------------------------------------------------------------- Getting up

    auto PhysicsSceneBridge::StandUp( const entt::entity entity, RagdollState &state, scene::RagdollComponent &component, const f32 seconds ) -> void {
        component.SetMode( scene::RagdollMode::eAnimated );

        if ( !state.mRagdoll.IsValid() ) {
            return;
        }

        mRagdollSimulation->DestroyRagdoll( state.mRagdoll );
        state.mRagdoll = {};
        state.mFade = 0.0f;
        state.mFadeSeconds = seconds;
        state.mPreviousPoses = state.mSimulatedPoses;

        // The parts seen from the hips, and the one farthest from them, which tells which way it lies.
        const auto count{ state.mJoints.size() };
        const auto hips{ state.mSimulatedPoses.front().mPosition };
        eastl::vector<float3> lying( count );

        for ( usize part{}; part < count; ++part ) {
            lying[part] = float3{ state.mSimulatedPoses[part].mPosition - hips };
        }

        const auto getYaw{ []( const float3 &direction ) {
            const auto level{ ComputeLevel( direction ) };
            return glm::atan( level.x, level.z );
        } };
        // A person's head: the part that is highest at rest.
        const auto top{ static_cast<usize>( eastl::max_element( state.mParts.begin(), state.mParts.end(), []( const auto &a, const auto &b ) {
            return a.mRest.mPosition.y < b.mRest.mPosition.y;
        } ) - state.mParts.begin() ) };

        auto &animator{ *mScene.GetAnimation().Find( state.mAnimatorID ) };
        const eastl::string *best{};
        auto closest{ FLT_MAX };
        auto yaw{ getYaw( state.mSimulatedPoses.front().mRotation * state.mFacing ) };
        float3 clipHips{ state.mParts.front().mRest.mPosition };

        for ( const auto &clip: component.GetGetUpClips() ) {
            const auto first{ animator.GetFirstPose( clip ) };

            if ( first.empty() ) {
                continue;
            }

            // Lies the clip's body along the fallen one, then sums up how far their parts are apart.
            const float3 origin{ first[state.mJoints.front()][3] };
            const auto candidate{ getYaw( lying[top] ) - getYaw( float3{ first[state.mJoints[top]][3] } - origin ) };
            const auto turn{ glm::angleAxis( candidate, kUp ) };
            auto apart{ 0.0f };

            for ( usize part{}; part < count; ++part ) {
                const auto place{ turn * ( float3{ first[state.mJoints[part]][3] } - origin ) * state.mScale };
                apart += glm::dot( place - lying[part], place - lying[part] );
            }

            if ( apart < closest ) {
                closest = apart;
                best = &clip;
                yaw = candidate;
                clipHips = origin * state.mScale;
            }
        }

        // The actor stands on the ground below the hips, turned as the clip needs it.
        auto &registry{ mScene.GetRegistry() };
        const auto self{ static_cast<u64>( registry.get<scene::TagComponent>( entity ).GetGuid() ) };
        const PhysicsQueryFilter filter{
            .mAccept = []( const void *context, const u64 candidate ) { return candidate != *static_cast<const u64 *>( context ); },
            .mAcceptContext = &self,
        };
        const auto hit{ mWorld->CastRay( { .mOrigin = hips + double3{ kUp * kGroundAbove }, .mDirection = -kUp * ( kGroundAbove + kGroundBelow ) }, filter ) };
        const auto ground{ hit.mHit ? hit.mPosition.y : registry.get<scene::TransformComponent>( entity ).GetWorldPosition().y };
        const auto turn{ glm::angleAxis( yaw, kUp ) };
        const auto offset{ turn * clipHips };
        const double3 place{ hips.x - offset.x, ground, hips.z - offset.z };

        // What walks is the actor with the character controller, which may be above this one.
        auto *mover{ mScene.FindByID( self ) };

        for ( auto *candidate{ mover }; candidate; ) {
            if ( candidate->HasComponent<scene::CharacterControllerComponent>() ) {
                mover = candidate;
                break;
            }

            const auto &relation{ candidate->GetComponent<scene::RelationComponent>() };
            candidate = relation.HasParent() ? mScene.FindByID( *relation.GetParent() ) : nullptr;
        }

        const auto before{ GetWorldMatrix( registry, entity ) };
        const auto after{ glm::translate( float4x4{ 1.0f }, ToRelative( place ) ) * glm::mat4_cast( turn ) * glm::scale( float4x4{ 1.0f }, GetScale( before ) ) };
        const auto moved{ after * glm::inverse( before ) * GetWorldMatrix( registry, mover->Get() ) };
        SetEntityWorldPose( mover->Get(), ToAbsolute( float3{ moved[3] } ), GetRotation( moved ), GetScale( moved ) );
        mScene.UpdateWorldTransformations();

        if ( best ) {
            ( void )animator.PlayOnce( *best, 0.0f );
        }
        else {
            ( void )animator.PlayGraph( 0.0f );
        }
    }
}// namespace mikoto::physics
