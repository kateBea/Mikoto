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

#ifndef MIKOTO_SCRIPTING_GAME_GAME_CURSOR_HH
#define MIKOTO_SCRIPTING_GAME_GAME_CURSOR_HH

#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Platform/Window.hh>

namespace mikoto::scripting {

    /** Where the game keeps the cursor. */
    enum class GameCursorLock : core::u8 {
        eNone,
        eLocked, /**< in the middle of the game: only its movement counts */
        eConfined, /**< inside the game */
    };

    /** What scripts want of the cursor ( Cursor.Visible, Cursor.LockState ), and how the window follows.
     *
     * The window only follows while the game holds the cursor: in the editor, while the game view has
     * the keyboard.
     */
    class GameCursor final {
    public:
        auto SetVisible( bool isVisible ) -> void;
        auto SetLock( GameCursorLock lock ) -> void;

        /** Once a frame: the window does what scripts want, or lets the cursor go.
         * @param area The game's part of the window.
         */
        auto Update( platform::IWindow &window, const platform::WindowArea &area, bool isHeld ) -> void;

        /** The game is over: the cursor is free and visible, and scripts want nothing of it. */
        auto End( platform::IWindow &window ) -> void;

        MKT_NODISCARD auto IsVisible() const -> bool;
        MKT_NODISCARD auto GetLock() const -> GameCursorLock;

        /** Whether the window keeps the cursor in the middle of the game now. */
        MKT_NODISCARD auto IsLocked() const -> bool;

    private:
        bool mIsVisible{ true };
        GameCursorLock mLock{ GameCursorLock::eNone };

        // What the window does now.
        platform::CursorMode mMode{ platform::CursorMode::eNormal };
        eastl::optional<platform::WindowArea> mArea{};
    };

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_GAME_GAME_CURSOR_HH
