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

#ifndef MIKOTO_PANELS_CANVAS_ELEMENTS_PANEL_HH
#define MIKOTO_PANELS_CANVAS_ELEMENTS_PANEL_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Application/EditorState.hh>
#include <Application/SceneUndo.hh>
#include <Application/UndoGestureTracker.hh>

#include <Panels/Panel.hh>

#include <Graphics/Modules/Gui/Canvas.hh>

namespace mikoto::editor {

    /** What the Canvas Elements panel is made with. */
    struct CanvasElementsPanelCreateInfo {
        EditorState *mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** The elements of the current canvas as a tree, the last one in front. */
    class CanvasElementsPanel final : public Panel {
    public:
        explicit CanvasElementsPanel( const CanvasElementsPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        // [Internal types]
        struct Row {
            graphics::CanvasElementId mId{};
            core::u32 mDepth{};
            bool mHasChildren{};
        };

        /** What was chosen while the rows were drawn; carried out after them. */
        struct Request {
            enum class Type : core::u8 {
                eNone,
                eDelete,
                eDuplicate,
                eMove,
            };

            Type mType{};
            graphics::CanvasElementId mId{};
            graphics::CanvasElementId mParent{};
            graphics::CanvasElementId mNext{};
        };

    private:
        // [Internal usage]
        auto DrawContents() -> void;
        auto DrawElements( graphics::Canvas &canvas ) -> void;
        auto DrawRow( graphics::Canvas &canvas, const Row &row ) -> void;
        auto DrawRowMenu( graphics::Canvas &canvas, const Row &row ) -> void;
        auto DrawNameField( graphics::CanvasCommand &element ) -> void;
        auto AcceptElement( const graphics::Canvas &canvas, const Row &row ) -> void;

        auto UpdateKeys() -> void;
        auto StartRename( graphics::CanvasElementId id ) -> void;
        auto CarryOut( graphics::Canvas &canvas ) -> void;

    private:
        EditorState *mState{};

        eastl::vector<Row> mRows{};
        ankerl::unordered_dense::set<graphics::CanvasElementId> mClosed{};
        graphics::CanvasElementId mShownElement{};
        Request mRequest{};

        graphics::CanvasElementId mRenamed{};
        bool mTakesFocus{};
        eastl::string mName{};

        core::u64 mEditedCanvas{};
        UndoGestureTracker<ActorSnapshot> mUndoGesture{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_CANVAS_ELEMENTS_PANEL_HH
