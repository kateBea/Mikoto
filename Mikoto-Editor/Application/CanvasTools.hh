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

#ifndef MIKOTO_EDITOR_APPLICATION_CANVAS_TOOLS_HH
#define MIKOTO_EDITOR_APPLICATION_CANVAS_TOOLS_HH

#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Graphics/Modules/Gui/Canvas.hh>

namespace mikoto::scene {
    class Actor;
}

namespace mikoto::editor {
    struct EditorState;

    /** How the editor shows a kind of canvas element. */
    struct CanvasElementLook {
        core::cstr mIcon{};
        core::cstr mNameKey{};
    };

    MKT_NODISCARD auto GetCanvasElementLook( graphics::CanvasCommandType type ) -> CanvasElementLook;

    /** Its own name, or else its kind. */
    MKT_NODISCARD auto GetCanvasElementName( const graphics::CanvasCommand &element ) -> eastl::string;

    /** Adds an element with starting values that can be seen. @return Its ID, zero for a parent that isn't there. */
    auto AddCanvasElement( graphics::Canvas &canvas, graphics::CanvasCommandType type, graphics::CanvasElementId parent, const core::float2 &position ) -> graphics::CanvasElementId;

    /** Menu entries for all kinds of elements. @return The element that was added, zero for none. */
    auto DrawAddCanvasElementMenu( graphics::Canvas &canvas, graphics::CanvasElementId parent, const core::float2 &position ) -> graphics::CanvasElementId;

    /** Copies an element with all that is in it, a little beside it. @return The copy. */
    auto DuplicateCanvasElement( graphics::Canvas &canvas, graphics::CanvasElementId id ) -> graphics::CanvasElementId;

    /** Moves an element into @p parent, before @p next; zero is the canvas itself, and the end of the list. */
    auto PlaceCanvasElement( graphics::Canvas &canvas, graphics::CanvasElementId id, graphics::CanvasElementId parent, graphics::CanvasElementId next ) -> void;

    /** Gives an element this rectangle in its parent, whatever its layout is. */
    auto SetCanvasRectangle( graphics::CanvasRectTransform &transform, const graphics::CanvasRect &rectangle, const core::float2 &parentSize ) -> void;

    /** Changes what an element holds on to. It stays where it is. */
    auto SetCanvasAnchors( graphics::CanvasRectTransform &transform, const core::float2 &low, const core::float2 &high, const core::float2 &parentSize ) -> void;

    /** Adds an empty canvas to the scene and selects it. @return Null when the scene doesn't take one. */
    auto CreateCanvas( EditorState &state ) -> scene::Actor *;

    /** Picks an element of the current canvas, whose actor the Inspector then shows. Zero picks none. */
    auto SelectCanvasElement( EditorState &state, graphics::CanvasElementId id ) -> void;

    /** What of a gamepad a button or a stick stands for, and whether it only shows on touch screens: rows of the Inspector. */
    auto DrawCanvasTouchRows( graphics::CanvasCommand &element ) -> void;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_CANVAS_TOOLS_HH
