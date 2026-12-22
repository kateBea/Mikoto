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


#ifndef MIKOTO_SCRIPTING_GAME_GAME_UI_INPUT_HH
#define MIKOTO_SCRIPTING_GAME_GAME_UI_INPUT_HH

#include <EASTL/array.h>

#include <Core/Types.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::scripting {

    /** Menu navigation for a playing game: the keyboard and the first gamepad drive
     * the world's canvases, in editor Play and in the runtime alike.
     *
     * Keyboard: Tab and Shift+Tab, the arrows, Enter or Space, Escape, Home and End.
     * Gamepad: the D-pad or left stick, South ( A ) activates, East ( B ) cancels, the shoulders
     * step through the controls. Held directions repeat, as menus do.
     */
    class GameUiInput final {
    public:
        auto Reset() -> void;
        auto Update( scene::World &world, core::f32 deltaTime ) -> void;

    private:
        // [Internal types]
        struct Held {
            bool mDown{};
            core::f32 mRepeatIn{};
        };

        static constexpr core::usize kActionCount{ 10 };

    private:
        eastl::array<Held, kActionCount> mHeld{};
    };

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_GAME_GAME_UI_INPUT_HH
