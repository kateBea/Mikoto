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

#ifndef MIKOTO_EDITOR_APPLICATION_TERRAIN_PROPERTIES_HH
#define MIKOTO_EDITOR_APPLICATION_TERRAIN_PROPERTIES_HH

#include <EASTL/array.h>
#include <EASTL/span.h>
#include <EASTL/string.h>

#include <Core/Types.hh>

#include <Scene/Component.hh>

namespace mikoto::editor {

    /** A table of labels and values, for DrawTerrainRow. End it with ImGui::EndTable. */
    MKT_NODISCARD auto BeginTerrainTable( core::cstr id ) -> bool;

    /** Starts a row. The next widget fills the value column. */
    auto DrawTerrainRow( core::cstr label ) -> void;

    /** A row with a number. @param key Its localized label. @param helpKey Its localized tooltip. */
    auto DrawTerrainNumber( core::cstr key, core::f32 &value, core::float2 range, core::cstr format = "%.2f", core::cstr helpKey = nullptr ) -> bool;

    /** A row with a list of localized choices. */
    auto DrawTerrainChoice( core::cstr key, core::u32 &choice, eastl::span<const core::cstr> labelKeys ) -> bool;

    /** The textures a layer editor shows. */
    struct TerrainLayerPreviews {
        // Albedo, normal and height of the chosen layer.
        eastl::array<asset::AssetHandle<asset::Texture>, 3> mTextures{};
        eastl::array<asset::AssetHandle<asset::Texture>, renderer::kTerrainSurfaceLayerCount> mCards{};
    };

    /** Edits the existing grid description and shows its resulting dimensions and vertex counts. */
    auto DrawTerrainBasicConfiguration( scene::LandscapeComponent &landscape, eastl::string &error ) -> void;

    /** The material layers as cards, and the settings of the chosen one. */
    auto DrawTerrainSurfaceLayers( scene::LandscapeComponent &landscape, core::u32 &selectedLayer, TerrainLayerPreviews &previews ) -> void;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_TERRAIN_PROPERTIES_HH
