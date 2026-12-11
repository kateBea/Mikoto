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

#include <EASTL/utility.h>

#include <glm/glm.hpp>

#include <Assets/Heightmap.hh>

#include <Core/Core.hh>
#include <Core/Exception.hh>

namespace mikoto::asset {

    static constexpr core::u32 kHeightmapChannels{ 4 };
    static constexpr core::f32 kByteToUnit{ 1.0f / 255.0f };

    MKT_NODISCARD static auto IsValidHeightmapSize( const core::u32 width, const core::u32 height ) -> bool {
        return width >= kMinHeightmapSize && height >= kMinHeightmapSize && width <= kMaxHeightmapSize && height <= kMaxHeightmapSize;
    }

    Heightmap::Heightmap( ImageHandle image )
        : mImage{ eastl::move( image ) } {
        const bool supportedFormat{ mImage && ( mImage->mFormat == ImageFormat::eRGBA8_UINT || mImage->mFormat == ImageFormat::eRGBA32_FLOAT ) };

        if ( !supportedFormat || !mImage->mBufferSpan || !IsValidHeightmapSize( mImage->mWidth, mImage->mHeight ) || mImage->mChannels != kHeightmapChannels ) {
            MKT_THROW_RUNTIME_ERROR( "Heightmap requires an uncompressed RGBA image, 2 to 8192 pixels per axis." );
        }

        mWidth = mImage->mWidth;
        mHeight = mImage->mHeight;

        const core::usize samples{ static_cast<core::usize>( mWidth ) * mHeight * kHeightmapChannels };
        const core::usize sampleBytes{ mImage->mFormat == ImageFormat::eRGBA32_FLOAT ? sizeof( core::f32 ) : sizeof( core::ubyte ) };

        if ( mImage->mBufferSpan->GetSize() < samples * sampleBytes ) {
            MKT_THROW_RUNTIME_ERROR( "Heightmap pixel buffer is incomplete." );
        }
    }

    auto Heightmap::Sample( const core::float2 uv ) const -> core::f32 {
        const core::f32 x{ glm::clamp( uv.x, 0.0f, 1.0f ) * static_cast<core::f32>( mWidth - 1 ) };
        const core::f32 y{ glm::clamp( uv.y, 0.0f, 1.0f ) * static_cast<core::f32>( mHeight - 1 ) };

        const auto x0{ static_cast<core::u32>( x ) }, y0{ static_cast<core::u32>( y ) };
        const auto x1{ glm::min( x0 + 1, mWidth - 1 ) }, y1{ glm::min( y0 + 1, mHeight - 1 ) };

        const auto *data{ mImage->mBufferSpan->GetData() };
        const bool floatingPoint{ mImage->mFormat == ImageFormat::eRGBA32_FLOAT };

        const auto at{ [&]( const core::u32 column, const core::u32 row ) -> core::f32 {
            const auto index{ ( static_cast<core::usize>( row ) * mWidth + column ) * kHeightmapChannels };

            if ( floatingPoint ) {
                return reinterpret_cast<const core::f32 *>( data )[index];
            }

            return static_cast<core::f32>( reinterpret_cast<const core::ubyte *>( data )[index] ) * kByteToUnit;
        } };

        const core::f32 fractionX{ x - static_cast<core::f32>( x0 ) };
        const core::f32 fractionY{ y - static_cast<core::f32>( y0 ) };

        return glm::mix( glm::mix( at( x0, y0 ), at( x1, y0 ), fractionX ), glm::mix( at( x0, y1 ), at( x1, y1 ), fractionX ), fractionY );
    }

    auto CreateHeightmap( const core::u32 width, const core::u32 height, const eastl::vector<core::f32> &heights ) -> HeightmapHandle {
        if ( !IsValidHeightmapSize( width, height ) || heights.size() != static_cast<core::usize>( width ) * height ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid heightmap dimensions." );
        }

        eastl::vector<core::float4> pixels{};
        pixels.reserve( heights.size() );

        for ( const auto value: heights ) {
            pixels.emplace_back( value, value, value, 1.0f );
        }

        auto image{ ImageHandle::New() };
        image->mWidth = width;
        image->mHeight = height;
        image->mChannels = kHeightmapChannels;
        image->mFormat = ImageFormat::eRGBA32_FLOAT;
        image->mBufferSpan = memory::BufferSpanHandle::New( pixels.data(), pixels.size() * sizeof( core::float4 ) );

        return eastl::make_shared<Heightmap>( eastl::move( image ) );
    }

}// namespace mikoto::asset
