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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_FOCUS_METER_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_FOCUS_METER_MODULE_HH

#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>

#include <Scene/Camera.hh>

namespace mikoto::renderer {

    /** What the focus meter saw. */
    struct FocusMeterModuleInfo {
        FGBufferHandle mDistance{};
        FGBufferHandle mReadback{};
        eastl::optional<core::f32> mMeasured{};
    };

    /**
     * Measures how far away the picture is around a camera's focus point ( scene::CameraFocusMode::
     * eScreen ): the median of a few depths, so a leaf or an edge doesn't pull the focus. The
     * processor learns it a few frames late.
     */
    class FocusMeterModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Depth of field" };

        auto SetCamera( const scene::Camera *camera ) -> void;

        /** After everything solid has written its depth. */
        auto RegisterPasses( FrameGraph &graph ) -> void;

        /** Meters along the view axis; nothing while the point is on the sky or not measured. */
        MKT_NODISCARD auto GetDistance( const FrameGraph &graph ) const -> eastl::optional<core::f32>;

    private:
        // [Internal usage]
        MKT_NODISCARD auto IsActive() const -> bool;

    private:
        const scene::Camera *mCamera{};
    };
}

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_FOCUS_METER_MODULE_HH
