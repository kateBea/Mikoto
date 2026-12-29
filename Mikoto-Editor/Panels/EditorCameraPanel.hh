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

#ifndef MIKOTO_PANELS_EDITOR_CAMERA_PANEL_HH
#define MIKOTO_PANELS_EDITOR_CAMERA_PANEL_HH

#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Application/UndoGestureTracker.hh>

#include <Panels/Panel.hh>

namespace mikoto::scene {
    class SceneCamera;
}

namespace mikoto::editor {

    struct EditorState;

    /** What the Editor Camera panel is made with. */
    struct EditorCameraPanelCreateInfo {
        EditorState *mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** The editor camera: how it moves, its lens and where it is; and how the window shows its picture. */
    class EditorCameraPanel final : public Panel {
    public:
        explicit EditorCameraPanel( const EditorCameraPanelCreateInfo &info );

        auto OnRender( float timeStep ) -> void override;

    private:
        // [Internal usage]
        auto DrawHeader() -> void;
        auto DrawLens() -> void;

        /** In the bar over the lens. */
        auto DrawPictureChoice() -> void;

        auto DrawNavigation() -> void;
        auto DrawOrbit() -> void;
        auto DrawView() -> void;
        auto DrawDisplay() -> void;

        MKT_NODISCARD auto GetCamera() const -> scene::SceneCamera &;

    private:
        EditorState *mEditorState{};

        // One undo step per finished edit of the project's editor settings.
        UndoGestureTracker<eastl::string> mUndoGesture{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_EDITOR_CAMERA_PANEL_HH
