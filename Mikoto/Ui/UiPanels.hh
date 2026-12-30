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

#ifndef MIKOTO_UI_UI_PANELS_HH
#define MIKOTO_UI_UI_PANELS_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Ui/UiTypes.hh>

namespace mikoto::scene {
    class Camera;
    class World;
    struct UiDocumentComponent;
}// namespace mikoto::scene

namespace mikoto::ui {

    /** A world panel's pixels to the world ( camera-relative, as transforms are published ): the
     * panel is centred on its actor in the actor's XY plane, facing +Z, with pixel 0, 0 at its
     * top left. */
    MKT_NODISCARD auto GetPanelModel( const scene::UiDocumentComponent &panel, const core::float4x4 &actorWorld ) -> core::float4x4;

    /** Where a view's pointer fell among world panels. */
    struct UiPanelPointer {
        bool mOverPanel{};   /**< a panel is under it: it took the keyboard, not the screen documents */
        bool mOverElement{}; /**< something on that panel is: the game skips the click */
        bool mIsTyping{};    /**< a text field of some panel has the keyboard, wherever the pointer is */
    };

    /** Gives a world's interactive panels the pointer of a view: the nearest panel under the ray
     * through uv ( 0..1 over the view's image ) gets it, the others see it leave. The keyboard goes
     * to the panel whose text field was clicked, until a click beside that panel, and otherwise to
     * the one under the pointer. Feed panels before the view's screen documents. */
    auto FeedPanelInput( scene::World &world, const scene::Camera &camera, core::float2 uv, const UiInputFrame &view ) -> UiPanelPointer;

    /** What the UI took of a view's input this frame. */
    struct UiViewInput {
        bool mPointer{}; /**< an element is under the pointer ( or dragged ): the game skips clicks */
        bool mKeyboard{}; /**< a text field is typing: the game skips keys */
    };

    /** A game view's input, once per frame before its world updates: the screen documents first
     * ( they draw on top ), then the world's panels under what the screen left. The keys go to
     * a text field that is being typed into, else to the panel under the pointer, else to the screen. */
    auto FeedViewInput( scene::World *world, const scene::Camera *camera, const UiInputFrame &view ) -> UiViewInput;

}// namespace mikoto::ui

#endif// MIKOTO_UI_UI_PANELS_HH
