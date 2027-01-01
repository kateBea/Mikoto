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

#ifndef MIKOTO_GRAPHICS_TERRAIN_EDITING_HH
#define MIKOTO_GRAPHICS_TERRAIN_EDITING_HH

#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <Assets/Heightmap.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Graphics/Modules/Landscape/TerrainMaps.hh>

namespace mikoto::graphics {

    // =================================================
    // Files
    // =================================================

    /** Whether @p file holds bare 16-bit heights ( .r16, .raw ) rather than an image. */
    MKT_NODISCARD auto IsRawTerrainFile( const filesystem::Path &file ) -> bool;

    /** Reads heights as [0, 1]: an image's first channel, or a square of little-endian 16-bit values.
     * @throws core::RuntimeException When the file isn't one. */
    MKT_NODISCARD auto LoadTerrainHeights( const filesystem::Path &file ) -> asset::HeightmapHandle;

    /** Writes 16-bit heights, a grey PNG or bare values by the extension. The heightmap's range runs
     * from black to white. */
    auto SaveTerrainHeights( const filesystem::Path &file, const asset::Heightmap &heights ) -> void;

    /** Writes how much of one material layer every point has, as a grey PNG. */
    auto SaveTerrainLayer( const filesystem::Path &file, const TerrainPaintMap &paint, core::u32 layer ) -> void;

    /** @p paint with one layer taken from a grey image; the others share what it leaves. */
    MKT_NODISCARD auto LoadTerrainLayer( const filesystem::Path &file, const TerrainPaintMap &paint, core::u32 layer ) -> TerrainPaintMapHandle;

    // =================================================
    // The brush
    // =================================================

    /** What a stroke does. */
    enum class TerrainTool : core::u32 {
        eSculpt,    /**< raises, or lowers in reverse */
        eSmooth,
        eFlatten,   /**< towards the height where the stroke began */
        eRamp,      /**< an even slope between two points */
        eErosion,   /**< soil slides down ( TerrainErosion::Slide ) */
        eHydro,     /**< rain washes it away ( TerrainErosion::Rain ) */
        eNoise,
        eVisibility, /**< opens holes, or closes them in reverse */
        eCopy,      /**< picks up the ground under the brush, then stamps it */
        ePaint,     /**< a material layer, or takes it away in reverse */
        eCount,
    };

    /** What a brush looks like. */
    enum class TerrainBrushShape : core::u32 {
        eCircle,
        eAlpha,  /**< a mask that covers the brush */
        ePattern, /**< a mask repeated over the ground, seen through a circle */
        eCount,
    };

    /** How a round brush gets weaker from where the falloff starts to its rim. */
    enum class TerrainFalloff : core::u32 {
        eSmooth,
        eLinear,
        eSpherical, /**< stays strong, then drops */
        eTip,      /**< drops at once, then fades */
        eCount,
    };

    /** Which way flattening may move the ground. */
    enum class TerrainFlattenMode : core::u32 {
        eBoth,
        eRaise,
        eLower,
        eCount,
    };

    /** A grey picture that shapes a brush, white where it is strong. */
    struct TerrainMask {
        core::uint2 mSize{};
        eastl::vector<core::f32> mValues{};

        /** Bilinear, at a normalized position; outside [0, 1] it is zero. */
        MKT_NODISCARD auto Sample( core::float2 uv ) const -> core::f32;
    };

    using TerrainMaskHandle = eastl::shared_ptr<const TerrainMask>;

    /** Reads an image's brightness. */
    MKT_NODISCARD auto LoadTerrainMask( const filesystem::Path &image ) -> TerrainMaskHandle;

    /** The shape, size and strength of a stroke. */
    struct TerrainBrush {
        TerrainBrushShape mShape{ TerrainBrushShape::eCircle };
        TerrainFalloff mFalloffShape{ TerrainFalloff::eSmooth };

        core::f32 mRadius{ 12.0f }; /**< metres */
        core::f32 mStrength{ 0.5f };
        core::f32 mFalloff{ 0.5f }; /**< the share of the radius over which it gets weaker */

        /** The mask of the alpha and pattern shapes, its turn in degrees and a pattern's size in metres. */
        TerrainMaskHandle mMask{};
        core::f32 mRotation{};
        core::f32 mPatternSize{ 20.0f };

        /**
         * An alpha stroke is a row of stamps: how far apart in radii, whether they turn with the
         * stroke, and how much each one's turn and size vary, from 0 to 1.
         */
        core::f32 mSpacing{ 0.25f };
        bool mFollowStroke{};
        core::f32 mRotationJitter{};
        core::f32 mScaleJitter{};
    };

    /** At full strength, painting for 1 / this of a second covers the ground. */
    inline constexpr core::f32 kTerrainPaintRate{ 4.0f };

    /** What each sculpting tool does besides the brush. */
    struct TerrainToolSettings {
        /** Smooth: how far apart the heights it averages are, in metres. Wide ones keep small bumps. */
        core::f32 mSmoothSize{ 1.0f };

        TerrainFlattenMode mFlattenMode{ TerrainFlattenMode::eBoth };

        // Ramp, in metres.
        core::f32 mRampWidth{ 6.0f };
        core::f32 mRampFalloff{ 4.0f };

        // Noise: metres of height and between bumps.
        core::f32 mNoiseHeight{ 2.0f };
        core::f32 mNoiseSize{ 15.0f };

        SlideErosionSettings mErosion{};
        WaterErosionSettings mHydro{};

        /** The height of a mask stamped with one click, in metres. */
        core::f32 mStampHeight{ 20.0f };

        core::u32 mPaintLayer{};
    };

    /** One application of a brush. Positions are metres in the terrain's own space, x and z. */
    struct TerrainDab {
        TerrainTool mTool{ TerrainTool::eSculpt };
        core::float2 mPosition{};

        // How long the brush worked, in seconds.
        core::f32 mSeconds{};
        bool mReverse{};

        /** Flatten: the height to go to, in metres. */
        core::f32 mHeight{};

        /** An alpha brush's turn on top of its own, in degrees, and its size. */
        core::f32 mRotation{};
        core::f32 mScale{ 1.0f };
    };

    /** How strongly @p brush works at a position of the terrain, from 0 to 1. */
    MKT_NODISCARD auto GetTerrainInfluence( core::float2 position, const TerrainDab &dab, const TerrainBrush &brush ) -> core::f32;

    // =================================================
    // Strokes
    // =================================================

    /** Ground picked up from a terrain: a mask from its lowest to its highest point. */
    struct TerrainClip {
        TerrainMaskHandle mMask{};
        core::f32 mHeight{}; /**< metres from black to white */
    };

    /**
     * Edits a terrain's maps with one tool, from the mouse button's press to its release, or with one
     * call from a script. It works on copies as floats, so small steps add up; GetMaps stores what
     * changed since the last call.
     */
    class TerrainStroke final {
    public:
        /** @param maps The terrain as it is. Maps of another size are fitted to the terrain's grid. */
        TerrainStroke( const WorldDescription &world, const TerrainSurfaceSettings &surface, TerrainMaps maps );

        /** Applies the brush once. @return Whether anything changed. */
        auto Apply( const TerrainDab &dab, const TerrainBrush &brush, const TerrainToolSettings &settings ) -> bool;

        /** Adds a mask at its full height, once. @param height Metres for white; negative digs. */
        auto Stamp( const TerrainDab &dab, const TerrainBrush &brush, core::f32 height ) -> bool;

        /** Joins two points with an even slope. */
        auto Ramp( core::float2 from, core::float2 to, const TerrainToolSettings &settings, core::f32 strength ) -> bool;

        /** Copies one half of the terrain onto the other, mirrored. @param axis 0 for x, 1 for z.
         * @param fromHigher Copies from the half with the higher coordinates. */
        auto Mirror( core::u32 axis, bool fromHigher ) -> bool;

        /** Lets the water of a hydro stroke settle. Call it before the last GetMaps. */
        auto Finish() -> void;

        MKT_NODISCARD auto GetMaps() -> const TerrainMaps &;

        /** The material weights on the terrain's grid: painted, or what height and slope give. */
        MKT_NODISCARD auto GetPaint() -> const TerrainPaintMap &;

        /** Metres in the terrain's own space. */
        MKT_NODISCARD auto GetHeight( core::float2 position ) const -> core::f32;

        /** Picks up the square of ground around @p position. */
        MKT_NODISCARD auto Copy( core::float2 position, core::f32 radius ) const -> TerrainClip;

        /** Whether some ground under the brush is steeper than @p angle, in degrees. */
        MKT_NODISCARD auto HasSlope( core::float2 position, core::f32 radius, core::f32 angle ) const -> bool;

    private:
        // [Internal usage]
        auto Touch( const TerrainRegion &region ) -> void;
        auto Erode( const TerrainDab &dab, const TerrainBrush &brush, const TerrainToolSettings &settings ) -> bool;
        auto Paint( const TerrainDab &dab, const TerrainBrush &brush, core::u32 layer ) -> bool;
        auto CutHoles( const TerrainDab &dab, const TerrainBrush &brush ) -> bool;

        auto PreparePaint() -> void;

        /** Calls @p change with every point's index and influence, and tells whether it changed one. */
        template<typename Change>
        auto ForBrush( const TerrainDab &dab, const TerrainBrush &brush, Change &&change ) -> bool;

        MKT_NODISCARD auto GetIndex( core::uint2 point ) const -> core::usize;
        MKT_NODISCARD auto GetPosition( core::uint2 point ) const -> core::float2;
        MKT_NODISCARD auto GetRegion( core::float2 position, core::f32 radius ) const -> TerrainRegion;

    private:
        WorldDescription mWorld{};
        TerrainSurfaceSettings mSurface{};
        TerrainMaps mMaps{};
        core::uint2 mSize{};

        // Metres above the base elevation.
        eastl::vector<core::f32> mHeights{};
        TerrainPaintMap mPaint{};
        TerrainHoleMap mHoles{};

        eastl::optional<TerrainErosion> mErosion{};
        TerrainRegion mEroded{};

        // What GetMaps has to store.
        TerrainRegion mTouched{};
        bool mPaintTouched{};
        bool mHolesTouched{};
        core::u32 mRandom{ 1 };
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_TERRAIN_EDITING_HH
