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

#ifndef MIKOTO_ANIMATION_ANIMATION_WORLD_HH
#define MIKOTO_ANIMATION_ANIMATION_WORLD_HH

#include <atomic>

#include <ankerl/unordered_dense.h>

#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <taskflow/taskflow.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Assets/AssetModel.hh>

#include <Animation/Animator.hh>

namespace mikoto::animation {

    /** Names one animator within its AnimationWorld. Zero is never a valid animator. */
    using AnimatorID = core::u64;

    inline constexpr AnimatorID kInvalidAnimatorID{ 0 };

    /** The animators of one scene world. The world owns it and updates it in its animation
     * phase, so animation always samples before physics drives ragdolls from the pose and
     * before rendering reads the final matrices. IDs are local to this world.
     */
    class AnimationWorld {
    public:
        AnimationWorld() = default;

        AnimationWorld( const AnimationWorld & ) = delete;

        auto operator=( const AnimationWorld & ) -> AnimationWorld & = delete;

        auto Clear() -> void;
        auto Destroy( AnimatorID id ) -> void;

        /** Samples every animator that is not suspended, in parallel batches for large populations. */
        auto Update( core::f32 deltaTime ) -> void;

        /** Creates an animator for a model with an armature; returns kInvalidAnimatorID otherwise. */
        MKT_NODISCARD auto Create( asset::ModelHandle model ) -> AnimatorID;

        MKT_NODISCARD auto Find( AnimatorID id ) -> Animator *;
        MKT_NODISCARD auto GetAnimatorCount() const -> core::usize;
        MKT_NODISCARD auto Find( AnimatorID id ) const -> const Animator *;

        ~AnimationWorld() = default;

    private:
        // [Internal usage]
        auto UpdateBatches() -> void;

    private:
        AnimatorID mNextID{ kInvalidAnimatorID + 1 };

        // Boxed so animator addresses stay stable when the table grows or compacts.
        ankerl::unordered_dense::map<AnimatorID, eastl::unique_ptr<Animator>> mAnimators{};

        eastl::vector<Animator *> mUpdateList{};
        std::atomic<core::usize> mNextUpdate{};
        core::f32 mUpdateDelta{};
        core::usize mUpdateTaskCount{};
        tf::Taskflow mUpdateTasks{};
    };

}// namespace mikoto::animation

#endif// MIKOTO_ANIMATION_ANIMATION_WORLD_HH
