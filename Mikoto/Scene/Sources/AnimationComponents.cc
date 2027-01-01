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

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Core/SceneRenderer.hh>

#include <Scene/Components/AnimationComponents.hh>
#include <Scene/Actor.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    AnimatorComponent::AnimatorComponent( core::u64 ID )
        : mAnimatorID{ ID } {
    }

    auto AnimatorComponent::SetAnimatorID( core::u64 ID ) -> void {
        MKT_BEGIN_PROFILER();
        mAnimatorID = ID;
    }

    auto AnimatorComponent::GetAnimatorID() const -> core::u64 {
        MKT_BEGIN_PROFILER();
        return mAnimatorID;
    }

    auto AnimatorComponent::SetGoal( const AnimatorGoal &goal ) -> void {
        const auto found{ eastl::find_if( mGoals.begin(), mGoals.end(), [&goal]( const AnimatorGoal &other ) {
            return other.mName == goal.mName;
        } ) };

        if ( found == mGoals.end() ) {
            mGoals.push_back( goal );
        }
        else {
            *found = goal;
        }
    }

    auto AnimatorComponent::RemoveGoal( eastl::string_view name ) -> void {
        eastl::erase_if( mGoals, [name]( const AnimatorGoal &goal ) {
            return name == eastl::string_view{ goal.mName };
        } );
    }

    auto AnimatorComponent::SetRootMotion( bool moves ) -> void {
        mRootMotion = moves;
    }

    auto AnimatorComponent::HasRootMotion() const -> bool {
        return mRootMotion;
    }

    auto AnimatorComponent::GetGoals() const -> const eastl::vector<AnimatorGoal> & {
        return mGoals;
    }

    SkinnedMeshRenderer::SkinnedMeshRenderer( core::u64 ID )
        : mAnimatorID{ ID } {
    }

    auto SkinnedMeshRenderer::SetAnimatorID( core::u64 id ) -> void {
        mAnimatorID = id;
    }

    auto SkinnedMeshRenderer::GetAnimatorID() const -> core::u64 {
        return mAnimatorID;
    }
}// namespace mikoto::scene
