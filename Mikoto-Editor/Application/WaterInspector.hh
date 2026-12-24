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

#ifndef MIKOTO_EDITOR_APPLICATION_WATER_INSPECTOR_HH
#define MIKOTO_EDITOR_APPLICATION_WATER_INSPECTOR_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/Actor.hh>
#include <Scene/Components/DryAreaComponent.hh>
#include <Scene/Components/EnvironmentComponents.hh>

namespace mikoto::editor {
    class BackgroundTasks;
    struct EditorState;

    /** The Inspector's sections about water, and what the Water panel shares with them. */
    class WaterInspector final {
    public:
        /** The surface's look: colour, light, foam, shore, underwater, reflections and geometry. */
        static auto DrawSurface( EditorState &state, scene::Actor &actor ) -> void;

        /** The waves, with the sea states. */
        static auto DrawSimulation( scene::WaterSimulationComponent &water ) -> void;

        static auto DrawInteractor( scene::WaterInteractorComponent &interactor ) -> void;
        static auto DrawRiver( EditorState &state, BackgroundTasks &tasks, scene::Actor &actor ) -> void;
        static auto DrawDryArea( scene::DryAreaComponent &area ) -> void;

        /** A button for each sea state, and the state files. @param seconds How long the change takes. */
        static auto DrawSeaStates( scene::WaterSimulationComponent &water, core::f32 seconds ) -> void;

        /** What the surface shows instead of its shading. */
        static auto DrawDebugView( scene::WaterRenderComponent &water ) -> void;
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_WATER_INSPECTOR_HH
