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

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtx/quaternion.hpp>

#include <Animation/Humanoid.hh>
#include <Animation/RigInstance.hh>

namespace mikoto::animation {

    using namespace mikoto::core;

    static constexpr float3 kUp{ 0.0f, 1.0f, 0.0f };
    static constexpr quat kNoTurn{ 1.0f, 0.0f, 0.0f, 0.0f };
    static constexpr f32 kTiny{ 1e-5f };

    // A limb this close to its full length, as a share of it, slows down so it never snaps straight.
    static constexpr f32 kSoftReach{ 0.03f };
    // How much the rest pose's bend counts against the animated one, as a share of the limb's length.
    static constexpr f32 kBendHint{ 0.02f };
    // A joint this far off the line between its neighbors has a bend of its own.
    static constexpr f32 kBendVisible{ 0.02f };
    // Looking gives up over this many degrees past the limit, rather than snapping from side to side.
    static constexpr f32 kLookFade{ 40.0f };
    // A foot this high over its place in the rest pose no longer turns with the ground, in meters.
    static constexpr f32 kFootLift{ 0.12f };
    static constexpr i32 kChainPasses{ 10 };
    // Seconds a joint takes to follow a new target, or to let go of one.
    static constexpr f32 kGoalFollow{ 0.08f };
    static constexpr f32 kChainPrecision{ 1e-3f };

    static auto Normalize( const float3 &value, const float3 &fallback ) -> float3 {
        const auto length{ glm::length( value ) };
        return length > kTiny ? value / length : fallback;
    }

    // The share of the way to go in @p seconds when half of it takes about @p follow.
    static auto GetStep( const f32 follow, const f32 seconds ) -> f32 {
        return follow > 0.0f ? 1.0f - glm::exp( -seconds / follow ) : 1.0f;
    }

    // Turned from facing +Z to facing @p direction, with the head up.
    static auto GetLookRotation( const float3 &direction ) -> quat {
        const auto right{ Normalize( glm::cross( kUp, direction ), float3{ 1.0f, 0.0f, 0.0f } ) };
        return glm::quat_cast( float3x3{ right, glm::cross( direction, right ), direction } );
    }

    RigInstance::RigInstance( const Skeleton &skeleton, eastl::shared_ptr<const AnimationRig> rig )
        : mSkeleton{ skeleton },
          mRig{ eastl::move( rig ) } {
        const auto &runtime{ *skeleton.GetOzzSkeleton() };
        const SkeletonPose rest{ runtime, GetRestPose( runtime ) };

        if ( const auto person{ Humanoid::Find( skeleton ) } ) {
            mFacing = person->GetFacing( rest );
        }

        mHips = skeleton.ResolveJoint( mRig->mHips );

        for ( const auto &goal: mRig->mGoals ) {
            const auto joint{ skeleton.ResolveJoint( goal.mJoint ) };
            mGoals.push_back( { .mJoint = joint, .mRest = joint == kInvalidJointID ? kNoTurn : rest.GetModel( joint ).mRotation } );
        }

        for ( const auto &solver: mRig->mSolvers ) {
            BindSolver( solver, rest );
        }

        for ( const auto &mask: mRig->mMasks ) {
            const auto weights{ GetMaskWeights( skeleton, mask ) };
            auto &bound{ mMasks.push_back() };
            bound.mName = mask.mName;
            bound.mWeights.resize( static_cast<usize>( runtime.num_soa_joints() ), ozz::math::simd_float4::zero() );
            eastl::copy( weights.begin(), weights.end(), reinterpret_cast<f32 *>( bound.mWeights.data() ) );
        }
    }

    auto RigInstance::GetMaskWeights( const Skeleton &skeleton, const RigMask &mask ) -> eastl::vector<f32> {
        eastl::vector<f32> weights( static_cast<usize>( skeleton.GetJointCount() ) );

        for ( i32 joint{}; joint < skeleton.GetJointCount(); ++joint ) {
            const auto label{ skeleton.GetJointLabel( joint ) };
            const auto entry{ eastl::find_if( mask.mJoints.begin(), mask.mJoints.end(), [label]( const RigMaskJoint &part ) {
                return label == eastl::string_view{ part.mJoint };
            } ) };
            const auto parent{ skeleton.FindJointByID( static_cast<u32>( joint ) )->GetParentID() };

            // Parents come first, so theirs is known.
            if ( entry != mask.mJoints.end() ) {
                weights[joint] = entry->mWeight;
            }
            else if ( parent != kInvalidJointID ) {
                weights[joint] = weights[parent];
            }
        }

        return weights;
    }

    auto RigInstance::GetLimb( const i32 tip, const SkeletonPose &rest ) const -> Limb {
        Limb limb{ .mTip = tip };
        limb.mLower = tip == kInvalidJointID ? kInvalidJointID : rest.GetParent( tip );
        limb.mUpper = limb.mLower == kInvalidJointID ? kInvalidJointID : rest.GetParent( limb.mLower );

        // A chain that ends here says where the limb begins and skips the twist bones in it.
        for ( const auto &chain: mRig->mChains ) {
            const auto joints{ GetChain( chain.mName ) };

            if ( joints.size() > 2 && joints.back() == tip ) {
                limb.mUpper = joints.front();
                limb.mLower = joints[joints.size() / 2];
            }
        }

        if ( limb.mUpper == kInvalidJointID ) {
            return limb;
        }

        const auto &upper{ rest.GetModel( limb.mUpper ) };
        const auto along{ rest.GetModel( tip ).mPosition - upper.mPosition };
        const auto length{ glm::max( glm::length( along ), kTiny ) };
        const auto direction{ along / length };
        const auto middle{ rest.GetModel( limb.mLower ).mPosition - upper.mPosition };
        const auto off{ middle - direction * glm::dot( middle, direction ) };

        // Straight in the rest pose: knees go forward, elbows back.
        const auto hangs{ -direction.y > glm::inversesqrt( 2.0f ) };
        const auto usual{ hangs ? mFacing : -mFacing };
        const auto bend{ glm::length( off ) > length * kBendVisible ? off : usual };
        limb.mBend = glm::inverse( upper.mRotation ) * Normalize( bend, mFacing );
        return limb;
    }

    auto RigInstance::GetChain( const eastl::string_view name ) const -> eastl::vector<i32> {
        eastl::vector<i32> joints{};
        const auto *chain{ mRig->FindChain( name ) };

        if ( !chain ) {
            return joints;
        }

        const auto root{ mSkeleton.ResolveJoint( chain->mRoot ) };
        const auto tip{ mSkeleton.ResolveJoint( chain->mTip ) };

        if ( root == kInvalidJointID || tip == kInvalidJointID || !mSkeleton.IsBelow( tip, root ) ) {
            return joints;
        }

        for ( auto joint{ tip }; joint != root; joint = mSkeleton.FindJointByID( static_cast<u32>( joint ) )->GetParentID() ) {
            joints.push_back( joint );
        }

        joints.push_back( root );
        eastl::reverse( joints.begin(), joints.end() );
        return joints;
    }

    auto RigInstance::FindGoal( const eastl::string_view name ) const -> i32 {
        const auto *goal{ mRig->FindGoal( name ) };
        return goal ? static_cast<i32>( goal - mRig->mGoals.begin() ) : -1;
    }

    auto RigInstance::BindSolver( const RigSolver &settings, const SkeletonPose &rest ) -> void {
        Solver solver{ .mSettings = &settings, .mChain = GetChain( settings.mChain ), .mFirstFoot = mFeet.size() };

        for ( const auto &name: settings.mGoals ) {
            const auto goal{ FindGoal( name ) };

            if ( goal < 0 || mGoals[goal].mJoint == kInvalidJointID ) {
                continue;
            }

            solver.mGoals.push_back( static_cast<usize>( goal ) );
            solver.mLimbs.push_back( GetLimb( mGoals[goal].mJoint, rest ) );

            if ( settings.mType == RigSolverType::eFeet && settings.mEnabled ) {
                mFeet.push_back( {
                    .mGoal = static_cast<usize>( goal ),
                    .mLimb = solver.mLimbs.back(),
                    .mRestHeight = rest.GetModel( mGoals[goal].mJoint ).mPosition.y,
                } );
                mProbes.push_back( { .mFoot = rest.GetModel( mGoals[goal].mJoint ).mPosition, .mReach = settings.mReach } );
            }
        }

        if ( !solver.mChain.empty() ) {
            solver.mForward = glm::inverse( rest.GetModel( solver.mChain.back() ).mRotation ) * mFacing;
            solver.mDirection = mFacing;
        }

        mSolvers.push_back( eastl::move( solver ) );
    }

    auto RigInstance::SetTarget( const eastl::string_view goal, const RigTarget &target ) -> bool {
        const auto index{ FindGoal( goal ) };

        if ( index < 0 ) {
            return false;
        }

        mGoals[index].mTarget = target;
        return true;
    }

    auto RigInstance::ClearTarget( const eastl::string_view goal ) -> void {
        if ( const auto index{ FindGoal( goal ) }; index >= 0 ) {
            mGoals[index].mTarget.mWeight = 0.0f;
        }
    }

    auto RigInstance::Continue( const RigInstance &previous ) -> void {
        for ( usize index{}; index < previous.mGoals.size(); ++index ) {
            if ( const auto goal{ FindGoal( previous.mRig->mGoals[index].mName ) }; goal >= 0 ) {
                mGoals[goal].mTarget = previous.mGoals[index].mTarget;
                mGoals[goal].mPull = previous.mGoals[index].mPull;
            }
        }

        for ( usize index{}; index < eastl::min( mSolvers.size(), previous.mSolvers.size() ); ++index ) {
            mSolvers[index].mDirection = previous.mSolvers[index].mDirection;
            mSolvers[index].mAttention = previous.mSolvers[index].mAttention;
            mSolvers[index].mHips = previous.mSolvers[index].mHips;
        }

        for ( usize index{}; index < eastl::min( mFeet.size(), previous.mFeet.size() ); ++index ) {
            mFeet[index].mOffset = previous.mFeet[index].mOffset;
            mFeet[index].mNormal = previous.mFeet[index].mNormal;
            mProbes[index].mFoot = previous.mProbes[index].mFoot;
        }
    }

    auto RigInstance::GetProbes() -> eastl::span<GroundProbe> {
        return mProbes;
    }

    auto RigInstance::GetRig() const -> const eastl::shared_ptr<const AnimationRig> & {
        return mRig;
    }

    auto RigInstance::FindMask( const eastl::string_view name ) const -> JointWeightsView {
        const auto found{ eastl::find_if( mMasks.begin(), mMasks.end(), [name]( const Mask &mask ) {
            return mask.mName == name;
        } ) };

        return found == mMasks.end() ? JointWeightsView{} : JointWeightsView{ found->mWeights.data(), found->mWeights.size() };
    }

    auto RigInstance::IsBusy() const -> bool {
        return eastl::any_of( mSolvers.begin(), mSolvers.end(), [this]( const Solver &solver ) {
            const auto wanted{ eastl::any_of( solver.mGoals.begin(), solver.mGoals.end(), [this]( const usize goal ) {
                return mGoals[goal].mTarget.mWeight > 0.0f || mGoals[goal].mPull > 0.0f;
            } ) };

            return solver.mSettings->mEnabled && ( wanted || solver.mAttention > 0.0f || solver.mSettings->mType == RigSolverType::eFeet );
        } );
    }

    auto RigInstance::Solve( const PoseView pose, const f32 weight, const f32 seconds, const WeightReader &weights ) -> void {
        if ( !IsBusy() || weight <= 0.0f ) {
            return;
        }

        const auto step{ GetStep( kGoalFollow, seconds ) };
        SkeletonPose skeleton{ *mSkeleton.GetOzzSkeleton(), pose };

        for ( usize index{}; index < mGoals.size(); ++index ) {
            auto &goal{ mGoals[index] };

            if ( goal.mJoint == kInvalidJointID ) {
                continue;
            }

            const auto &settings{ mRig->mGoals[index] };
            const auto &joint{ skeleton.GetModel( goal.mJoint ) };
            const auto pull{ glm::mix( goal.mPull, goal.mTarget.mWeight, step ) };
            goal.mPull = pull < kTiny ? 0.0f : pull;
            goal.mPosition = glm::mix( joint.mPosition, goal.mTarget.mPosition, pull * settings.mPosition );
            goal.mRotation = glm::slerp( joint.mRotation, goal.mTarget.mRotation * goal.mRest, pull * settings.mRotation );
        }

        for ( auto &solver: mSolvers ) {
            const auto &settings{ *solver.mSettings };

            if ( !settings.mEnabled || solver.mGoals.empty() ) {
                continue;
            }

            const auto named{ settings.mWeightName.empty() ? 1.0f : weights( settings.mWeightName ) };
            const auto share{ glm::clamp( weight * settings.mWeight * named, 0.0f, 1.0f ) };

            switch ( settings.mType ) {
                case RigSolverType::eLookAt:
                    SolveLookAt( skeleton, solver, share, seconds );
                    break;
                case RigSolverType::eFeet:
                    SolveFeet( skeleton, solver, share, seconds );
                    break;
                case RigSolverType::eBody:
                    SolveBody( skeleton, solver, share );
                    break;
                case RigSolverType::eChain:
                    SolveChain( skeleton, solver, share );
                    break;
                default: {
                    const auto &goal{ mGoals[solver.mGoals.front()] };
                    SolveLimb( skeleton, solver.mLimbs.front(), goal.mPosition, share );
                    skeleton.SetRotation( goal.mJoint, glm::slerp( skeleton.GetModel( goal.mJoint ).mRotation, goal.mRotation, share ) );
                    break;
                }
            }
        }

        skeleton.Write( pose );
    }

    auto RigInstance::SolveLimb( SkeletonPose &pose, const Limb &limb, const float3 &target, const f32 weight ) const -> void {
        if ( limb.mUpper == kInvalidJointID || weight <= 0.0f ) {
            return;
        }

        const auto start{ pose.GetModel( limb.mUpper ).mPosition };
        const auto middle{ pose.GetModel( limb.mLower ).mPosition };
        const auto end{ pose.GetModel( limb.mTip ).mPosition };
        const auto goal{ glm::mix( end, target, weight ) };

        if ( glm::distance( goal, end ) < kTiny ) {
            return;
        }

        const auto upper{ glm::distance( start, middle ) };
        const auto lower{ glm::distance( middle, end ) };
        const auto length{ upper + lower };
        const auto way{ goal - start };
        const auto wanted{ glm::length( way ) };

        if ( upper < kTiny || lower < kTiny || wanted < kTiny ) {
            return;
        }

        // Near its full length it comes closer ever more slowly.
        const auto soft{ length * kSoftReach };
        const auto beyond{ wanted - ( length - soft ) };
        const auto reach{ glm::max( beyond > 0.0f ? length - soft * glm::exp( -beyond / soft ) : wanted, glm::abs( upper - lower ) + kTiny ) };
        const auto direction{ way / wanted };

        // It keeps bending the way it does; one that is straight bends as its rest pose says.
        const auto line{ Normalize( end - start, direction ) };
        const auto off{ middle - start - line * glm::dot( middle - start, line ) };
        const auto hint{ pose.GetModel( limb.mUpper ).mRotation * limb.mBend * length * kBendHint };
        const auto turned{ glm::rotation( line, direction ) * ( off + hint ) };
        const auto pole{ Normalize( turned - direction * glm::dot( turned, direction ), Normalize( glm::cross( direction, kUp ), float3{ 1.0f, 0.0f, 0.0f } ) ) };

        // The middle joint's place on the triangle of the three lengths.
        const auto along{ ( reach * reach + upper * upper - lower * lower ) / ( 2.0f * reach ) };
        const auto height{ glm::sqrt( glm::max( upper * upper - along * along, 0.0f ) ) };
        const auto elbow{ start + direction * along + pole * height };

        const auto tipRotation{ pose.GetModel( limb.mTip ).mRotation };
        pose.Rotate( limb.mUpper, glm::rotation( ( middle - start ) / upper, Normalize( elbow - start, direction ) ) );
        const auto bent{ pose.GetModel( limb.mLower ).mPosition };
        const auto from{ Normalize( pose.GetModel( limb.mTip ).mPosition - bent, direction ) };
        const auto to{ Normalize( start + direction * reach - bent, direction ) };
        pose.Rotate( limb.mLower, glm::rotation( from, to ) );
        // The hand or the foot stays turned as it was.
        pose.SetRotation( limb.mTip, tipRotation );
    }

    auto RigInstance::SolveLookAt( SkeletonPose &pose, Solver &solver, const f32 weight, const f32 seconds ) -> void {
        if ( solver.mChain.empty() ) {
            return;
        }

        const auto &goal{ mGoals[solver.mGoals.front()] };
        const auto tip{ solver.mChain.back() };
        const auto &head{ pose.GetModel( tip ) };
        const auto wanted{ Normalize( goal.mTarget.mPosition - head.mPosition, mFacing ) };

        // Straight ahead is where the body faces, not where the clip has the head.
        const auto angle{ glm::degrees( glm::acos( glm::clamp( glm::dot( wanted, mFacing ), -1.0f, 1.0f ) ) ) };
        const auto limit{ solver.mSettings->mLimit };
        const auto past{ glm::max( angle - limit, 0.0f ) };
        const auto direction{ past > 0.0f ? glm::slerp( kNoTurn, glm::rotation( mFacing, wanted ), limit / angle ) * mFacing : wanted };
        const auto attention{ goal.mTarget.mWeight * glm::clamp( 1.0f - past / kLookFade, 0.0f, 1.0f ) };

        const auto step{ GetStep( solver.mSettings->mFollow, seconds ) };

        if ( solver.mAttention <= kTiny ) {
            solver.mDirection = head.mRotation * solver.mForward;
        }

        if ( attention > 0.0f ) {
            solver.mDirection = Normalize( glm::mix( solver.mDirection, direction, step ), direction );
        }

        solver.mAttention = glm::mix( solver.mAttention, attention, step );
        solver.mAttention = solver.mAttention < kTiny ? 0.0f : solver.mAttention;
        const auto share{ weight * solver.mAttention };

        if ( share <= 0.0f ) {
            return;
        }

        // Each joint takes an equal part of the turn.
        const auto count{ static_cast<f32>( solver.mChain.size() ) };

        for ( usize index{}; index < solver.mChain.size(); ++index ) {
            const auto now{ Normalize( pose.GetModel( tip ).mRotation * solver.mForward, mFacing ) };
            const auto turn{ GetLookRotation( solver.mDirection ) * glm::inverse( GetLookRotation( now ) ) };
            const auto part{ share / ( count - share * static_cast<f32>( index ) ) };
            pose.Rotate( solver.mChain[index], glm::slerp( kNoTurn, turn.w < 0.0f ? -turn : turn, part ) );
        }
    }

    auto RigInstance::SolveFeet( SkeletonPose &pose, Solver &solver, const f32 weight, const f32 seconds ) -> void {
        const auto &settings{ *solver.mSettings };
        const auto step{ GetStep( settings.mFollow, seconds ) };
        const auto count{ solver.mGoals.size() };
        eastl::vector<float3> places( count );
        eastl::vector<quat> turns( count );
        f32 lowest{ settings.mReach };

        for ( usize index{}; index < count; ++index ) {
            auto &foot{ mFeet[solver.mFirstFoot + index] };
            auto &probe{ mProbes[solver.mFirstFoot + index] };
            const auto &joint{ pose.GetModel( foot.mLimb.mTip ) };
            const auto height{ probe.mHit ? glm::clamp( probe.mHeight, -settings.mReach, settings.mReach ) : 0.0f };
            foot.mOffset = glm::mix( foot.mOffset, height * weight, step );
            foot.mNormal = Normalize( glm::mix( foot.mNormal, probe.mHit ? probe.mNormal : kUp, step ), kUp );
            lowest = glm::min( lowest, foot.mOffset );

            // Next frame's ground is looked for under where the clip has the foot now.
            probe.mFoot = joint.mPosition;
            places[index] = joint.mPosition + kUp * foot.mOffset;

            const auto slope{ glm::degrees( glm::acos( glm::clamp( foot.mNormal.y, -1.0f, 1.0f ) ) ) };
            const auto allowed{ slope > settings.mTilt ? settings.mTilt / slope : 1.0f };
            const auto planted{ 1.0f - glm::smoothstep( 0.0f, kFootLift, joint.mPosition.y - foot.mRestHeight ) };
            turns[index] = glm::slerp( kNoTurn, glm::rotation( kUp, foot.mNormal ), allowed * planted * weight ) * joint.mRotation;
        }

        // The hips go with the lower foot, so both legs reach.
        solver.mHips = glm::mix( solver.mHips, lowest, step );

        if ( mHips != kInvalidJointID ) {
            pose.SetPosition( mHips, pose.GetModel( mHips ).mPosition + kUp * solver.mHips );
        }

        for ( usize index{}; index < count; ++index ) {
            const auto &limb{ mFeet[solver.mFirstFoot + index].mLimb };
            SolveLimb( pose, limb, places[index], 1.0f );
            pose.SetRotation( limb.mTip, turns[index] );
            // Later solvers keep the foot here unless it was sent elsewhere.
            auto &goal{ mGoals[solver.mGoals[index]] };
            goal.mPosition = glm::mix( places[index], goal.mTarget.mPosition, goal.mPull );
            goal.mRotation = glm::slerp( turns[index], goal.mRotation, goal.mPull );
        }
    }

    auto RigInstance::SolveBody( SkeletonPose &pose, const Solver &solver, const f32 weight ) const -> void {
        if ( mHips == kInvalidJointID ) {
            return;
        }

        float3 pull{};

        for ( usize index{}; index < solver.mGoals.size(); ++index ) {
            const auto &limb{ solver.mLimbs[index] };
            const auto &goal{ mGoals[solver.mGoals[index]] };

            if ( limb.mUpper == kInvalidJointID || goal.mPull <= 0.0f ) {
                continue;
            }

            const auto start{ pose.GetModel( limb.mUpper ).mPosition };
            const auto length{ glm::distance( start, pose.GetModel( limb.mLower ).mPosition ) +
                               glm::distance( pose.GetModel( limb.mLower ).mPosition, pose.GetModel( limb.mTip ).mPosition ) };
            const auto way{ goal.mPosition - start };
            const auto missing{ glm::length( way ) - length * ( 1.0f - kSoftReach ) };

            // The one that misses most decides.
            if ( missing > glm::length( pull ) ) {
                pull = glm::normalize( way ) * missing;
            }
        }

        if ( glm::length( pull ) > 0.0f ) {
            pose.SetPosition( mHips, pose.GetModel( mHips ).mPosition + pull * weight );
        }
    }

    // FABRIK ( Aristidou and Lasenby, 2011 ): the joints are strung from the goal back and from the root
    // forth until they fit, then each bone is turned to its next joint's new place.
    auto RigInstance::SolveChain( SkeletonPose &pose, const Solver &solver, const f32 weight ) const -> void {
        const auto &chain{ solver.mChain };

        if ( chain.size() < 2 || weight <= 0.0f ) {
            return;
        }

        eastl::vector<float3> places{};
        eastl::vector<f32> lengths{};

        for ( usize index{}; index < chain.size(); ++index ) {
            places.push_back( pose.GetModel( chain[index] ).mPosition );

            if ( index > 0 ) {
                lengths.push_back( glm::distance( places[index - 1], places[index] ) );
            }
        }

        const auto root{ places.front() };
        const auto &goal{ mGoals[solver.mGoals.front()] };
        const auto target{ glm::mix( places.back(), goal.mPosition, weight ) };

        for ( i32 pass{}; pass < kChainPasses && glm::distance( places.back(), target ) > kChainPrecision; ++pass ) {
            places.back() = target;

            for ( usize index{ chain.size() - 1 }; index-- > 0; ) {
                places[index] = places[index + 1] + Normalize( places[index] - places[index + 1], kUp ) * lengths[index];
            }

            places.front() = root;

            for ( usize index{ 1 }; index < chain.size(); ++index ) {
                places[index] = places[index - 1] + Normalize( places[index] - places[index - 1], kUp ) * lengths[index - 1];
            }
        }

        for ( usize index{}; index + 1 < chain.size(); ++index ) {
            const auto here{ pose.GetModel( chain[index] ).mPosition };
            const auto from{ Normalize( pose.GetModel( chain[index + 1] ).mPosition - here, kUp ) };
            pose.Rotate( chain[index], glm::rotation( from, Normalize( places[index + 1] - here, from ) ) );
        }
    }
}// namespace mikoto::animation
