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

#ifndef MIKOTO_ANIMATION_POSE_HH
#define MIKOTO_ANIMATION_POSE_HH

#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <ozz/animation/runtime/skeleton.h>
#include <ozz/base/containers/vector.h>
#include <ozz/base/maths/simd_math.h>
#include <ozz/base/maths/soa_transform.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::animation {

    // A pose: every joint relative to its parent, four joints to an element ( ozz's layout ).
    using Pose = ozz::vector<ozz::math::SoaTransform>;
    using PoseView = eastl::span<ozz::math::SoaTransform>;
    using ConstPoseView = eastl::span<const ozz::math::SoaTransform>;

    // How much each joint takes part, four to an element.
    using JointWeights = ozz::vector<ozz::math::SimdFloat4>;
    using JointWeightsView = eastl::span<const ozz::math::SimdFloat4>;

    /** From @p from to @p to. With @p joints, each joint goes that share of the way. @p output may be either. */
    auto BlendPoses( ConstPoseView from, ConstPoseView to, core::f32 weight, PoseView output, JointWeightsView joints = {} ) -> void;

    /** Adds to @p output what @p pose does differently from @p reference. */
    auto AddPose( ConstPoseView pose, ConstPoseView reference, core::f32 weight, PoseView output ) -> void;

    auto CopyPose( ConstPoseView from, PoseView to ) -> void;

    /** Poses to work in, reused from frame to frame. */
    class PosePool {
    public:
        /** The calling thread's own: characters are animated on several at once. */
        MKT_NODISCARD static auto GetForThread() -> PosePool &;

        /** A pose of the pool, given back when it goes out of scope. */
        class Lease final : public core::INonCopyable, public core::INonMoveable {
        public:
            Lease( PosePool &pool, core::usize elements );

            MKT_NODISCARD auto Get() const -> PoseView;

            ~Lease();

        private:
            PosePool &mPool;
            Pose mPose{};
        };

    private:
        eastl::vector<Pose> mFree{};
    };

    /** A joint's place relative to its parent, or to the model where a function says so. */
    struct JointTransform {
        core::float3 mPosition{};
        core::quat mRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
        core::float3 mScale{ 1.0f };

        /** @p child, which is relative to this one, in this one's space. */
        MKT_NODISCARD auto operator*( const JointTransform &child ) const -> JointTransform;
        MKT_NODISCARD auto ToMatrix() const -> core::float4x4;
        /** @p point, given relative to this one. */
        MKT_NODISCARD auto Apply( const core::float3 &point ) const -> core::float3;
    };

    /** A pose joint by joint, relative to the parents and to the model at once: what code that moves
     * single joints works on. Changing a joint takes the ones below it along. */
    class SkeletonPose final {
    public:
        explicit SkeletonPose( const ozz::animation::Skeleton &skeleton, ConstPoseView pose );

        auto SetRotation( core::i32 joint, const core::quat &model ) -> void;
        auto SetPosition( core::i32 joint, const core::float3 &model ) -> void;
        /** Turns a joint by @p turn, which is relative to the model. */
        auto Rotate( core::i32 joint, const core::quat &turn ) -> void;

        auto Write( PoseView pose ) const -> void;

        MKT_NODISCARD auto GetParent( core::i32 joint ) const -> core::i32;
        MKT_NODISCARD auto GetLocal( core::i32 joint ) const -> const JointTransform &;
        MKT_NODISCARD auto GetModel( core::i32 joint ) const -> const JointTransform &;
        MKT_NODISCARD auto GetJointCount() const -> core::usize;

    private:
        // [Internal usage]
        auto UpdateBelow( core::i32 joint ) -> void;

    private:
        eastl::span<const core::i16> mParents{};
        eastl::vector<JointTransform> mLocals{};
        eastl::vector<JointTransform> mModels{};
    };

    MKT_NODISCARD auto GetRestPose( const ozz::animation::Skeleton &skeleton ) -> ConstPoseView;

    /** One joint of a pose, relative to its parent. */
    auto SetJoint( PoseView pose, core::i32 joint, const JointTransform &transform ) -> void;
    MKT_NODISCARD auto GetJoint( ConstPoseView pose, core::i32 joint ) -> JointTransform;
}// namespace mikoto::animation

#endif// MIKOTO_ANIMATION_POSE_HH
