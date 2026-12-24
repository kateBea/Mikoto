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

#ifndef MIKOTO_EDITOR_WATER_PANEL_HH
#define MIKOTO_EDITOR_WATER_PANEL_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Application/SceneUndo.hh>
#include <Application/UndoGestureTracker.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Panels/Panel.hh>

#include <Scene/Actor.hh>
#include <Scene/World.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Water panel is made with. */
    struct WaterPanelCreateInfo {
        EditorState *mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** The waters of the scene, side by side: their sea states, how the waves stand now, and what the
     * surface shows. The Inspector has the settings themselves. */
    class WaterPanel final : public Panel {
    public:
        explicit WaterPanel( const WaterPanelCreateInfo &info );

        auto OnRender( float timeStep ) -> void override;

    private:
        // [Internal usage]
        /** The scene's waters; returns the selected one, or null. */
        MKT_NODISCARD auto DrawWaters( scene::World &world ) -> scene::Actor *;
        auto DrawStates( scene::Actor &water ) -> void;

        /** The heights along a line with the wind, as they are now. */
        auto DrawProfile( const scene::World &world, const scene::Actor &water ) -> void;

    private:
        EditorState *mEditorState{};
        UndoGestureTracker<ActorSnapshot> mUndoGesture{};
        core::u64 mUndoActor{};

        core::f32 mBlendSeconds{ 5.0f };
        core::f32 mProfileLength{ 200.0f };// Metres.

        // Reused from frame to frame.
        eastl::vector<core::f32> mDistances{};
        eastl::vector<core::f32> mHeights{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_WATER_PANEL_HH
