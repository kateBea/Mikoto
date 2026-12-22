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

#include <cmath>

#include <glm/glm.hpp>

#include <Application/TransformSnap.hh>

namespace mikoto::editor {

    // Axes that moved less than this, in metres, count as held still ( a drag along X leaves Y
    // and Z bit-exact, but a plane drag's projection can round ).
    static constexpr core::f32 kStillTolerance{ 1e-5f };

    auto SnapToStep( core::f32 value, core::f32 step ) -> core::f32 {
        return step > 0.0f ? std::round( value / step ) * step : value;
    }

    auto SnapMove( const core::float3 &start, const core::float3 &moved, const TransformSnap &snap ) -> core::float3 {
        core::float3 result{ moved };

        for ( core::i32 axis{}; axis < 3; ++axis ) {
            const auto travel{ moved[axis] - start[axis] };

            if ( glm::abs( travel ) <= kStillTolerance ) {
                result[axis] = start[axis];
            }
            else {
                result[axis] = snap.mWorldGrid ? SnapToStep( moved[axis], snap.mMove ) : start[axis] + SnapToStep( travel, snap.mMove );
            }
        }

        return result;
    }
}// namespace mikoto::editor
