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

#ifndef MIKOTO_ANIMATION_RIG_INSTANCE_HH
#define MIKOTO_ANIMATION_RIG_INSTANCE_HH

#include <EASTL/array.h>
#include <EASTL/functional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Animation/AnimationRig.hh>
#include <Animation/Pose.hh>
#include <Animation/Skeleton.hh>

namespace mikoto::animation {

    /** Where a goal is, in the model's space. Turned like the model means the joint as in its rest pose. */
    struct RigTarget {
        core::float3 mPosition{};
        core::quat mRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
        core::f32 mWeight{};
    };

    /** The ground under a foot. The scene looks for it before the character is animated, in the model's
     * space, below where the foot was last. */
    struct GroundProbe {
        core::float3 mFoot{};
        core::f32 mReach{};
        // The answer.
        bool mHit{};
        core::f32 mHeight{};
        core::float3 mNormal{ 0.0f, 1.0f, 0.0f };
    };

    /** One character's use of a rig: where its goals are now, and what its solvers remember. */
    class RigInstance final {
    public:
        /** The value a solver's weight name stands for; 1 for a name nobody knows. */
        using WeightReader = eastl::function<core::f32( eastl::string_view name )>;

        explicit RigInstance( const Skeleton &skeleton, eastl::shared_ptr<const AnimationRig> rig );

        /** False when the rig has no goal of the name. */
        auto SetTarget( eastl::string_view goal, const RigTarget &target ) -> bool;
        auto ClearTarget( eastl::string_view goal ) -> void;
        /** Takes over where goals are and what the solvers remember. */
        auto Continue( const RigInstance &previous ) -> void;

        /** Moves @p pose to where the goals are. */
        auto Solve( PoseView pose, core::f32 weight, core::f32 seconds, const WeightReader &weights ) -> void;

        /** Whether it would change a pose: a goal has a target, or feet look for the ground. */
        MKT_NODISCARD auto IsBusy() const -> bool;
        MKT_NODISCARD auto GetProbes() -> eastl::span<GroundProbe>;
        MKT_NODISCARD auto GetRig() const -> const eastl::shared_ptr<const AnimationRig> &;
        /** How much each joint belongs to the mask; empty for one the rig doesn't have. */
        MKT_NODISCARD auto FindMask( eastl::string_view name ) const -> JointWeightsView;

        /** What a mask gives each joint of @p skeleton. */
        MKT_NODISCARD static auto GetMaskWeights( const Skeleton &skeleton, const RigMask &mask ) -> eastl::vector<core::f32>;

    private:
        // [Internal types]
        struct Goal {
            core::i32 mJoint{ kInvalidJointID };
            core::quat mRest{ 1.0f, 0.0f, 0.0f, 0.0f };
            RigTarget mTarget{};
            /** The weight as it is now: it follows the target's, so nothing jumps. */
            core::f32 mPull{};
            // Where it is this frame: the target, or the joint itself when it has none.
            core::float3 mPosition{};
            core::quat mRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
        };

        struct Limb {
            core::i32 mUpper{ kInvalidJointID };
            core::i32 mLower{ kInvalidJointID };
            core::i32 mTip{ kInvalidJointID };
            /** The way it bends when it is straight, in the upper joint's space. */
            core::float3 mBend{};
        };

        struct Foot {
            core::usize mGoal{};
            Limb mLimb{};
            core::f32 mRestHeight{};
            core::f32 mOffset{};
            core::float3 mNormal{ 0.0f, 1.0f, 0.0f };
        };

        struct Solver {
            const RigSolver *mSettings{};
            eastl::vector<core::usize> mGoals{};
            eastl::vector<core::i32> mChain{};
            eastl::vector<Limb> mLimbs{};
            // Look at.
            core::float3 mForward{ 0.0f, 0.0f, 1.0f };
            core::float3 mDirection{ 0.0f, 0.0f, 1.0f };
            core::f32 mAttention{};
            // Feet: the first of its feet in mFeet, and the hips' drop.
            core::usize mFirstFoot{};
            core::f32 mHips{};
        };

        struct Mask {
            eastl::string_view mName{};
            JointWeights mWeights{};
        };

    private:
        // [Internal usage]
        auto BindSolver( const RigSolver &settings, const SkeletonPose &rest ) -> void;

        auto SolveLimb( SkeletonPose &pose, const Limb &limb, const core::float3 &target, core::f32 weight ) const -> void;
        auto SolveLookAt( SkeletonPose &pose, Solver &solver, core::f32 weight, core::f32 seconds ) -> void;
        auto SolveFeet( SkeletonPose &pose, Solver &solver, core::f32 weight, core::f32 seconds ) -> void;
        auto SolveBody( SkeletonPose &pose, const Solver &solver, core::f32 weight ) const -> void;
        auto SolveChain( SkeletonPose &pose, const Solver &solver, core::f32 weight ) const -> void;

        MKT_NODISCARD auto FindGoal( eastl::string_view name ) const -> core::i32;
        MKT_NODISCARD auto GetLimb( core::i32 tip, const SkeletonPose &rest ) const -> Limb;
        MKT_NODISCARD auto GetChain( eastl::string_view name ) const -> eastl::vector<core::i32>;

    private:
        const Skeleton &mSkeleton;
        eastl::shared_ptr<const AnimationRig> mRig{};
        core::i32 mHips{ kInvalidJointID };
        core::float3 mFacing{ 0.0f, 0.0f, 1.0f };

        eastl::vector<Goal> mGoals{};
        eastl::vector<Solver> mSolvers{};
        eastl::vector<Foot> mFeet{};
        eastl::vector<GroundProbe> mProbes{};
        eastl::vector<Mask> mMasks{};
    };
}// namespace mikoto::animation

#endif// MIKOTO_ANIMATION_RIG_INSTANCE_HH
