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

#ifndef MIKOTO_ANIMATION_JOINT_CONSTRAINTS_HH
#define MIKOTO_ANIMATION_JOINT_CONSTRAINTS_HH

// What a script asks of single joints, on top of the clips and the rig.

#include <EASTL/vector.h>

#include <ozz/animation/runtime/skeleton.h>
#include <ozz/base/containers/vector.h>
#include <ozz/base/maths/simd_math.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Animation/Pose.hh>

namespace mikoto::animation {

    /**
     * Targets and pole directions use skeleton model space. Joint axes and
     * offsets use the corresponding joint's local space, matching Ozz jobs.
     */
    struct AimIKConstraint {
        core::i32 mJoint{ -1 };

        /** Goal, in model space. */
        core::float3 mTarget{};

        // Axes of the joint.
        core::float3 mForward{ 1, 0, 0 };
        core::float3 mUp{ 0, 1, 0 };

        core::float3 mPole{ 0, 1, 0 };

        core::f32 mWeight{ 1.0f };
        bool mEnabled{ true };
    };

    /** Bends a limb of two bones so that its end reaches a goal. Goals and poles are in the model's space. */
    struct TwoBoneIKConstraint {
        // The chain.
        core::i32 mStart{ -1 };
        core::i32 mMiddle{ -1 };
        core::i32 mEnd{ -1 };

        /** Goal, and the axis the middle joint bends about. */
        core::float3 mTarget{};
        core::float3 mMiddleAxis{ 0, 0, 1 };
        core::float3 mPole{ 0, 1, 0 };

        core::f32 mWeight{ 1.0f };
        core::f32 mSoften{ 1.0f };
        bool mEnabled{ true };
    };

    /** The constraints on one armature. Limbs go first, then the joints that aim, so a hand or a head
     * can refine where its limb went. */
    struct JointConstraints {
        eastl::vector<AimIKConstraint> mAims{};
        eastl::vector<TwoBoneIKConstraint> mTwoBones{};

        MKT_NODISCARD auto IsActive() const -> bool;

        /** Changes @p pose and the matrices made from it. */
        auto Apply( const ozz::animation::Skeleton &skeleton, PoseView pose, ozz::vector<ozz::math::Float4x4> &models ) const -> void;
    };
}// namespace mikoto::animation

#endif// MIKOTO_ANIMATION_JOINT_CONSTRAINTS_HH
