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
#include <EASTL/optional.h>

#include <glm/glm.hpp>

#include <Animation/HeadBinding.hh>
#include <Animation/Humanoid.hh>

namespace mikoto::animation {

    using namespace mikoto::core;

    static constexpr f32 kShortestAxis{ 1.0e-5f };

    static auto FindInSkin( const MeshSkinBinding &skin, const i32 joint ) -> i32 {
        const auto found{ eastl::find_if( skin.mJoints.begin(), skin.mJoints.end(),
            [joint]( const SkinJointBinding &binding ) { return static_cast<i32>( binding.mSkeletonJoint ) == joint; } ) };
        return found != skin.mJoints.end() ? static_cast<i32>( found - skin.mJoints.begin() ) : kInvalidJointID;
    }

    // Where a joint is in the mesh as it was modeled.
    static auto GetModeledPlace( const MeshSkinBinding &skin, const i32 joint ) -> eastl::optional<float3> {
        const auto index{ FindInSkin( skin, joint ) };

        if ( index == kInvalidJointID ) {
            return {};
        }

        return float3{ glm::inverse( skin.mJoints[index].mInverseBind )[3] };
    }

    auto FindHead( const MeshSkinBinding &skin, const Skeleton &skeleton ) -> HeadBinding {
        const auto person{ Humanoid::Find( skeleton ) };
        const auto joint{ person ? person->mHead : Humanoid::FindHead( skeleton ) };
        HeadBinding head{ .mJoint = FindInSkin( skin, joint ) };

        if ( !person ) {
            return head;
        }

        const auto top{ GetModeledPlace( skin, person->mHead ) };
        const auto hips{ GetModeledPlace( skin, person->mHips ) };
        const auto left{ GetModeledPlace( skin, person->mLegs[static_cast<usize>( BodySide::eLeft )].mUpper ) };
        const auto right{ GetModeledPlace( skin, person->mLegs[static_cast<usize>( BodySide::eRight )].mUpper ) };

        if ( !top || !hips || !left || !right ) {
            return head;
        }

        // Its left is at +X when it looks along +Z.
        const auto up{ *top - *hips };
        const auto forward{ glm::cross( *left - *right, up ) };

        if ( glm::length( up ) > kShortestAxis && glm::length( forward ) > kShortestAxis * kShortestAxis ) {
            head.mUp = glm::normalize( up );
            head.mForward = glm::normalize( forward );
        }

        return head;
    }
}// namespace mikoto::animation
