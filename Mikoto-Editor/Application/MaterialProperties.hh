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

#ifndef MIKOTO_EDITOR_APPLICATION_MATERIAL_PROPERTIES_HH
#define MIKOTO_EDITOR_APPLICATION_MATERIAL_PROPERTIES_HH

#include <EASTL/optional.h>

#include <Material/PostProcessMaterial.hh>
#include <Scene/PostProcessVolume.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}

namespace mikoto::material {
    class SurfaceMaterial;
    class VolumeMaterial;
    struct CheckerboardSettings;
}

namespace mikoto::editor {
    /** Surface detail shared by the material editor and entity inspector: colour gradient,
     * checkerboard, foliage wind and height mapping. OpenPBR's parameters are DrawOpenPbrProperties. */
    auto DrawSurfaceDetail( material::SurfaceMaterial& material ) -> bool;

    /** The checkerboard a material gets when someone switches it on, still switched off: lines and small squares. */
    MKT_NODISCARD auto MakeDefaultCheckerboard() -> material::CheckerboardSettings;

    auto DrawVolumeMaterial( material::VolumeMaterial& material ) -> bool;

    /**
     * Rows for bloom, in the panel's own table.
     * @param startRow Draws a row's name; the control after it fills the value column.
     */
    auto DrawBloomRows( renderer::BloomSettings &settings, void ( *startRow )( const char *name ) ) -> bool;

    auto DrawPostProcessBloom( material::PostProcessMaterial& material ) -> bool;
    auto DrawPostProcessChromaticAberration( material::PostProcessMaterial& material ) -> bool;
    /** What a gradient colors, which decides what it can run along. */
    enum class GradientDomain {
        eSurface,
        eParticle,
        eTerrain,
        eVolume,
        ePostProcess,
    };
    auto DrawColorGradient( material::ColorGradientSettings &settings, GradientDomain domain ) -> bool;
    auto DrawFilmGrainSettings( material::FilmGrainSettings &settings ) -> bool;
    auto DrawPostProcessAdjustments( material::PostProcessMaterial &material ) -> bool;
    /**
     * What the mode of an exposure uses, and nothing else.
     * @param meteredEv The brightness the view was last measured at, shown beside the settings.
     */
    auto DrawExposureSettings( scene::ExposureSettings &settings, const scene::World *scene, eastl::optional<core::f32> meteredEv = {}, bool showScope = true ) -> bool;
    auto DrawCameraExposure( scene::Camera &camera, const scene::World *scene, eastl::optional<core::f32> meteredEv ) -> bool;
}

#endif// MIKOTO_EDITOR_APPLICATION_MATERIAL_PROPERTIES_HH
