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

#ifndef MIKOTO_SCENE_COMPONENTS_SPLINE_COMPONENT_HH
#define MIKOTO_SCENE_COMPONENTS_SPLINE_COMPONENT_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/ReferenceCounted.hh>
#include <Core/Types.hh>

namespace mikoto::scene {

    /** A point of a spline. */
    struct SplinePoint {
        core::float3 mPosition{}; /**< in the actor's own space */
        core::f32 mWidth{ 1.0f }; /**< times the width of whatever follows the spline */

        MKT_NODISCARD auto operator==( const SplinePoint & ) const -> bool = default;
    };

    /**
     * A smooth curve through its points: the middle of a road or a river, or a path to follow.
     * A place on it is a number: 0 is the first point, 1 the second, 1.5 half way to the third.
     */
    class SplineComponent final : public core::RevisionTracked {
    public:
        static constexpr core::usize kFewestPoints{ 2 };

        /** Fewer than two points make no curve, and change nothing. */
        auto SetPoints( eastl::vector<SplinePoint> points ) -> void;

        /** A closed spline runs from its last point back to the first. */
        auto SetClosed( bool closed ) -> void;

        MKT_NODISCARD auto IsClosed() const -> bool;
        MKT_NODISCARD auto GetPoints() const -> const eastl::vector<SplinePoint> &;

        /** The number of the spline's end. */
        MKT_NODISCARD auto GetEnd() const -> core::f32;
        MKT_NODISCARD auto Evaluate( core::f32 place ) const -> SplinePoint;

        /** Which way the spline runs at a place, unit length. */
        MKT_NODISCARD auto GetDirection( core::f32 place ) const -> core::float3;

        /** Points along the whole spline, at most @p spacing apart. */
        MKT_NODISCARD auto Sample( core::f32 spacing ) const -> eastl::vector<SplinePoint>;

        /** The place nearest to @p position, both in the actor's own space. */
        MKT_NODISCARD auto FindNearest( const core::float3 &position ) const -> core::f32;

    private:
        eastl::vector<SplinePoint> mPoints{ { .mPosition = { -5.0f, 0.0f, 0.0f } }, { .mPosition = { 5.0f, 0.0f, 0.0f } } };
        bool mIsClosed{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_SPLINE_COMPONENT_HH
