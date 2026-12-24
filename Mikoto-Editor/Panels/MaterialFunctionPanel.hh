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

#ifndef MIKOTO_PANELS_MATERIAL_FUNCTION_PANEL_HH
#define MIKOTO_PANELS_MATERIAL_FUNCTION_PANEL_HH

#include <EASTL/string.h>

#include <Filesystem/Path.hh>

#include <Material/Graph/MaterialGraphState.hh>

#include <Application/MaterialGraphEditor.hh>

#include <Application/UndoGestureTracker.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Material Function panel is made with. */
    struct MaterialFunctionPanelCreateInfo {
        EditorState *mState{};
        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** Edits material function files ( .mfunc ): the interface beside the graph canvas. */
    class MaterialFunctionPanel final : public Panel {
    public:
        explicit MaterialFunctionPanel( const MaterialFunctionPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        // [Internal types]

        // The function as text with its file: one undo step per finished edit.
        struct UndoState {
            filesystem::Path mPath{};
            eastl::string mText{};

            MKT_NODISCARD friend auto operator==( const UndoState &left, const UndoState &right ) -> bool {
                return left.mPath.GetPath() == right.mPath.GetPath() && left.mText == right.mText;
            }
        };

    private:
        // [Internal usage]
        auto New() -> void;
        auto Check() -> void;
        auto DrawGraph() -> void;
        auto DrawToolbar() -> void;
        auto DrawDiscardPrompt() -> void;
        auto Save( bool choosePath ) -> void;
        auto Open( const filesystem::Path &path ) -> void;
        auto RequestOpen( const filesystem::Path &path ) -> void;

        auto ApplyUndoState( const UndoState &state ) -> void;

        MKT_NODISCARD auto CaptureUndoState() const -> UndoState;

    private:
        EditorState *mState{};
        material::graph::MaterialGraphState mFunction{ material::graph::MaterialDomain::eSurface };
        MaterialGraphEditor mGraph{};
        filesystem::Path mPath{};

        // Set when an open or new would drop unsaved edits; an empty path means New.
        filesystem::Path mPendingPath{};
        bool mPendingOpen{};

        bool mUnsaved{};
        UndoGestureTracker<UndoState> mUndoGesture{};
        eastl::string mMessage{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_MATERIAL_FUNCTION_PANEL_HH
