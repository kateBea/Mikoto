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

#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <Application/SceneUndo.hh>
#include <Application/UndoGestureTracker.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Panels/Panel.hh>

#include <Renderer/Core/Light.hh>
#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>

namespace mikoto::editor {

    struct EditorState;
    class SettingsForm;

    /** What the Lighting panel is made with. */
    struct LightingPanelCreateInfo {
        EditorState *mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** The scene's sky with the light from it, and all its lights in one list. */
    class LightingPanel final : public Panel {
    public:
        explicit LightingPanel( const LightingPanelCreateInfo &info );

        auto OnRender( float timeStep ) -> void override;

        ~LightingPanel() override = default;

    private:
        // [Internal types]

        /** A line of the list. */
        struct LightRow {
            core::u64 mActor{};
            eastl::string mName{};
        };

        /** Lights that are measured in the same unit. */
        enum class LightGroup : core::u8 {
            eSuns,
            eLamps,
            eAreas,
            eCount,
        };

        static constexpr core::usize kLightGroupCount{ static_cast<core::usize>( LightGroup::eCount ) };

    private:
        // [Internal usage]

        // The sky.
        auto DrawSkyPage() -> void;
        auto DrawSky( scene::Actor &actor ) -> void;
        auto DrawSunPicture() -> void;
        auto DrawSun() -> void;
        auto DrawSunChoice( SettingsForm &form, renderer::AtmosphereSettings &settings ) -> void;
        auto DrawAir() -> void;
        auto ApplyAtmosphere( const renderer::AtmosphereSettings &settings ) -> void;

        // The lights.
        auto DrawLightsPage() -> void;
        auto DrawLightHeader() -> void;
        auto DrawLightGroup( const eastl::vector<LightRow> &lights ) -> void;
        auto DrawLight( const LightRow &row ) -> void;
        auto DrawIntensity( renderer::LightType type, renderer::LightObject &light ) -> void;
        auto RefreshLights() -> void;
        MKT_NODISCARD static auto GetLightGroup( renderer::LightType type ) -> LightGroup;

    private:
        EditorState *mEditorState{};
        core::usize mPage{};

        // The Sky Light and the sun shown last, whose edits are undo steps.
        eastl::array<core::u64, 2> mSkyActors{};
        UndoGestureTracker<ActorSnapshot> mUndoGesture{};

        // The lists, by group. Reading them each frame would cost too much in scenes with thousands of lights.
        eastl::array<eastl::vector<LightRow>, kLightGroupCount> mLights{};
        core::usize mLightCount{};
        core::usize mLitCount{};
        core::f64 mRefreshTime{};
        ImGuiTextFilter mSearch{};

        // The light under the mouse or the one that is held, whose edits are undo steps.
        core::u64 mTouchedLight{};
        core::u64 mSun{};
        UndoGestureTracker<ActorSnapshot> mLightGesture{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_LIGHTING_PANEL_HH
