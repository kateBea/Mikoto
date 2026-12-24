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

// =================================================
// Grooms: strand-based hair and fur.
//
// A groom is a set of strands, each a polyline with the same number of points, in the space of
// the entity that wears it. Every strand names a guide strand: guides are simulated, the other
// strands follow the guide's motion ( UE5 Groom, AMD TressFX ). Strands are stored clump by
// clump, so neighbours share a guide.
//
// Sources: cooked .mkgroom files ( Alembic curves imported in the editor ), or the procedural
// generators below ( a hair cap on a sphere, fur on a mesh ).
// =================================================

#ifndef MIKOTO_ASSETS_GROOM_HH
#define MIKOTO_ASSETS_GROOM_HH

#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::asset {

    inline constexpr core::u32 kGroomMinimumPoints{ 3 };
    inline constexpr core::u32 kGroomMaximumPoints{ 32 };
    inline constexpr core::u32 kGroomMaximumStrands{ 1u << 20 };

    /** Strand groups, as UE5 grooms keep them. */
    enum class GroomGroup : core::u8 {
        eHair,
        eEyebrows,
        eLashes,
        eFur,
        eCount
    };

    /** Procedural generation. Lengths are in the groom's space ( metres for an unscaled entity ). */
    struct GroomShape {
        // Strands and their points.
        core::u32 mStrandCount{ 16384 };
        core::u32 mPointsPerStrand{ 16 };
        core::u32 mClumpCount{ 256 };    /**< one guide per clump */

        // Length and thickness.
        core::f32 mLength{ 0.3f };
        core::f32 mLengthVariation{ 0.25f }; /**< fraction of mLength, random per strand */
        core::f32 mRootRadius{ 0.0004f };
        core::f32 mTipRadius{ 0.0001f };

        // Styling.
        core::f32 mClumping{ 0.35f };    /**< how far tips gather to their clump's strand */
        core::f32 mCurlRadius{};         /**< helix radius around the strand's path */
        core::f32 mCurlTurns{ 4.0f };    /**< helix turns over the strand */
        core::f32 mDroop{ 0.6f };        /**< 0 grows along the surface normal, 1 falls with gravity */
        core::f32 mFrizz{ 0.05f };       /**< random bend per segment, in radians */

        core::u32 mSeed{ 1 };

        MKT_NODISCARD auto operator==( const GroomShape &other ) const -> bool = default;
    };

    /** Hair or fur: strands of equally many points, and the guide strands that move them. */
    class Groom {
    public:
        /** Bounds of every point, widened by its radius. */
        auto ComputeBounds() -> void;

        /** Each strand's guide: the first strand rooted in its cell of a grid of about
         * @p guides cells over the roots ( used for imported grooms, which have no clumps ).
         */
        auto AssignGuidesByRoot( core::u32 guides ) -> void;

        MKT_NODISCARD auto IsValid() const -> bool;
        MKT_NODISCARD auto GetGuideCount() const -> core::u32;
        MKT_NODISCARD auto GetStrandCount() const -> core::u32;

    public:
        // Strands.
        core::u32 mPointsPerStrand{};
        eastl::vector<core::float4> mPoints{}; /**< xyz position, w radius; strand s owns points [ s P, ( s + 1 ) P ) */

        // Per strand.
        eastl::vector<core::float2> mRootUVs{};
        eastl::vector<core::u32> mGuides{};   /**< per strand: the strand that guides it ( a guide guides itself ) */

        eastl::vector<GroomGroup> mGroups{};

        // Bounds.
        core::float3 mMinimum{};
        core::float3 mMaximum{};
    };

    using GroomHandle = eastl::shared_ptr<const Groom>;

    /** The sphere that best fits a groom's roots: where its head is. */
    struct GroomScalp {
        core::float3 mCentre{};
        core::f32 mRadius{};
    };

    /** Least-squares sphere through the strand roots. Roots that do not bend into a cap ( fur
     * on a flat patch ) fall back to their centroid and half their extent.
     */
    MKT_NODISCARD auto FitScalp( const Groom &groom ) -> GroomScalp;

    /** Moves and scales a groom so its fitted scalp becomes a sphere of @p radius at the
     * origin, the same head a generated hair cap grows on. Radii scale with the strands.
     */
    auto FitToHead( Groom &groom, core::f32 radius ) -> void;

    /** A head of hair on a sphere of @p radius at the origin: roots on the scalp ( the top and
     * the back ), combed back and down, falling with mDroop.
     */
    MKT_NODISCARD auto GenerateHairCap( const GroomShape &shape, core::f32 radius ) -> Groom;

    /** Fur on a triangle mesh: roots spread by area, growing along the interpolated normal. */
    MKT_NODISCARD auto GenerateFur( const GroomShape &shape, eastl::span<const core::float3> positions,
        eastl::span<const core::float3> normals, eastl::span<const core::u32> indices ) -> Groom;

    /** A curve resampled to @p points points evenly spaced along its length, with radii
     * interpolated the same way. Appends to @p groom.
     */
    auto AppendStrand( Groom &groom, eastl::span<const core::float3> curve, eastl::span<const core::f32> radii,
        core::float2 rootUV, GroomGroup group ) -> void;

    /** The cooked format ( .mkgroom ): little-endian header and arrays. */
    auto WriteGroom( const Groom &groom, const filesystem::Path &path ) -> void;
    MKT_NODISCARD auto ReadGroom( const filesystem::Path &path ) -> Groom;

}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_GROOM_HH
