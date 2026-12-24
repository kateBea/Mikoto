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

#ifndef MIKOTO_EDITOR_APPLICATION_RIVER_BAKE_HH
#define MIKOTO_EDITOR_APPLICATION_RIVER_BAKE_HH

#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/Components/RiverComponent.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::editor {

    /** The ground under a river and what stands in it: world heights on a grid that follows the river,
     * a row for each of its sections and columns from its left bank to its right. */
    struct RiverGround {
        static constexpr core::u32 kColumns{ 33 };

        core::u32 mRows{};
        eastl::vector<core::f32> mHeights{};

        /** Whether water gets through: somewhere the ground is below the river's surface in every row. */
        MKT_NODISCARD auto IsOpen( const scene::RiverCourse &course ) const -> bool;
    };

    /** Reads the terrains and the meshes of a scene. Where there are none, the river has its plain bed. */
    MKT_NODISCARD auto MeasureRiverGround( const scene::World &world, const scene::RiverCourse &course ) -> RiverGround;

    /**
     * Lets water run down the river until it settles, and keeps how it flows: the shallow-water equations
     * on the river's grid, with the width, depth and speed of the river's settings as what comes in. The
     * drag of the bed adapts until the water stands as high as the spline. Safe on a worker.
     *
     * @param report Gets the share done, and returns false to stop.
     * @return Nothing when it was stopped.
     */
    MKT_NODISCARD auto SimulateRiver( const scene::RiverCourse &course, const RiverGround &ground, const scene::RiverSettings &settings,
        const eastl::function<bool( core::f32 share )> &report ) -> eastl::optional<scene::RiverFlow>;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_RIVER_BAKE_HH
