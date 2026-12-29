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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_LIGHT_METER_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_LIGHT_METER_MODULE_HH

#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/LightMeter.hh>

namespace mikoto::renderer {

    /** The light meter's buffers and what it read last. */
    struct LightMeterModuleInfo {
        FGBufferHandle mCounts{};
        FGBufferHandle mReadback{};
        eastl::optional<LightMeterReading> mReading{};
    };

    /** Measures the picture's light for the editor's light meter. Its passes only run while a point is set. */
    class LightMeterModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Post processing" };

        /** @param point 0..1 across the picture, from the top left; empty switches the meter off. */
        auto SetPoint( eastl::optional<core::float2> point ) -> void;
        auto SetExposure( core::f32 exposure ) -> void;

        /**
         * @param size The picture's, in pixels.
         * @param picture Scene light before creative grading.
         * @param baseColor What the surfaces reflect, for the light that falls on them; may be empty.
         */
        auto RegisterPasses( FrameGraph &graph, const core::uint2 &size, FGTextureHandle picture, FGTextureHandle baseColor = {} ) -> void;

        /** A few frames late; empty while the meter is off. */
        MKT_NODISCARD auto GetReading( const FrameGraph &graph ) const -> eastl::optional<LightMeterReading>;

    private:
        core::f32 mExposure{ 1.0f };
        eastl::optional<core::float2> mPoint{};
    };
}

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_LIGHT_METER_MODULE_HH
