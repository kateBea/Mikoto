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


#ifndef MIKOTO_RENDERER_VIRTUAL_GEOMETRY_VIEW_SCALE_HH
#define MIKOTO_RENDERER_VIRTUAL_GEOMETRY_VIEW_SCALE_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/GeometryTypes.hh>

namespace mikoto::renderer {

    /** How large things look in a view: a length of 1 covers mPixelScale pixels at distance 1, or anywhere without perspective. */
    struct ViewScale {
        core::float4 mEye{}; /**< position and 1, or the direction of a view without perspective and 0 */
        core::f32 mPixelScale{};
    };

    MKT_NODISCARD auto GetViewScale( const GeometryCullView &view ) -> ViewScale;
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_VIRTUAL_GEOMETRY_VIEW_SCALE_HH
