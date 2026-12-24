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

#ifndef MIKOTO_PANELS_HISTORY_PANEL_HH
#define MIKOTO_PANELS_HISTORY_PANEL_HH

#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {

    struct EditorState;

    /** What the History panel is made with. */
    struct HistoryPanelCreateInfo {
        EditorState *mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /**
     * The editor's undo history: every step with the document it changed.
     * Clicking a step undoes or redoes up to it; steps that can be redone are dimmed.
     * Like Qt's QUndoView: https://doc.qt.io/qt-6/qundoview.html
     */
    class HistoryPanel final : public Panel {
    public:
        explicit HistoryPanel( const HistoryPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

        ~HistoryPanel() override = default;

    private:
        EditorState *mEditorState{};

        // Scrolls to the current step once after it moves.
        core::usize mShownIndex{ ~core::usize{} };
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_HISTORY_PANEL_HH
