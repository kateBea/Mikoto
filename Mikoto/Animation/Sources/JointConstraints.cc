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
#include <EASTL/array.h>

#include <glm/glm.hpp>

#include <ozz/animation/runtime/ik_aim_job.h>
#include <ozz/animation/runtime/ik_two_bone_job.h>
#include <ozz/animation/runtime/local_to_model_job.h>
#include <ozz/base/maths/simd_quaternion.h>

#include <Core/Profiler.hh>

#include <Animation/JointConstraints.hh>

namespace mikoto::animation {

    using namespace mikoto::core;

    static constexpr f32 kShortestDirection{ 1e-10f };

    static auto IsDirection( const float3 &value ) -> bool {
        return glm::dot( value, value ) > kShortestDirection;
    }

    static auto ToSimd( const float3 &value ) -> ozz::math::SimdFloat4 {
        return ozz::math::simd_float4::Load( value.x, value.y, value.z, 0.0f );
    }

    static auto IsInvertible( const ozz::math::Float4x4 &matrix ) -> bool {
        float4x4 value{};

        for ( i32 column{}; column < 4; ++column ) {
            ozz::math::StorePtrU( matrix.cols[column], &value[column][0] );
        }

        return glm::abs( glm::determinant( float3x3{ value } ) ) > kShortestDirection;
    }

    static auto Correct( const PoseView pose, const i32 joint, const ozz::math::SimdQuaternion &correction ) -> void {
        eastl::array<f32, 4> values{};
        ozz::math::StorePtrU( correction.xyzw, values.data() );

        auto local{ GetJoint( pose, joint ) };
        local.mRotation = local.mRotation * quat{ values[3], values[0], values[1], values[2] };
        SetJoint( pose, joint, local );
    }

    auto JointConstraints::IsActive() const -> bool {
        const auto active{ []( const auto &constraint ) {
            return constraint.mEnabled && constraint.mWeight > 0.0f;
        } };

        return eastl::any_of( mAims.begin(), mAims.end(), active ) || eastl::any_of( mTwoBones.begin(), mTwoBones.end(), active );
    }

    auto JointConstraints::Apply( const ozz::animation::Skeleton &skeleton, const PoseView pose, ozz::vector<ozz::math::Float4x4> &models ) const -> void {
        MKT_BEGIN_PROFILER();

        const auto exists{ [&]( const i32 joint ) {
            return joint >= 0 && joint < skeleton.num_joints() && IsInvertible( models[joint] );
        } };
        const auto hangsFrom{ [&]( const i32 child, const i32 parent ) {
            auto joint{ child };

            do {
                joint = skeleton.joint_parents()[joint];
            } while ( joint != ozz::animation::Skeleton::kNoParent && joint != parent );

            return joint == parent;
        } };

        // Later constraints see what earlier ones did.
        const auto update{ [&]( const i32 from ) {
            ozz::animation::LocalToModelJob job{};
            job.skeleton = &skeleton;
            job.input = ozz::span<const ozz::math::SoaTransform>{ pose.data(), pose.size() };
            job.output = ozz::make_span( models );
            job.from = from;
            ( void )job.Run();
        } };

        for ( const auto &limb: mTwoBones ) {
            if ( !limb.mEnabled || limb.mWeight <= 0.0f || !exists( limb.mStart ) || !exists( limb.mMiddle ) || !exists( limb.mEnd ) ||
                 !hangsFrom( limb.mMiddle, limb.mStart ) || !hangsFrom( limb.mEnd, limb.mMiddle ) || !IsDirection( limb.mMiddleAxis ) || !IsDirection( limb.mPole ) ) {
                continue;
            }

            ozz::math::SimdQuaternion start{};
            ozz::math::SimdQuaternion middle{};
            ozz::animation::IKTwoBoneJob job{};
            job.target = ToSimd( limb.mTarget );
            job.mid_axis = ToSimd( glm::normalize( limb.mMiddleAxis ) );
            job.pole_vector = ToSimd( glm::normalize( limb.mPole ) );
            job.weight = glm::clamp( limb.mWeight, 0.0f, 1.0f );
            job.soften = glm::clamp( limb.mSoften, 0.0f, 1.0f );
            job.start_joint = &models[limb.mStart];
            job.mid_joint = &models[limb.mMiddle];
            job.end_joint = &models[limb.mEnd];
            job.start_joint_correction = &start;
            job.mid_joint_correction = &middle;

            if ( job.Run() ) {
                Correct( pose, limb.mStart, start );
                Correct( pose, limb.mMiddle, middle );
                update( limb.mStart );
            }
        }

        for ( const auto &aim: mAims ) {
            if ( !aim.mEnabled || aim.mWeight <= 0.0f || !exists( aim.mJoint ) || !IsDirection( aim.mForward ) || !IsDirection( aim.mUp ) || !IsDirection( aim.mPole ) ) {
                continue;
            }

            ozz::math::SimdQuaternion correction{};
            ozz::animation::IKAimJob job{};
            job.target = ToSimd( aim.mTarget );
            job.forward = ToSimd( glm::normalize( aim.mForward ) );
            job.up = ToSimd( glm::normalize( aim.mUp ) );
            job.pole_vector = ToSimd( glm::normalize( aim.mPole ) );
            job.weight = glm::clamp( aim.mWeight, 0.0f, 1.0f );
            job.joint = &models[aim.mJoint];
            job.joint_correction = &correction;

            if ( job.Run() ) {
                Correct( pose, aim.mJoint, correction );
                update( aim.mJoint );
            }
        }
    }
}// namespace mikoto::animation
