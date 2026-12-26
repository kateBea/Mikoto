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

// The messages behaviours get about things that happen around them rather than in the frame's
// own order: focus, hierarchy, visibility, the pointer, joints and finished playback. Each kind
// is looked at only while a running behaviour implements its messages.

#ifndef MIKOTO_SCRIPTING_BEHAVIOUR_EVENTS_HH
#define MIKOTO_SCRIPTING_BEHAVIOUR_EVENTS_HH

#include <EASTL/optional.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/SceneCamera.hh>

#include <Scripting/Behaviour/BehaviourRuntime.hh>

namespace mikoto::scene {
    class Actor;
    class World;
}

namespace mikoto::scripting {

    class BehaviourWorldSystem;

    /** Turns what happens in a world into messages for its scripts, such as OnTriggerEnter or OnMouseDown. */
    class BehaviourEvents final {
    public:
        explicit BehaviourEvents( BehaviourWorldSystem &system );

        /** Forgets what was seen: Play starts or ends. */
        auto Reset() -> void;

        /** Sends what happened since the last frame; before the frame's Update messages. */
        auto Dispatch( scene::World &world ) -> void;

    private:
        // [Internal types]
        using ActorSet = ankerl::unordered_dense::set<core::u64>;

        struct Family {
            core::u64 mParent{};
            core::u64 mChildren{};// a sum of the children's hashed ids, the same in any order

            auto operator==( const Family &other ) const -> bool = default;
        };

        enum class Playback : core::u8 {
            eIdle,
            eActive,  // playing, or paused part of the way
            eFinished,// at its end
        };

    private:
        // [Internal usage]
        auto DispatchFocus() -> void;
        auto DispatchHierarchy( scene::World &world ) -> void;
        auto DispatchVisibility( scene::World &world ) -> void;
        auto DispatchPointer( scene::World &world ) -> void;
        auto DispatchPlayback( scene::World &world ) -> void;
        auto DispatchAnimation( scene::World &world ) -> void;
        auto DispatchSequences( scene::World &world ) -> void;
        auto DispatchJointBreaks( scene::World &world ) -> void;
        auto DispatchBreakages( scene::World &world ) -> void;

        /** Sends @p message to the actors whose playback was active and now finished. */
        template<typename GetPlayback>
        auto DispatchFinished( scene::World &world, BehaviourMessage message, ActorSet &active, GetPlayback &&getPlayback ) -> void;

        /** The game view of @p world as it is on screen; false without a main camera. */
        auto UpdateView( const scene::World &world ) -> bool;

        /** The actor whose collider is first under the pointer, or 0. */
        MKT_NODISCARD auto FindUnderPointer( scene::World &world ) -> core::u64;

    private:
        BehaviourWorldSystem &mSystem;
        scene::SceneCamera mView{};

        eastl::optional<bool> mFocused{};
        ankerl::unordered_dense::map<core::u64, Family> mFamilies{};
        ActorSet mVisible{};

        // The actor under the pointer, and the one the left button went down on.
        core::u64 mHovered{};
        core::u64 mPressed{};

        // Actors whose playback had not ended when last looked at.
        ActorSet mSounds{};
        ActorSet mVideos{};
        ActorSet mParticles{};
    };

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_BEHAVIOUR_EVENTS_HH
