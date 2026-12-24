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

#include <EASTL/array.h>

#include <glm/glm.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Math/CoordinateSystem.hh>

namespace mikoto::math {

    // In CoordinateSystem's order.
    static constexpr eastl::array<CoordinateAxes, static_cast<core::usize>( CoordinateSystem::eCount )> kCoordinateAxes{ {
        {
            .mRight = { 1.0f, 0.0f, 0.0f },
            .mUp = { 0.0f, 1.0f, 0.0f },
            .mForward = { 0.0f, 0.0f, -1.0f },
        },
        {
            .mRight = { 1.0f, 0.0f, 0.0f },
            .mUp = { 0.0f, 1.0f, 0.0f },
            .mForward = { 0.0f, 0.0f, 1.0f },
        },
        {
            .mRight = { 1.0f, 0.0f, 0.0f },
            .mUp = { 0.0f, 0.0f, 1.0f },
            .mForward = { 0.0f, 1.0f, 0.0f },
        },
        {
            .mRight = { 0.0f, 1.0f, 0.0f },
            .mUp = { 0.0f, 0.0f, 1.0f },
            .mForward = { 1.0f, 0.0f, 0.0f },
        },
    } };

    auto GetCoordinateAxes( CoordinateSystem system ) -> CoordinateAxes {
        const auto index{ static_cast<core::usize>( system ) };
        return kCoordinateAxes[index < kCoordinateAxes.size() ? index : static_cast<core::usize>( kEngineCoordinateSystem )];
    }

    auto ConvertCoordinates( const core::float3 &value, CoordinateSystem from, CoordinateSystem to ) -> core::float3 {
        const auto source{ GetCoordinateAxes( from ) };
        const auto target{ GetCoordinateAxes( to ) };

        return target.mRight * glm::dot( value, source.mRight ) +
               target.mUp * glm::dot( value, source.mUp ) +
               target.mForward * glm::dot( value, source.mForward );
    }
}// namespace mikoto::math
