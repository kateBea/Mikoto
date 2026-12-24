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

#ifndef MIKOTO_RENDERER_TERRAIN_TERRAIN_BRUSH_HH
#define MIKOTO_RENDERER_TERRAIN_TERRAIN_BRUSH_HH

#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Renderer/Terrain/TerrainErosion.hh>

namespace mikoto::renderer {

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
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_TERRAIN_TERRAIN_BRUSH_HH
