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

#include <random>

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Application/UndoHistory.hh>

#include <Filesystem/Path.hh>

#include <Renderer/Terrain/TerrainBrush.hh>
#include <Renderer/Terrain/TerrainLayers.hh>
#include <Renderer/Terrain/TerrainStroke.hh>

#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::editor {
    struct EditorState;

    /** The Landscape panel's modes. */
    enum class TerrainEditMode {
        eManage,
        eSculpt,
        ePaint,
        eCount,
    };

    /** What the Landscape panel and the viewport's toolbar choose. */
    struct TerrainToolState {
        TerrainEditMode mMode{ TerrainEditMode::eManage };

        /** The tool of the sculpt mode; the paint mode has one of its own. */
        renderer::TerrainTool mSculptTool{ renderer::TerrainTool::eSculpt };
        renderer::TerrainBrush mBrush{};
        renderer::TerrainToolSettings mSettings{};

        /** The file of the brush's mask. */
        filesystem::Path mMaskFile{};

        /** An alpha brush places its mask once with a click instead of painting with it. */
        bool mIsStamping{};

        /** What the copy tool picked up. */
        renderer::TerrainClip mClip{};

        /** The edit layer strokes go to. */
        core::u32 mEditLayer{};

        /** The brush follows the mouse in the viewport. */
        bool mEnabled{};

        MKT_NODISCARD auto GetTool() const -> renderer::TerrainTool;

        /** Whether a click places a mask once: a stamp, or ground from the copy tool. */
        MKT_NODISCARD auto PlacesMask() const -> bool;

        /** The brush as the current tool uses it. */
        MKT_NODISCARD auto GetBrush() const -> renderer::TerrainBrush;
    };

    /** Everything about a terrain that its tools change. The maps are shared, not copied. */
    struct TerrainSnapshot {
        renderer::TerrainMaps mMaps{};
        renderer::TerrainMaps mMapsBelowLayers{};
        eastl::vector<renderer::TerrainEditLayer> mLayers{};
        renderer::TerrainSurfaceSettings mSurface{};

        MKT_NODISCARD auto operator==( const TerrainSnapshot & ) const -> bool = default;
    };

    MKT_NODISCARD auto CaptureTerrain( const scene::LandscapeComponent &landscape ) -> TerrainSnapshot;

    /** Adds a flat terrain to the scene and selects it. @return Null when the scene doesn't take one. */
    auto CreateTerrain( EditorState &state, scene::Actor *parent = nullptr ) -> scene::Actor *;

    /** One stroke, or one change of the layers. */
    class TerrainEditCommand final : public IUndoCommand {
    public:
        TerrainEditCommand( core::u64 actor, TerrainSnapshot before, TerrainSnapshot after );

        auto Undo( EditorState &state ) -> void override;
        auto Redo( EditorState &state ) -> void override;

        MKT_NODISCARD auto GetMemorySize() const -> core::usize override;
        MKT_NODISCARD auto GetDocument() const -> UndoDocument override { return { .mKind = UndoDocumentKind::eScene }; }

    private:
        auto Apply( const EditorState &state, const TerrainSnapshot &snapshot ) const -> void;

    private:
        core::u64 mActor{};
        TerrainSnapshot mBefore{};
        TerrainSnapshot mAfter{};
    };

    /**
     * What the mouse does to a terrain, from the button's press to its release: a brush stroke, a
     * mask that is placed, or a ramp between two points. Every finished gesture is one undo step.
     * Positions are metres in the terrain's own space.
     */
    class TerrainGesture final {
    public:
        /** Chooses the terrain to edit. Another one, or none, ends the gesture. */
        auto SetTarget( EditorState &state, scene::Actor *terrain ) -> void;

        auto Begin( EditorState &state, core::float2 position, bool picksUp ) -> void;
        auto Update( EditorState &state, core::float2 position, core::float2 mouseMove, core::f32 seconds, bool reverse ) -> void;
        auto End( EditorState &state ) -> void;

        /** Copies one half of the terrain onto the other. @param axis 0 for x, 1 for z. */
        auto Mirror( EditorState &state, core::u32 axis, bool fromHigher ) -> void;

        /** Replaces the material weights, as one step of the paint mode. */
        auto SetPaint( EditorState &state, const renderer::TerrainPaintMapHandle &paint ) -> void;

        MKT_NODISCARD auto IsActive() const -> bool;

        /** Where the gesture began, for a ramp. */
        MKT_NODISCARD auto GetStart() const -> core::float2;

        /** How the mask is turned while it's placed. */
        MKT_NODISCARD auto GetPlacement() const -> const renderer::TerrainDab &;

        /** Why the tool does nothing here; empty when it works. */
        MKT_NODISCARD auto GetProblem() const -> const eastl::string &;

    private:
        // [Internal usage]
        auto StartStroke( const EditorState &state ) -> bool;
        auto Place( const EditorState &state ) -> void;
        auto PlaceDabs( const EditorState &state, core::float2 position, bool reverse ) -> void;
        auto Work( const EditorState &state, core::f32 seconds, bool reverse ) -> void;
        auto Commit( EditorState &state, const renderer::TerrainMaps &maps ) -> void;

        MKT_NODISCARD auto GetLandscape() -> scene::LandscapeComponent *;

        /** Why the chosen edit layer takes no strokes; empty when it does. */
        MKT_NODISCARD static auto GetLayerProblem( const scene::LandscapeComponent &landscape, const TerrainToolState &tool ) -> eastl::string;

    private:
        scene::WorldHandle mScene{};
        core::u64 mActor{};

        // The gesture in progress.
        eastl::optional<renderer::TerrainStroke> mStroke{};
        TerrainSnapshot mBefore{};
        renderer::TerrainMaps mFitted{};// the terrain before the stroke, on its own grid
        bool mHasChanged{};
        core::f32 mPending{};// seconds since the brush last worked

        core::float2 mStart{};
        core::float2 mPosition{};
        core::f32 mStartHeight{};

        // A mask that is being placed: how it lies, how high it is, and what of it is on the ground.
        renderer::TerrainDab mPlacement{};
        core::f32 mPlacementHeight{};
        eastl::optional<renderer::TerrainDab> mPlaced{};
        core::f32 mPlacedHeight{};

        // The masks of an alpha stroke: the last one, and how the next ones vary.
        eastl::optional<core::float2> mLastDab{};
        std::minstd_rand mRandom{};

        eastl::string mProblem{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_TERRAIN_TOOLS_HH
