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

#ifndef MIKOTO_RENDERER_POSTPROCESS_MOTION_BLUR_HH
#define MIKOTO_RENDERER_POSTPROCESS_MOTION_BLUR_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::renderer {

    inline constexpr core::f32 kFullShutterAngle{ 360.0f };

    /** Motion blur of raster views; the path tracer has a real shutter. */
    struct MotionBlurSettings {
        bool mEnabled{};

        /** In degrees: how much of a frame the shutter stays open. 180, half of it, is what films use. */
        core::f32 mShutterAngle{ 180.0f };

        MKT_NODISCARD auto operator==( const MotionBlurSettings & ) const -> bool = default;
    };
}

#endif// MIKOTO_RENDERER_POSTPROCESS_MOTION_BLUR_HH
