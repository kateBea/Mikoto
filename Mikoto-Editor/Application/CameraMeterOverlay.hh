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

#ifndef MIKOTO_EDITOR_APPLICATION_CAMERA_METER_OVERLAY_HH
#define MIKOTO_EDITOR_APPLICATION_CAMERA_METER_OVERLAY_HH

#include <EASTL/string.h>

#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <ImGui/Theme.hh>

namespace mikoto::scene {
    class SceneCamera;
}

namespace mikoto::editor {

    /** What the wheel changes about the editor's camera, for DrawCameraMeter. */
    struct CameraMeter {
        core::cstr mIcon{};
        eastl::string mNumber{};
        core::cstr mUnit{};
        imgui::ThemeColor mColor{ imgui::ThemeColor::eAccent };
        core::f32 mShare{}; // How much of the bar is filled.
    };

    /** How fast the camera moves. */
    MKT_NODISCARD auto GetSpeedMeter( const scene::SceneCamera &camera ) -> CameraMeter;

    /** How far the camera is from the point it orbits. */
    MKT_NODISCARD auto GetDistanceMeter( const scene::SceneCamera &camera ) -> CameraMeter;

    /**
     * Draws a meter in the bottom right corner of a view: a narrow bar with the icon, the number and its unit below it.
     * @param minimum The view's top left corner on the screen.
     * @param maximum Its bottom right corner.
     */
    auto DrawCameraMeter( const CameraMeter &meter, core::f32 opacity, const ImVec2 &minimum, const ImVec2 &maximum ) -> void;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_CAMERA_METER_OVERLAY_HH
