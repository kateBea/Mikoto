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


#ifndef MIKOTO_ASSETS_GROOM_CARDS_HH
#define MIKOTO_ASSETS_GROOM_CARDS_HH

#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <Assets/Groom.hh>
#include <Assets/Image.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/GpuDevice.hh>

namespace mikoto::asset {

    inline constexpr core::u32 kMaxGroomCards{ 4'096 };
    inline constexpr core::u32 kMaxGroomCardPoints{ 16 };

    /** How hair becomes cards. */
    struct GroomCardShape {
        core::u32 mCount{ 256 };
        core::u32 mPoints{ 8 };          /**< along each card */
        core::u32 mTextureSize{ 2'048 }; /**< of the picture all cards share */

        MKT_NODISCARD auto operator==( const GroomCardShape &other ) const -> bool = default;
    };

    /** One ribbon that stands for a bundle of strands. */
    struct GroomCard {
        core::u32 mStrand{};    /**< the strand nearest to its middle: it moves and is colored like that one */
        core::float2 mRootUV{};
        core::f32 mRandom{};
        core::float4 mPicture{}; /**< its corner and size in the picture, from 0 to 1; v runs from the root to the tip */
    };

    /**
     * Hair as ribbons with a picture of their strands, for hair far away and for renderers without strands.
     *
     * Strands are gathered into bundles of similar ones ( k-means over root, middle and tip ). A card follows the mean
     * of its bundle, is as wide as the bundle where it is widest, and shows its strands as they lie on it.
     */
    class GroomCards {
    public:
        GroomCards( const Groom &groom, const GroomCardShape &shape );

        /** Four corners per segment's end, as triangles: for renderers that draw meshes. */
        MKT_NODISCARD auto GetIndices() const -> eastl::vector<core::u32>;

        /** The strands' picture on the graphics card: brightness in rgb, coverage in a. Made on the first call, on the main thread. */
        MKT_NODISCARD auto GetTexture( renderer::rhi::IGpuDevice &device ) const -> const renderer::rhi::TextureHandle &;

    public:
        core::u32 mPointsPerCard{};
        eastl::vector<GroomCard> mCards{};
        eastl::vector<core::float4> mPoints{}; /**< in the groom's space; w half the card's width there */
        eastl::vector<core::float4> mSides{};  /**< across the card, unit length */

    private:
        // [Internal usage]
        auto AddCard( const Groom &groom, eastl::span<const core::u32> strands, core::f32 widthScale, core::uint2 cells,
            eastl::vector<core::float2> &picture ) -> void;
        auto MakeImage( eastl::vector<core::float2> &picture ) -> void;

    private:
        core::u32 mTextureSize{};
        ImageHandle mImage{};
        mutable renderer::rhi::TextureHandle mTexture{};
    };

    using GroomCardsHandle = eastl::shared_ptr<const GroomCards>;
}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_GROOM_CARDS_HH
