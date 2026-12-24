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

#ifndef MIKOTO_ASSETS_HEIGHTMAP_HH
#define MIKOTO_ASSETS_HEIGHTMAP_HH

#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Assets/Image.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::asset {

    /** Heightmaps hold 2 to kMaxHeightmapSize samples per axis. */
    inline constexpr core::u32 kMinHeightmapSize{ 2 };
    inline constexpr core::u32 kMaxHeightmapSize{ 8192 };

    /** 16 bits split a heightmap's range into 65535 steps: 1.5 mm over 100 m. 32 bits are for
     * terrain so tall that those steps show. */
    enum class HeightPrecision : core::u8 {
        e16Bit,
        e32Bit,
    };

    /** A rectangle of samples, both corners included. */
    struct HeightmapRegion {
        core::uint2 mFirst{};
        core::uint2 mLast{};
    };

    /**
     * One height per sample, immutable. Terrain rendering, terrain editing and height field
     * colliders share it. Heights are in units of the terrain's height scale: images give [0, 1],
     * sculpting may leave it.
     */
    class Heightmap final {
    public:
        /** Reads the red channel of an uncompressed RGBA image. */
        explicit Heightmap( const ImageHandle &image );

        Heightmap( core::u32 width, core::u32 height, eastl::span<const core::f32> heights, HeightPrecision precision = HeightPrecision::e16Bit );

        /** @p source with the samples of @p region taken from @p heights, which cover the whole map. */
        Heightmap( const Heightmap &source, eastl::span<const core::f32> heights, const HeightmapRegion &region );

        /** From stored samples ( GetData ) and their range. */
        Heightmap( core::u32 width, core::u32 height, eastl::span<const core::ubyte> data, core::float2 range, HeightPrecision precision );

        MKT_NODISCARD auto GetWidth() const -> core::u32;
        MKT_NODISCARD auto GetHeight() const -> core::u32;
        MKT_NODISCARD auto GetPrecision() const -> HeightPrecision;

        /** The heights the lowest and the highest 16-bit value stand for. */
        MKT_NODISCARD auto GetRange() const -> core::float2;

        /** The samples row by row: 16-bit values within the range, or floats. */
        MKT_NODISCARD auto GetData() const -> eastl::span<const core::ubyte>;

        MKT_NODISCARD auto Load( core::u32 column, core::u32 row ) const -> core::f32;

        /** Bilinear height at a normalized position; positions outside [0, 1] clamp to the edge. */
        MKT_NODISCARD auto Sample( core::float2 uv ) const -> core::f32;

        /** Every height, row by row. */
        MKT_NODISCARD auto GetHeights() const -> eastl::vector<core::f32>;

        /** What to refresh when this map takes the place of @p previous: the region it was edited
         * in, when it was made from it; nothing when the whole map may differ. */
        MKT_NODISCARD auto GetRegionSince( const Heightmap *previous ) const -> eastl::optional<HeightmapRegion>;

    private:
        // [Internal usage]
        auto CheckSize() const -> void;

        /** Fits the range around the heights and stores them all. */
        auto Encode( eastl::span<const core::f32> heights ) -> void;
        auto Store( eastl::span<const core::f32> heights, const HeightmapRegion &region ) -> void;

        MKT_NODISCARD auto GetFullRegion() const -> HeightmapRegion;

    private:
        core::u32 mWidth{};
        core::u32 mHeight{};
        HeightPrecision mPrecision{ HeightPrecision::e16Bit };
        core::float2 mRange{ 0.0f, 1.0f };

        // One of them holds the samples, as the precision says.
        eastl::vector<core::u16> mShorts{};
        eastl::vector<core::f32> mFloats{};

        // The map this one was edited from, and where.
        core::u64 mIdentity{};
        core::u64 mSource{};
        HeightmapRegion mRegion{};
    };

    using HeightmapHandle = eastl::shared_ptr<const Heightmap>;
}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_HEIGHTMAP_HH
