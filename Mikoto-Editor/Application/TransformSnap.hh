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

#ifndef MIKOTO_EDITOR_TRANSFORM_SNAP_HH
#define MIKOTO_EDITOR_TRANSFORM_SNAP_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor {

    /**
     * The steps Ctrl snaps transforms to, for the gizmo and the G, R and S transforms. Moves land
     * on a world grid of mMove metres ( Unreal's grid snapping ), or with mWorldGrid off move by
     * whole steps from where the drag began; rotations turn by mRotate degrees and scales change
     * by mScale.
     */
    struct TransformSnap {
        core::f32 mMove{ 0.25f };
        core::f32 mRotate{ 15.0f };
        core::f32 mScale{ 0.1f };
        bool mWorldGrid{ true };
    };

    /** @p value rounded to the nearest multiple of @p step; a step of 0 or less leaves it. */
    MKT_NODISCARD auto SnapToStep( core::f32 value, core::f32 step ) -> core::f32;

    /**
     * A moved point snapped by @p snap: on the world grid, each axis it moved along from
     * @p start lands on a multiple of the step and the others stay; otherwise its move from
     * @p start is rounded per axis.
     */
    MKT_NODISCARD auto SnapMove( const core::float3 &start, const core::float3 &moved, const TransformSnap &snap ) -> core::float3;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_TRANSFORM_SNAP_HH
