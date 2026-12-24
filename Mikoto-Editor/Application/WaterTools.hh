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

#ifndef MIKOTO_EDITOR_APPLICATION_WATER_TOOLS_HH
#define MIKOTO_EDITOR_APPLICATION_WATER_TOOLS_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/Actor.hh>
#include <Scene/Components/RiverComponent.hh>

namespace mikoto::editor {
    class BackgroundTasks;
    struct EditorState;

    /** Drops that fly off the breaking crests around the camera, as a child of @p water. */
    auto AddSeaSpray( EditorState &state, scene::Actor &water ) -> void;

    /** The feet of a river's falls: where it stops dropping steeply. */
    MKT_NODISCARD auto FindFalls( const scene::RiverCourse &course ) -> eastl::vector<scene::RiverSection>;

    /** Mist at the foot of every fall of a river. */
    auto AddFallMist( EditorState &state, scene::Actor &river ) -> void;

    /** Cuts the river's bed into the terrain it starts on, as an edit layer that follows the spline;
     * if the terrain has one already, it takes over the river's width and depth. */
    auto CarveRiverBed( EditorState &state, scene::Actor &river ) -> void;

    /** Simulates how the river flows over its ground, on a worker, and gives it the result. */
    auto BakeRiver( EditorState &state, BackgroundTasks &tasks, scene::Actor &river ) -> void;

    /** Whether the river is being baked. */
    MKT_NODISCARD auto IsBakingRiver( const BackgroundTasks &tasks, const scene::Actor &river ) -> bool;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_WATER_TOOLS_HH
