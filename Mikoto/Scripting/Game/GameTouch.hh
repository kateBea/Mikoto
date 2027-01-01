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

#ifndef MIKOTO_SCRIPTING_GAME_GAME_TOUCH_HH
#define MIKOTO_SCRIPTING_GAME_GAME_TOUCH_HH

#include <Core/Types.hh>

#include <Platform/TouchInput.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}

namespace mikoto::scripting {

    /** A finger, and where it is in the game's picture, from 0 to 1. */
    struct GameTouch {
        platform::Touch mTouch{};
        core::float2 mViewPosition{};
    };

    /** Where a game is in the window, and what the mouse does there. */
    struct GameTouchArea {
        core::float2 mPosition{}; /**< of the picture's top left corner, in the window's pixels */
        core::float2 mSize{ 1.0f };
        core::float2 mPointer{};  /**< in the picture, from 0 to 1 */
        bool mIsPointerDown{};
        bool mIsPointerNew{};     /**< pressed in this frame, over the picture */
    };

    /**
     * Hands a playing game its fingers: scripts read them ( Input.GetTouch ), and the sticks and buttons of its canvases
     * are held by them ( graphics::UpdateCanvasFingers ). Without a finger the mouse takes their place, so that they can
     * be tried on a computer. Call it once a frame, after the canvases had the pointer.
     */
    auto UpdateGameTouch( scene::World &world, const scene::Camera &camera, const GameTouchArea &area ) -> void;

    /** Nobody holds anything anymore: the game ended or lost the input. */
    auto CancelGameTouch() -> void;
}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_GAME_GAME_TOUCH_HH
