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
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/quaternion.hpp>

#include <ozz/base/maths/soa_float.h>
#include <ozz/base/maths/soa_quaternion.h>

#include <Animation/Pose.hh>

namespace mikoto::animation {

    using namespace mikoto::core;
    using namespace ozz::math;

    static constexpr i32 kJointsPerElement{ 4 };
    static constexpr usize kValuesPerJoint{ sizeof( JointTransform ) / sizeof( f32 ) };

    static auto Mix( const SoaFloat3 &from, const SoaFloat3 &to, const SimdFloat4 share ) -> SoaFloat3 {
        return from + ( to - from ) * share;
    }

    // The shorter way round.
    static auto Mix( const SoaQuaternion &from, const SoaQuaternion &to, const SimdFloat4 share ) -> SoaQuaternion {
        const auto sign{ Sign( Dot( from, to ) ) };
        const SoaQuaternion nearest{ Xor( to.x, sign ), Xor( to.y, sign ), Xor( to.z, sign ), Xor( to.w, sign ) };
        return NormalizeEst( SoaQuaternion{
            from.x + ( nearest.x - from.x ) * share,
            from.y + ( nearest.y - from.y ) * share,
            from.z + ( nearest.z - from.z ) * share,
            from.w + ( nearest.w - from.w ) * share,
        } );
    }

    auto BlendPoses( const ConstPoseView from, const ConstPoseView to, const f32 weight, const PoseView output, const JointWeightsView joints ) -> void {
        const auto whole{ simd_float4::Load1( glm::clamp( weight, 0.0f, 1.0f ) ) };

        for ( usize index{}; index < output.size(); ++index ) {
            const auto share{ joints.empty() ? whole : whole * joints[index] };
            const auto &a{ from[index] };
            const auto &b{ to[index] };
            output[index] = { Mix( a.translation, b.translation, share ), Mix( a.rotation, b.rotation, share ), Mix( a.scale, b.scale, share ) };
        }
    }

    auto AddPose( const ConstPoseView pose, const ConstPoseView reference, const f32 weight, const PoseView output ) -> void {
        const auto share{ simd_float4::Load1( weight ) };
        const auto one{ simd_float4::one() };
        const auto identity{ SoaQuaternion::identity() };

        for ( usize index{}; index < output.size(); ++index ) {
            const auto &from{ reference[index] };
            const auto &to{ pose[index] };
            auto &result{ output[index] };
            result.translation = result.translation + ( to.translation - from.translation ) * share;
            result.rotation = result.rotation * Mix( identity, Conjugate( from.rotation ) * to.rotation, share );
            const SoaFloat3 grown{ to.scale / from.scale };
            result.scale = result.scale * SoaFloat3{ one + ( grown.x - one ) * share, one + ( grown.y - one ) * share, one + ( grown.z - one ) * share };
        }
    }

    auto CopyPose( const ConstPoseView from, const PoseView to ) -> void {
        eastl::copy( from.begin(), from.end(), to.begin() );
    }

    auto GetRestPose( const ozz::animation::Skeleton &skeleton ) -> ConstPoseView {
        const auto rest{ skeleton.joint_rest_poses() };
        return { rest.data(), rest.size() };
    }

    static_assert( sizeof( SoaTransform ) == kValuesPerJoint * sizeof( SimdFloat4 ), "A pose element is ten values for each of four joints." );

    // The values of an element one after another: all four joints' first value, then their second.
    static auto GetValues( SoaTransform &element ) -> f32 * {
        return reinterpret_cast<f32 *>( &element );
    }

    static auto GetValues( const SoaTransform &element ) -> const f32 * {
        return reinterpret_cast<const f32 *>( &element );
    }

    auto GetJoint( const ConstPoseView pose, const i32 joint ) -> JointTransform {
        const auto *values{ GetValues( pose[joint / kJointsPerElement] ) + joint % kJointsPerElement };
        const auto at{ [values]( const usize value ) {
            return values[value * kJointsPerElement];
        } };

        return {
            .mPosition = { at( 0 ), at( 1 ), at( 2 ) },
            .mRotation = quat{ at( 6 ), at( 3 ), at( 4 ), at( 5 ) },
            .mScale = { at( 7 ), at( 8 ), at( 9 ) },
        };
    }

    auto SetJoint( const PoseView pose, const i32 joint, const JointTransform &transform ) -> void {
        auto *values{ GetValues( pose[joint / kJointsPerElement] ) + joint % kJointsPerElement };
        const eastl::array<f32, kValuesPerJoint> packed{
            transform.mPosition.x, transform.mPosition.y, transform.mPosition.z,
            transform.mRotation.x, transform.mRotation.y, transform.mRotation.z, transform.mRotation.w,
            transform.mScale.x, transform.mScale.y, transform.mScale.z,
        };

        for ( usize value{}; value < kValuesPerJoint; ++value ) {
            values[value * kJointsPerElement] = packed[value];
        }
    }

    auto PosePool::GetForThread() -> PosePool & {
        static thread_local PosePool pool{};
        return pool;
    }

    PosePool::Lease::Lease( PosePool &pool, const usize elements )
        : mPool{ pool } {
        if ( !mPool.mFree.empty() ) {
            mPose = eastl::move( mPool.mFree.back() );
            mPool.mFree.pop_back();
        }

        mPose.resize( elements );
    }

    auto PosePool::Lease::Get() const -> PoseView {
        // The lease owns the pose; who holds it may write to it.
        return { const_cast<SoaTransform *>( mPose.data() ), mPose.size() };
    }

    PosePool::Lease::~Lease() {
        mPool.mFree.push_back( eastl::move( mPose ) );
    }

    auto JointTransform::operator*( const JointTransform &child ) const -> JointTransform {
        return { .mPosition = Apply( child.mPosition ), .mRotation = mRotation * child.mRotation, .mScale = mScale * child.mScale };
    }

    auto JointTransform::Apply( const float3 &point ) const -> float3 {
        return mPosition + mRotation * ( mScale * point );
    }

    auto JointTransform::ToMatrix() const -> float4x4 {
        return glm::translate( float4x4{ 1.0f }, mPosition ) * glm::mat4_cast( mRotation ) * glm::scale( float4x4{ 1.0f }, mScale );
    }

    SkeletonPose::SkeletonPose( const ozz::animation::Skeleton &skeleton, const ConstPoseView pose )
        : mParents{ skeleton.joint_parents().data(), skeleton.joint_parents().size() }, mLocals( mParents.size() ), mModels( mParents.size() ) {
        for ( usize joint{}; joint < mLocals.size(); ++joint ) {
            mLocals[joint] = GetJoint( pose, static_cast<i32>( joint ) );
        }

        // Parents come before their children.
        for ( usize joint{}; joint < mLocals.size(); ++joint ) {
            mModels[joint] = mParents[joint] >= 0 ? mModels[mParents[joint]] * mLocals[joint] : mLocals[joint];
        }
    }

    auto SkeletonPose::UpdateBelow( const i32 joint ) -> void {
        // A joint is followed by everything below it.
        for ( auto below{ static_cast<usize>( joint ) + 1 }; below < mParents.size() && mParents[below] >= joint; ++below ) {
            mModels[below] = mModels[mParents[below]] * mLocals[below];
        }
    }

    auto SkeletonPose::SetRotation( const i32 joint, const quat &model ) -> void {
        const auto parent{ mParents[joint] };
        mModels[joint].mRotation = glm::normalize( model );
        mLocals[joint].mRotation = parent >= 0 ? glm::normalize( glm::inverse( mModels[parent].mRotation ) * mModels[joint].mRotation ) : mModels[joint].mRotation;
        UpdateBelow( joint );
    }

    auto SkeletonPose::Rotate( const i32 joint, const quat &turn ) -> void {
        SetRotation( joint, turn * mModels[joint].mRotation );
    }

    auto SkeletonPose::SetPosition( const i32 joint, const float3 &model ) -> void {
        const auto parent{ mParents[joint] };
        mModels[joint].mPosition = model;
        mLocals[joint].mPosition = parent >= 0 ? glm::inverse( mModels[parent].mRotation ) * ( model - mModels[parent].mPosition ) / mModels[parent].mScale : model;
        UpdateBelow( joint );
    }

    auto SkeletonPose::Write( const PoseView pose ) const -> void {
        for ( usize joint{}; joint < mLocals.size(); ++joint ) {
            SetJoint( pose, static_cast<i32>( joint ), mLocals[joint] );
        }
    }

    auto SkeletonPose::GetParent( const i32 joint ) const -> i32 {
        return mParents[joint];
    }

    auto SkeletonPose::GetLocal( const i32 joint ) const -> const JointTransform & {
        return mLocals[joint];
    }

    auto SkeletonPose::GetModel( const i32 joint ) const -> const JointTransform & {
        return mModels[joint];
    }

    auto SkeletonPose::GetJointCount() const -> usize {
        return mLocals.size();
    }
}// namespace mikoto::animation
