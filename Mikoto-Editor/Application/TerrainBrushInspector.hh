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

#ifndef MIKOTO_EDITOR_APPLICATION_TERRAIN_BRUSH_INSPECTOR_HH
#define MIKOTO_EDITOR_APPLICATION_TERRAIN_BRUSH_INSPECTOR_HH

#include <filesystem>

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <Assets/AssetTexture.hh>

#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Graphics/Modules/Landscape/TerrainEditing.hh>

namespace mikoto::editor {
    struct EditorState;
    struct TerrainToolState;

    /** How a tool, a brush shape or a falloff is shown. */
    struct TerrainOption {
        core::cstr mIcon{};
        core::cstr mLabelKey{};
    };

    inline constexpr core::f32 kSmallestTerrainBrush{ 0.1f };
    inline constexpr core::f32 kLargestTerrainBrush{ 1000.0f };

    MKT_NODISCARD auto GetTerrainToolOption( graphics::TerrainTool tool ) -> TerrainOption;
    MKT_NODISCARD auto GetTerrainShapeOption( graphics::TerrainBrushShape shape ) -> TerrainOption;
    MKT_NODISCARD auto GetTerrainFalloffOption( graphics::TerrainFalloff falloff ) -> TerrainOption;

    /** Every erosion setting, for the brushes and for erosion layers: the common ones, then the rare ones. */
    auto DrawTerrainErosion( graphics::SlideErosionSettings &settings, bool isRare ) -> void;
    auto DrawTerrainErosion( graphics::WaterErosionSettings &settings, bool isRare ) -> void;

    /** Edits what the terrain tools and their brush do. */
    class TerrainBrushInspector final {
    public:
        /** The sculpt tools as a grid of buttons. */
        auto DrawTools( EditorState &state ) -> void;

        /** The settings of the current tool, the rare ones folded away. */
        auto DrawToolSettings( EditorState &state ) -> void;
        auto DrawBrush( EditorState &state ) -> void;

    private:
        // [Internal types]
        struct Mask {
            filesystem::Path mFile{};
            asset::AssetHandle<asset::Texture> mThumbnail{};
        };

    private:
        // [Internal usage]
        auto DrawMasks( TerrainToolState &tool ) -> void;
        auto ChooseMask( TerrainToolState &tool, const filesystem::Path &file ) -> void;
        MKT_NODISCARD static auto FindMasks( const std::filesystem::path &folder ) -> eastl::vector<Mask>;

    private:
        // The engine's masks: ones that fade out for alpha brushes, and ones that repeat.
        bool mHasLooked{};
        eastl::vector<Mask> mShapes{};
        eastl::vector<Mask> mPatterns{};

        // Masks from the user's own files.
        eastl::vector<Mask> mOwn{};
        eastl::string mError{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_TERRAIN_BRUSH_INSPECTOR_HH
