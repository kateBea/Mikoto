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

#ifndef MIKOTO_PANELS_SCRIPT_GRAPH_PANEL_HH
#define MIKOTO_PANELS_SCRIPT_GRAPH_PANEL_HH

#include <Assets/AssetLoadRegistry.hh>
#include <Assets/AssetScriptSource.hh>

#include <Scripting/ScriptGraph.hh>

#include <ImGui/TextEditor.hh>
#include <ImGui/GraphEditor.hh>

#include <Application/UndoGestureTracker.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Script Graph panel is made with. */
    struct ScriptGraphPanelCreateInfo {
        EditorState* mState{};
        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** Edits script graphs and shows the Lua they become. */
    class ScriptGraphPanel final : public Panel {
    public:
        explicit ScriptGraphPanel( const ScriptGraphPanelCreateInfo& info );

        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        // [Internal types]

        // The graph as text with its file: one undo step per finished edit.
        struct UndoState {
            filesystem::Path mPath{};
            eastl::string mText{};

            MKT_NODISCARD friend auto operator==( const UndoState& left, const UndoState& right ) -> bool {
                return left.mPath.GetPath() == right.mPath.GetPath() && left.mText == right.mText;
            }
        };

    private:
        // [Internal usage]
        auto DrawGraph() -> void;
        auto DrawWorkspace() -> void;
        auto DrawCodePreview() -> void;
        auto Open( const filesystem::Path& requested = {} ) -> void;

        auto Compile() -> void;
        auto DrawNodeSearch() -> bool;
        auto ApplyToSelected() -> void;
        auto Save( bool saveAs = false ) -> void;
        auto ApplyUndoState( const UndoState& state ) -> void;

        MKT_NODISCARD auto CaptureUndoState() const -> UndoState;

    private:
        EditorState* mState{};
        filesystem::Path mPath{};
        filesystem::Path mPendingPath{};
        bool mConfirmOpen{};

        scripting::ScriptGraph mGraph{};
        scripting::ScriptGraphCompiler mCompiler{};

        // Results of the last build and of the code preview.
        scripting::ScriptCompileResult mResult{};
        scripting::ScriptCompileResult mPreviewResult{};

        // The generated code on show.
        imgui::TextEditor mGeneratedCode{};
        bool mShowCodePreview{};
        bool mCodePreviewDirty{ true };

        imgui::NodeEditorContext mContext{};
        imgui::GraphNodeSearch mNodeSearch{};
        eastl::string mMessage{};
        bool mRestore{ true };
        bool mFit{ true };

        bool mDirty{};
        UndoGestureTracker<UndoState> mUndoGesture{};
    };
}// namespace mikoto::editor

#endif // MIKOTO_PANELS_SCRIPT_GRAPH_PANEL_HH

