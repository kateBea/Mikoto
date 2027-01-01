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

#ifndef MIKOTO_EDITOR_APPLICATION_VIEW_READOUTS_HH
#define MIKOTO_EDITOR_APPLICATION_VIEW_READOUTS_HH

#include <EASTL/optional.h>

#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/PhysicsDebugRenderer.hh>

#include <Graphics/Modules/PostProcessing/CameraLens.hh>

#include <Scene/Camera.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::editor {

    // Panels of numbers over a view, at its bottom left. Each returns where it begins, so that the next one can
    // stand above it.

    /** What is under the mouse, for the depth of field view. */
    struct FocusPoint {
        ImVec2 mPosition{};     /**< on the screen */
        core::f32 mDistance{};  /**< along the view, in meters */
    };

    /**
     * What the colors of the depth of field view mean, and the lens they come from.
     * @param focus Empty where the renderer blurs nothing.
     * @param minimum The view's top left corner on the screen.
     * @param maximum Its bottom right corner, or where the panel below begins.
     */
    auto DrawFocusReadout( const eastl::optional<graphics::FocusReading> &focus, const scene::DepthOfFieldSettings &lens, const eastl::optional<FocusPoint> &point,
        const ImVec2 &minimum, const ImVec2 &maximum ) -> core::f32;

    /**
     * The speed, engine, inputs and wheels of one vehicle, and a number at each of its wheels: of the selected one,
     * otherwise of the one nearest to the camera. Nothing without vehicles.
     * @param camera The view's.
     * @param end The view's bottom right corner on the screen.
     * @param bottom Where the panel ends.
     */
    auto DrawVehicleReadout( scene::World &world, const physics::PhysicsDebugDrawSettings &settings, const scene::Camera &camera,
        const ImVec2 &minimum, const ImVec2 &end, core::f32 bottom ) -> core::f32;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_VIEW_READOUTS_HH
