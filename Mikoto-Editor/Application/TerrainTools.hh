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

#ifndef MIKOTO_EDITOR_APPLICATION_TERRAIN_TOOLS_HH
#define MIKOTO_EDITOR_APPLICATION_TERRAIN_TOOLS_HH

#include <EASTL/vector.h>

#include <Application/UndoHistory.hh>

#include <Renderer/Core/TerrainErosion.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::editor {
    struct EditorState;

    enum class TerrainEditMode {
        eGenerate,
        eSculpt,
        ePaint,
    };
    enum class TerrainSculptTool {
        eRaiseLower,
        eSmooth,
        eFlatten,
        eThermalErosion,
        eHydraulicErosion,
    };

    struct TerrainBrushSettings {
        // What the brush does.
        TerrainEditMode mMode{ TerrainEditMode::eGenerate };
        TerrainSculptTool mSculptTool{ TerrainSculptTool::eRaiseLower };
        core::u32 mLayer{};

        // The brush itself.
        core::f32 mRadius{ 12.0f };
        core::f32 mStrength{ .5f };
        core::f32 mFalloff{ .5f };

        // Settings of the erosion tools.
        renderer::ThermalErosionSettings mThermalErosion{};
        renderer::HydraulicErosionSettings mHydraulicErosion{};
    };

    struct TerrainEditSnapshot {
        eastl::shared_ptr<const asset::Heightmap> mHeightmap{};
        eastl::shared_ptr<const renderer::TerrainPaintMap> mPaintMap{};
    };

    struct TerrainStroke {
        TerrainEditSnapshot mBefore{};
        TerrainEditSnapshot mAfter{};
    };

    /** One sculpt or paint stroke: the landscape's maps before and after, shared, not copied. */
    class TerrainStrokeCommand final : public IUndoCommand {
    public:
        TerrainStrokeCommand( core::u64 entity, TerrainStroke stroke );

        auto Undo( EditorState &state ) -> void override;
        auto Redo( EditorState &state ) -> void override;

        MKT_NODISCARD auto GetMemorySize() const -> core::usize override;
        MKT_NODISCARD auto GetDocument() const -> UndoDocument override { return { .mKind = UndoDocumentKind::eScene }; }

    private:
        core::u64 mEntity{};
        TerrainStroke mStroke{};
    };

    /** Shared authoring state; each completed mouse stroke is one step of the editor's undo history. */
    struct TerrainToolState {
        auto SetTarget( scene::World *scene, core::u64 entity ) -> void;
        auto BeginStroke( const scene::LandscapeComponent &landscape, core::f32 height ) -> void;

        /** @brief Ends the stroke in progress and records it in @p state's undo history. */
        auto EndStroke( EditorState &state, const scene::LandscapeComponent &landscape ) -> void;

        TerrainBrushSettings mBrush{};
        bool mEnabled{};

        // The stroke in progress.
        bool mStrokeActive{};
        core::f32 mFlattenHeight{};
        core::f32 mErosionElapsed{};

        // What it edits, and the terrain before it, for undo.
        scene::WorldHandle mScene{};
        core::u64 mEntity{};
        TerrainEditSnapshot mBefore{};
    };

    /** Edits owned maps in metres. Shift lowers height or erases the selected layer. */
    auto ApplyTerrainBrush( scene::LandscapeComponent &landscape, const core::float4x4 &transform,
        const TerrainBrushSettings &brush, core::float3 center, core::f32 elapsed,
        bool reverse, core::f32 flattenHeight ) -> bool;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_TERRAIN_TOOLS_HH
