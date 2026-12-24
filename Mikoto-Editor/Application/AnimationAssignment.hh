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

#ifndef MIKOTO_APPLICATION_ANIMATION_ASSIGNMENT_HH
#define MIKOTO_APPLICATION_ANIMATION_ASSIGNMENT_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Assets/AssetAnimation.hh>
#include <Scene/World.hh>

namespace mikoto::animation {
    class Animator;
}

namespace mikoto::editor {

    struct EditorState;

    inline constexpr core::cstr kAnimationDragPayload{ "CONTENT_BROWSER_TEXT_ANIMATION" };

    /** Find this actor's animator, or the unique animator in its hierarchy.
     * @param world World containing the actor.
     * @param actorID Persistent actor ID, including model/prefab roots.
     * @return Animator ID, or zero when absent or the hierarchy has several animators.
     */
    MKT_NODISCARD auto GetActorAnimatorID( scene::World &world, core::u64 actorID ) -> core::u64;

    /** Resolve the actor's current animator without retaining its instance.
     * @param world World containing the actor.
     * @param actorID Persistent actor ID.
     * @return Borrowed animator, or nullptr when no unique animator is available.
     */
    MKT_NODISCARD auto GetActorAnimator( scene::World &world, core::u64 actorID ) -> animation::Animator *;

    /** A clip that an animator gets once it is loaded. */
    struct PendingAnimationAssignment {
        scene::WorldHandle mWorld{};
        core::u64 mActorID{};
        core::u64 mAnimatorID{};
        filesystem::Path mPath{};
        asset::AssetHandle<asset::Animation> mRequest{};
    };

    /** Editor-only loading interests; assignment and actor resolution stay on the main thread. */
    class AnimationAssignments final {
    public:
        auto SetMessage( eastl::string_view message ) -> void;
        auto Update( EditorState &state, bool &dirty ) -> void;
        auto Queue( scene::World &world, core::u64 actorID, const filesystem::Path &path ) -> void;

        /** Read the latest assignment status.
         * @return Borrowed text, valid until the next status change or destruction.
         */
        MKT_NODISCARD auto GetMessage() const -> eastl::string_view;

    private:
        eastl::vector<PendingAnimationAssignment> mPending{};
        eastl::string mMessage{};
    };

    /** Call AcceptActorAnimationDrop inside an active ImGui drag target. */
    auto ApplyActorAnimationDrop( EditorState &state, core::u64 actorID, const filesystem::Path &path ) -> void;
    auto AcceptActorAnimationDrop( EditorState &state, core::u64 actorID ) -> void;
    auto DrawActorAnimationSlot( EditorState &state, core::u64 actorID ) -> void;
}

#endif// MIKOTO_APPLICATION_ANIMATION_ASSIGNMENT_HH
