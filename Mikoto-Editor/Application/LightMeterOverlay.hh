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

#ifndef MIKOTO_EDITOR_APPLICATION_LIGHT_METER_OVERLAY_HH
#define MIKOTO_EDITOR_APPLICATION_LIGHT_METER_OVERLAY_HH

#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Graphics/Modules/PostProcessing/CameraLens.hh>

namespace mikoto::editor {

    /**
     * Draws the light meter over a view: a ring at its point, the values there, and the picture's histogram.
     * @param minimum The view's top left corner on the screen.
     * @param maximum Its bottom right corner.
     * @param point The meter's point on the screen.
     * @return The top of the panel, above which another one fits.
     */
    auto DrawLightMeter( const graphics::LightMeterReading &reading, const ImVec2 &minimum, const ImVec2 &maximum, const ImVec2 &point ) -> core::f32;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_LIGHT_METER_OVERLAY_HH
