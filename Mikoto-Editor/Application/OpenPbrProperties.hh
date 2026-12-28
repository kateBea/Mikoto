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

#ifndef MIKOTO_EDITOR_APPLICATION_OPEN_PBR_PROPERTIES_HH
#define MIKOTO_EDITOR_APPLICATION_OPEN_PBR_PROPERTIES_HH

#include <EASTL/functional.h>

#include <Core/Types.hh>

#include <Material/SurfaceMaterial.hh>

namespace mikoto::editor {

    /** Draws one texture slot of a surface material: its role and a translated label. */
    using MaterialTextureSlot = eastl::function<void( material::MapType, core::cstr )>;

    /**
     * The shading model and, for the raster looks, their controls: toon threshold, cell bands and
     * the contour, then the screen-space subsurface diffusion of OpenPBR surfaces.
     * @return True when the material changed.
     */
    auto DrawSurfaceModel( material::SurfaceMaterial &material ) -> bool;

    /** The localization key naming a texture role ( "openpbr_role_*" ). */
    MKT_NODISCARD auto GetMapTypeLabel( material::MapType type ) -> core::cstr;

    /**
     * OpenPBR's parameters in the specification's groups ( base, specular, transmission,
     * subsurface, coat, fuzz, thin film, emission, geometry ), each with the texture roles that
     * drive it, or the settings of a drawn character in their place. Shared by the inspector and the material editor.
     * https://academysoftwarefoundation.github.io/OpenPBR/
     * @param textureSlot Draws a texture slot; empty to leave textures out.
     * @param paintFace Opens the painter for a drawn face's shadow map; empty where no actor shows the material.
     * @return True when the material changed.
     */
    auto DrawOpenPbrProperties( material::SurfaceMaterial &material, const MaterialTextureSlot &textureSlot, const eastl::function<void()> &paintFace = {} ) -> bool;
}

#endif// MIKOTO_EDITOR_APPLICATION_OPEN_PBR_PROPERTIES_HH
