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

#ifndef MIKOTO_PANELS_SIMULATION_SETTINGS_PANEL_HH
#define MIKOTO_PANELS_SIMULATION_SETTINGS_PANEL_HH

#include <Application/PhysicsRecorder.hh>

#include <Panels/Panel.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::physics {
    class PhysicsSceneBridge;
}

namespace mikoto::editor {
    struct EditorState;

    /** What the Simulation Settings panel is made with. */
    struct SimulationSettingsPanelCreateInfo {
        EditorState* mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** The scene's physics settings. */
    class SimulationSettingsPanel final : public Panel {
    public:
        explicit SimulationSettingsPanel( const SimulationSettingsPanelCreateInfo& info );

        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        // [Internal usage]
        auto DrawPhysicsEngine( scene::World &scene, const physics::PhysicsSceneBridge *physics ) -> void;

    private:
        EditorState* mState{};
        PhysicsRecorder mRecorder{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_SIMULATION_SETTINGS_PANEL_HH
