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

#ifndef MIKOTO_PANELS_RENDERER_PANEL_HH
#define MIKOTO_PANELS_RENDERER_PANEL_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <ImGui/GraphEditor.hh>

#include <EASTL/string.h>

#include <Application/UndoGestureTracker.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Renderer panel is made with. */
    struct RendererPanelCreateInfo {
        EditorState* mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** Which picture of the renderer is shown. */
    enum class PresentTargetType {
        eColor,
        eEmissive,
        eNormals,
        ePosition,
        eDepthPrepass,

        eWireframe,

        eFinalImage,

        eCount,
    };

    /** How the scene is drawn. */
    class RendererPanel final : public Panel {
    public:
        explicit RendererPanel(const RendererPanelCreateInfo& createInfo);

        auto OnRender(float timeStep) -> void override;

        ~RendererPanel() override = default;

    private:
        EditorState* mEditorState{};

        // One undo step per finished edit of the project's editor settings.
        UndoGestureTracker<eastl::string> mUndoGesture{};
        imgui::GraphEditor mGraphEditor{ "Pass Graph" };
        PresentTargetType mPresentTargetType{ PresentTargetType::eFinalImage };
    };
}

#endif// MIKOTO_PANELS_RENDERER_PANEL_HH