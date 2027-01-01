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

#ifndef MIKOTO_SCRIPTING_GAME_CONTROLS_HH
#define MIKOTO_SCRIPTING_GAME_CONTROLS_HH

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Platform/InputActions.hh>

namespace mikoto::scripting {

    /**
     * What the player chose for the project's input actions, for a menu where keys are changed. Scripts use it through
     * the Controls API. It is saved with the player's other settings ( GameSettings ), and only actions that the player
     * changed: the others follow the project.
     */
    class GameControls final {
    public:
        /** At the start of a game: the input system has the project's actions then. Call it before GameSettings::Load. */
        static auto Begin() -> void;
        /** At its end: the input system gets the project's actions back. */
        static auto End() -> void;

        /** Once in each frame of a game, before anything reads its input. */
        static auto Update() -> void;

        /**
         * Waits for the next key or button, which takes the place of a binding. Escape and CancelRebind leave it as it was.
         * @param binding One after the last adds one.
         * @param isNegative Whether one that is added pushes the action to -1.
         * @return False for an action or a binding that isn't there.
         */
        static auto Rebind( eastl::string_view action, core::usize binding, bool isNegative = false ) -> bool;
        static auto CancelRebind() -> void;

        static auto Remove( eastl::string_view action, core::usize binding ) -> bool;
        static auto Reset( eastl::string_view action ) -> void;
        static auto ResetAll() -> void;

        static auto Serialize( yaml::Emitter &out ) -> void;
        /** Takes what was saved. Actions that the project doesn't have anymore are dropped. */
        static auto Deserialize( const yaml::Node &node ) -> void;

        /** Whether it waits, or what was pressed is still held. Games and menus read no input meanwhile. */
        MKT_NODISCARD static auto IsRebinding() -> bool;

        /** All actions, as the game has them now. */
        MKT_NODISCARD static auto GetActions() -> eastl::span<const platform::InputAction>;
        MKT_NODISCARD static auto FindAction( eastl::string_view name ) -> const platform::InputAction *;

        /** Another action that the same key or button belongs to; empty if there is none. */
        MKT_NODISCARD static auto FindOther( eastl::string_view action, core::usize binding ) -> eastl::string;

    private:
        // [Internal usage]
        static auto Change( platform::InputAction action ) -> void;
        static auto Apply() -> void;
    };
}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_GAME_CONTROLS_HH
