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

#ifndef MIKOTO_PANELS_SETTINGS_PANEL_HH
#define MIKOTO_PANELS_SETTINGS_PANEL_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <EASTL/string.h>

#include <Application/UndoGestureTracker.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {

    struct EditorState;

    /** What the Settings panel is made with. */
    struct SettingsPanelCreateInfo {
        EditorState* mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** The editor camera's lens and how it moves. */
    class SettingsPanel final : public Panel {
    public:
        explicit SettingsPanel( const SettingsPanelCreateInfo& data );

        auto OnRender( float timeStep ) -> void override;

    private:
        // [Internal usage]
        auto DrawLens() -> void;
        auto DrawView() -> void;
        auto DrawDisplay() -> void;
        auto DrawNavigation() -> void;

        static auto Property( core::cstr label ) -> void;
        static auto BeginProperties( core::cstr id ) -> bool;

    private:
        EditorState* mEditorState{};

        // One undo step per finished edit of the project's editor settings.
        UndoGestureTracker<eastl::string> mUndoGesture{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_SETTINGS_PANEL_HH

