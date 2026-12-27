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

#ifndef MIKOTO_PANELS_LIGHTING_PANEL_HH
#define MIKOTO_PANELS_LIGHTING_PANEL_HH

#include <Application/SceneUndo.hh>
#include <Application/UndoGestureTracker.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/Types.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {

    struct EditorState;

    /** What the Lighting panel is made with. */
    struct LightingPanelCreateInfo {
        EditorState* mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** The scene's sky and the light from it. */
    class LightingPanel final : public Panel {
    public:
        explicit LightingPanel( const LightingPanelCreateInfo& info );

        auto OnRender( float timeStep ) -> void override;

        ~LightingPanel() override = default;

    private:
        // [Internal usage]
        auto DrawAtmosphere() -> void;
        auto DrawEnvironment() -> void;
        auto DrawSky( scene::Actor &actor ) -> void;

    private:
        EditorState* mEditorState{};

        // The Sky Light shown last, whose edits are undo steps.
        core::u64 mSkyActor{};
        UndoGestureTracker<ActorSnapshot> mUndoGesture{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_LIGHTING_PANEL_HH

