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

#ifndef MIKOTO_ANIMATION_RETARGETER_HH
#define MIKOTO_ANIMATION_RETARGETER_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Animation/AnimationRig.hh>
#include <Animation/Pose.hh>
#include <Animation/Skeleton.hh>

namespace mikoto::animation {

    /** Gives one character's poses to another, through the chains both rigs name. What moves over is how
     * far each bone has turned from its rest pose, so bones may differ in number, length and axes, and
     * one may rest with its arms out while the other's hang. The hips' path is scaled by the legs. */
    class Retargeter final {
    public:
        explicit Retargeter( const Skeleton &source, const AnimationRig &sourceRig, const Skeleton &target, const AnimationRig &targetRig );

        /** Hands a pose over from one skeleton to the other. */
        auto Apply( ConstPoseView source, PoseView target ) const -> void;

        /** Whether the two have anything in common. */
        MKT_NODISCARD auto IsUseful() const -> bool;

        /** How much farther the target steps. */
        MKT_NODISCARD auto GetScale() const -> core::f32;

    private:
        // [Internal types]
        struct Link {
            core::i32 mTarget{ kInvalidJointID };
            // The joint it follows, between two of the source's when that has more or fewer.
            core::i32 mFrom{ kInvalidJointID };
            core::i32 mTo{ kInvalidJointID };
            core::f32 mShare{};
            core::quat mFromRest{ 1.0f, 0.0f, 0.0f, 0.0f };
            core::quat mToRest{ 1.0f, 0.0f, 0.0f, 0.0f };
            /** The target's joint when the source rests. */
            core::quat mTargetRest{ 1.0f, 0.0f, 0.0f, 0.0f };
        };

    private:
        const Skeleton &mSource;
        const Skeleton &mTarget;
        /** By target joint, parents first. */
        eastl::vector<Link> mLinks{};
        core::i32 mSourceHips{ kInvalidJointID };
        core::i32 mTargetHips{ kInvalidJointID };
        core::float3 mSourceRest{};
        core::float3 mTargetRest{};
        /** From the way the source faces to the way the target does. */
        core::quat mTurn{ 1.0f, 0.0f, 0.0f, 0.0f };
        core::f32 mScale{ 1.0f };
    };
}// namespace mikoto::animation

#endif// MIKOTO_ANIMATION_RETARGETER_HH
