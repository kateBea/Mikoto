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
#include <EASTL/sort.h>

#include <glm/glm.hpp>
#include <glm/gtx/quaternion.hpp>

#include <Animation/Humanoid.hh>
#include <Animation/Retargeter.hh>

namespace mikoto::animation {

    using namespace mikoto::core;

    static constexpr float3 kUsualFacing{ 0.0f, 0.0f, 1.0f };
    static constexpr f32 kTiny{ 1e-5f };
    // Two bones less than 45 degrees apart go the same way.
    static constexpr f32 kInLine{ 0.707f };

    static auto GetJoints( const Skeleton &skeleton, const RigChain &chain ) -> eastl::vector<i32> {
        eastl::vector<i32> joints{};
        const auto root{ skeleton.ResolveJoint( chain.mRoot ) };
        const auto tip{ skeleton.ResolveJoint( chain.mTip ) };

        if ( root == kInvalidJointID || tip == kInvalidJointID || !skeleton.IsBelow( tip, root ) ) {
            return joints;
        }

        for ( auto joint{ tip }; joint != root; joint = skeleton.FindJointByID( static_cast<u32>( joint ) )->GetParentID() ) {
            joints.push_back( joint );
        }

        joints.push_back( root );
        eastl::reverse( joints.begin(), joints.end() );
        return joints;
    }

    // Where along the chain each joint sits, from 0 to 1.
    static auto GetPlaces( const SkeletonPose &rest, const eastl::vector<i32> &joints ) -> eastl::vector<f32> {
        eastl::vector<f32> places( joints.size() );

        for ( usize index{ 1 }; index < joints.size(); ++index ) {
            places[index] = places[index - 1] + glm::distance( rest.GetModel( joints[index - 1] ).mPosition, rest.GetModel( joints[index] ).mPosition );
        }

        const auto length{ places.back() };

        for ( auto &place: places ) {
            place = length > kTiny ? place / length : 0.0f;
        }

        return places;
    }

    static auto GetRest( const Skeleton &skeleton ) -> SkeletonPose {
        return SkeletonPose{ *skeleton.GetOzzSkeleton(), GetRestPose( *skeleton.GetOzzSkeleton() ) };
    }

    static auto GetFacing( const Skeleton &skeleton, const SkeletonPose &rest ) -> float3 {
        const auto person{ Humanoid::Find( skeleton ) };
        return person ? person->GetFacing( rest ) : kUsualFacing;
    }

    // The way the bone after @p index points at rest; the last joint points as the one before it.
    static auto GetDirection( const SkeletonPose &rest, const eastl::vector<i32> &joints, const usize index ) -> float3 {
        if ( joints.size() < 2 ) {
            return {};
        }

        const auto first{ eastl::min( index, joints.size() - 2 ) };
        const auto way{ rest.GetModel( joints[first + 1] ).mPosition - rest.GetModel( joints[first] ).mPosition };
        const auto length{ glm::length( way ) };
        return length > kTiny ? way / length : float3{};
    }

    // Whether the last joint is an ankle: what hangs from it goes another way than the chain.
    static auto IsBentAtTip( const SkeletonPose &rest, const eastl::vector<i32> &joints ) -> bool {
        const auto along{ GetDirection( rest, joints, joints.size() ) };
        const auto tip{ joints.back() };

        for ( i32 child{ tip + 1 }; child < static_cast<i32>( rest.GetJointCount() ); ++child ) {
            const auto way{ rest.GetModel( child ).mPosition - rest.GetModel( tip ).mPosition };

            if ( rest.GetParent( child ) == tip && glm::length( way ) > kTiny ) {
                return glm::dot( along, glm::normalize( way ) ) < kInLine;
            }
        }

        return false;
    }

    Retargeter::Retargeter( const Skeleton &source, const AnimationRig &sourceRig, const Skeleton &target, const AnimationRig &targetRig )
        : mSource{ source },
          mTarget{ target } {
        const auto from{ GetRest( source ) };
        const auto to{ GetRest( target ) };
        mTurn = glm::rotation( GetFacing( source, from ), GetFacing( target, to ) );

        mSourceHips = source.ResolveJoint( sourceRig.mHips );
        mTargetHips = target.ResolveJoint( targetRig.mHips );

        if ( mSourceHips != kInvalidJointID && mTargetHips != kInvalidJointID ) {
            mSourceRest = from.GetModel( mSourceHips ).mPosition;
            mTargetRest = to.GetModel( mTargetHips ).mPosition;
            mScale = mSourceRest.y > kTiny ? mTargetRest.y / mSourceRest.y : 1.0f;
            mLinks.push_back( {
                .mTarget = mTargetHips,
                .mFrom = mSourceHips,
                .mTo = mSourceHips,
                .mFromRest = glm::inverse( from.GetModel( mSourceHips ).mRotation ),
                .mToRest = glm::inverse( from.GetModel( mSourceHips ).mRotation ),
                .mTargetRest = to.GetModel( mTargetHips ).mRotation,
            } );
        }

        for ( const auto &chain: targetRig.mChains ) {
            const auto *other{ sourceRig.FindChain( chain.mName ) };
            const auto targets{ GetJoints( target, chain ) };
            const auto sources{ other ? GetJoints( source, *other ) : eastl::vector<i32>{} };

            if ( targets.empty() || sources.empty() ) {
                continue;
            }

            const auto targetPlaces{ GetPlaces( to, targets ) };
            const auto sourcePlaces{ GetPlaces( from, sources ) };
            // Both feet rest flat, however far apart the legs stand; a hand follows its arm.
            const auto flat{ IsBentAtTip( to, targets ) && IsBentAtTip( from, sources ) };

            for ( usize index{}; index < targets.size(); ++index ) {
                const auto joint{ targets[index] };
                const auto known{ eastl::any_of( mLinks.begin(), mLinks.end(), [joint]( const Link &link ) {
                    return link.mTarget == joint;
                } ) };

                if ( known ) {
                    continue;
                }

                usize next{};

                while ( next + 1 < sources.size() && sourcePlaces[next] < targetPlaces[index] - kTiny ) {
                    ++next;
                }

                // Equally long chains go joint by joint; bones of other proportions still pair up.
                if ( sources.size() == targets.size() ) {
                    next = index;
                }

                const auto last{ next > 0 && sources.size() != targets.size() ? next - 1 : next };
                const auto gap{ sourcePlaces[next] - sourcePlaces[last] };

                // Turns the target's bone so that it points where the source's does at rest.
                const auto wanted{ mTurn * GetDirection( from, sources, eastl::min( next, sources.size() - 1 ) ) };
                const auto now{ GetDirection( to, targets, index ) };
                const auto keeps{ flat && index + 1 == targets.size() };
                const auto align{ !keeps && glm::dot( wanted, wanted ) > kTiny && glm::dot( now, now ) > kTiny ? glm::rotation( now, wanted ) : quat{ 1.0f, 0.0f, 0.0f, 0.0f } };

                mLinks.push_back( {
                    .mTarget = joint,
                    .mFrom = sources[last],
                    .mTo = sources[next],
                    .mShare = gap > kTiny ? glm::clamp( ( targetPlaces[index] - sourcePlaces[last] ) / gap, 0.0f, 1.0f ) : 1.0f,
                    .mFromRest = glm::inverse( from.GetModel( sources[last] ).mRotation ),
                    .mToRest = glm::inverse( from.GetModel( sources[next] ).mRotation ),
                    .mTargetRest = align * to.GetModel( joint ).mRotation,
                } );
            }
        }

        eastl::sort( mLinks.begin(), mLinks.end(), []( const Link &a, const Link &b ) {
            return a.mTarget < b.mTarget;
        } );
    }

    auto Retargeter::IsUseful() const -> bool {
        return !mLinks.empty();
    }

    auto Retargeter::GetScale() const -> f32 {
        return mScale;
    }

    auto Retargeter::Apply( const ConstPoseView source, const PoseView target ) const -> void {
        const auto &skeleton{ *mTarget.GetOzzSkeleton() };
        const SkeletonPose from{ *mSource.GetOzzSkeleton(), source };
        SkeletonPose to{ skeleton, GetRestPose( skeleton ) };
        const auto back{ glm::inverse( mTurn ) };

        for ( const auto &link: mLinks ) {
            // How far the source's joint is turned from its rest pose, in the model's space.
            const auto first{ from.GetModel( link.mFrom ).mRotation * link.mFromRest };
            const auto second{ from.GetModel( link.mTo ).mRotation * link.mToRest };
            const auto turn{ mTurn * glm::slerp( first, second, link.mShare ) * back };
            to.SetRotation( link.mTarget, turn * link.mTargetRest );

            if ( link.mTarget == mTargetHips ) {
                const auto moved{ from.GetModel( mSourceHips ).mPosition - mSourceRest };
                to.SetPosition( mTargetHips, mTargetRest + mTurn * moved * mScale );
            }
        }

        to.Write( target );
    }
}// namespace mikoto::animation
