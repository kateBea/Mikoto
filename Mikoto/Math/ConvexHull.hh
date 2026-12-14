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

#ifndef MIKOTO_MATH_CONVEX_HULL_HH
#define MIKOTO_MATH_CONVEX_HULL_HH

#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::math {

    /** The planes of a simplified convex hull of @p points, each ( n, d ) with n a unit outward
     * normal and n.x = d on the plane. Quickhull ( Barber, Dobkin and Huhdanpaa, "The Quickhull
     * Algorithm for Convex Hulls", ACM TOMS 1996 ): start from a tetrahedron of extreme points,
     * then repeatedly add the point farthest outside the hull until none lies beyond
     * @p tolerance or the hull has @p maxVertices. Coplanar faces share one plane.
     * @return Empty when the points span no volume.
     */
    MKT_NODISCARD auto BuildConvexHullPlanes( eastl::span<const core::float3> points, core::u32 maxVertices, core::f32 tolerance ) -> eastl::vector<core::float4>;
}// namespace mikoto::math

#endif// MIKOTO_MATH_CONVEX_HULL_HH
