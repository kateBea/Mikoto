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

#ifndef MIKOTO_ANIMATION_HUMANOID_HH
#define MIKOTO_ANIMATION_HUMANOID_HH

#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Animation/Pose.hh>
#include <Animation/Skeleton.hh>

namespace mikoto::animation {

    /** An arm's joints; -1 for one the skeleton doesn't have. */
    struct HumanoidArm {
        core::i32 mShoulder{ kInvalidJointID };
        core::i32 mUpper{ kInvalidJointID };
        core::i32 mLower{ kInvalidJointID };
        core::i32 mHand{ kInvalidJointID };
    };

    /** A leg's joints; -1 for one the skeleton doesn't have. */
    struct HumanoidLeg {
        core::i32 mUpper{ kInvalidJointID };
        core::i32 mLower{ kInvalidJointID };
        core::i32 mFoot{ kInvalidJointID };
        core::i32 mToes{ kInvalidJointID };
    };

    /** Which arm or leg. */
    enum class BodySide : core::u8 {
        eLeft,
        eRight,
        eCount
    };

    inline constexpr core::usize kBodySides{ static_cast<core::usize>( BodySide::eCount ) };

    /** Which joints of a skeleton are a person's. */
    struct Humanoid {
        core::i32 mHips{ kInvalidJointID };
        /** From the hips up to the chest. */
        eastl::vector<core::i32> mSpine{};
        core::i32 mNeck{ kInvalidJointID };
        core::i32 mHead{ kInvalidJointID };
        eastl::array<HumanoidArm, kBodySides> mArms{};
        eastl::array<HumanoidLeg, kBodySides> mLegs{};

        /** Goes by the joints' names, as Mixamo, Unreal, VRM, Blender's Rigify, 3ds Max and KayKit give
         * them. Nothing for a skeleton without hips, spine, head, arms and legs. */
        MKT_NODISCARD static auto Find( const Skeleton &skeleton ) -> eastl::optional<Humanoid>;

        /** The head alone, for skeletons that lack other parts; -1 without one. */
        MKT_NODISCARD static auto FindHead( const Skeleton &skeleton ) -> core::i32;

        /** The way it looks in its rest pose, level. */
        MKT_NODISCARD auto GetFacing( const SkeletonPose &rest ) const -> core::float3;
    };
}// namespace mikoto::animation

#endif// MIKOTO_ANIMATION_HUMANOID_HH
