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

#ifndef MIKOTO_MATH_COORDINATE_SYSTEM_HH
#define MIKOTO_MATH_COORDINATE_SYSTEM_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::math {

    /** Which way the axes turn and which one is up. Saved by number: add new ones at the end. */
    enum class CoordinateSystem : core::u32 {
        eRightHanded_Y_Up, /**< X right, forward -Z: Mikoto, OpenGL, glTF, Godot */
        eLeftHanded_Y_Up, /**< X right, forward +Z: Unity, Direct3D */
        eRightHanded_Z_Up, /**< X right, forward +Y: Blender, 3ds Max */
        eLeftHanded_Z_Up, /**< Y right, forward +X: Unreal */
        eCount
    };

    /** What the world, its transforms and the renderer use. */
    inline constexpr CoordinateSystem kEngineCoordinateSystem{ CoordinateSystem::eRightHanded_Y_Up };

    /** The directions of a coordinate system, written in its own axes. */
    struct CoordinateAxes {
        core::float3 mRight{};
        core::float3 mUp{};
        core::float3 mForward{};
    };

    MKT_NODISCARD auto GetCoordinateAxes( CoordinateSystem system ) -> CoordinateAxes;

    /** The same point or direction, written in another system: what was forward stays forward. */
    MKT_NODISCARD auto ConvertCoordinates( const core::float3 &value, CoordinateSystem from, CoordinateSystem to ) -> core::float3;
}// namespace mikoto::math

#endif// MIKOTO_MATH_COORDINATE_SYSTEM_HH
