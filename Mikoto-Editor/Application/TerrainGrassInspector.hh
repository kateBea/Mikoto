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

#ifndef MIKOTO_EDITOR_APPLICATION_TERRAIN_GRASS_INSPECTOR_HH
#define MIKOTO_EDITOR_APPLICATION_TERRAIN_GRASS_INSPECTOR_HH

#include <EASTL/vector.h>

#include <Assets/AssetModel.hh>

#include <Scene/Component.hh>

namespace mikoto::editor {

    /** Edits the grass of a landscape. */
    class TerrainGrassInspector final {
    public:
        auto Draw( scene::LandscapeComponent &landscape ) -> void;

    private:
        asset::AssetHandle<asset::Model> mMeshPreview{};
        eastl::vector<asset::AssetHandle<asset::Model>> mVariantPreviews{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_TERRAIN_GRASS_INSPECTOR_HH
