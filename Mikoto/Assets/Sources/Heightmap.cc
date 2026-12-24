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

#include <atomic>
#include <cmath>
#include <cstring>

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>

#include <Assets/Heightmap.hh>

#include <Core/Core.hh>
#include <Core/Exception.hh>

namespace mikoto::asset {

    static constexpr core::u32 kImageChannels{ 4 };
    static constexpr core::f32 kByteToUnit{ 1.0f / 255.0f };
    static constexpr core::f32 kLargestShort{ 65535.0f };

    static auto GetNextIdentity() -> core::u64 {
        static std::atomic<core::u64> identity{};
        return ++identity;
    }

    Heightmap::Heightmap( const ImageHandle &image )
        : mIdentity{ GetNextIdentity() } {
        const bool supported{ image && image->mBufferSpan && image->mChannels == kImageChannels &&
                              ( image->mFormat == ImageFormat::eRGBA8_UINT || image->mFormat == ImageFormat::eRGBA32_FLOAT ) };

        if ( !supported ) {
            MKT_THROW_RUNTIME_ERROR( "A heightmap needs an uncompressed RGBA image." );
        }

        mWidth = image->mWidth;
        mHeight = image->mHeight;
        CheckSize();

        const core::usize count{ static_cast<core::usize>( mWidth ) * mHeight };
        const bool isFloat{ image->mFormat == ImageFormat::eRGBA32_FLOAT };

        if ( image->mBufferSpan->GetSize() < count * kImageChannels * ( isFloat ? sizeof( core::f32 ) : sizeof( core::ubyte ) ) ) {
            MKT_THROW_RUNTIME_ERROR( "The heightmap's pixels are incomplete." );
        }

        const auto *floats{ reinterpret_cast<const core::f32 *>( image->mBufferSpan->GetData() ) };
        const auto *bytes{ reinterpret_cast<const core::ubyte *>( image->mBufferSpan->GetData() ) };
        eastl::vector<core::f32> heights( count );

        for ( core::usize index{}; index < count; ++index ) {
            heights[index] = isFloat ? floats[index * kImageChannels] : static_cast<core::f32>( bytes[index * kImageChannels] ) * kByteToUnit;
        }

        Encode( heights );
    }

    Heightmap::Heightmap( const core::u32 width, const core::u32 height, const eastl::span<const core::f32> heights, const HeightPrecision precision )
        : mWidth{ width }, mHeight{ height }, mPrecision{ precision }, mIdentity{ GetNextIdentity() } {
        CheckSize();

        if ( heights.size() != static_cast<core::usize>( width ) * height ) {
            MKT_THROW_RUNTIME_ERROR( "A heightmap needs one height per sample." );
        }

        Encode( heights );
    }

    Heightmap::Heightmap( const Heightmap &source, const eastl::span<const core::f32> heights, const HeightmapRegion &region )
        : Heightmap{ source } {
        mIdentity = GetNextIdentity();
        mSource = source.mIdentity;
        mRegion = region;

        // Heights that leave the range move it, and with it every stored value.
        for ( auto row{ region.mFirst.y }; mPrecision == HeightPrecision::e16Bit && row <= region.mLast.y; ++row ) {
            const auto *first{ heights.data() + static_cast<core::usize>( row ) * mWidth };

            for ( auto column{ region.mFirst.x }; column <= region.mLast.x; ++column ) {
                if ( first[column] < mRange.x || first[column] > mRange.y ) {
                    mSource = 0;
                    Encode( heights );
                    return;
                }
            }
        }

        Store( heights, region );
    }

    Heightmap::Heightmap( const core::u32 width, const core::u32 height, const eastl::span<const core::ubyte> data, const core::float2 range,
        const HeightPrecision precision )
        : mWidth{ width }, mHeight{ height }, mPrecision{ precision }, mRange{ range }, mIdentity{ GetNextIdentity() } {
        CheckSize();

        const core::usize count{ static_cast<core::usize>( width ) * height };
        const bool isFloat{ precision == HeightPrecision::e32Bit };

        if ( data.size() != count * ( isFloat ? sizeof( core::f32 ) : sizeof( core::u16 ) ) || !( range.y > range.x ) ) {
            MKT_THROW_RUNTIME_ERROR( "The heightmap's samples are incomplete." );
        }

        if ( isFloat ) {
            mFloats.resize( count );
            std::memcpy( mFloats.data(), data.data(), data.size() );
            return;
        }

        mShorts.resize( count );
        std::memcpy( mShorts.data(), data.data(), data.size() );
    }

    auto Heightmap::CheckSize() const -> void {
        if ( mWidth < kMinHeightmapSize || mHeight < kMinHeightmapSize || mWidth > kMaxHeightmapSize || mHeight > kMaxHeightmapSize ) {
            MKT_THROW_RUNTIME_ERROR( "A heightmap has 2 to 8192 samples per axis." );
        }
    }

    auto Heightmap::GetFullRegion() const -> HeightmapRegion {
        return { .mFirst = { 0, 0 }, .mLast = { mWidth - 1, mHeight - 1 } };
    }

    // The range covers [0, 1] and grows by whole units, so repeated edits keep one range and store
    // untouched heights exactly as before.
    auto Heightmap::Encode( const eastl::span<const core::f32> heights ) -> void {
        mRange = { 0.0f, 1.0f };

        for ( const auto height: heights ) {
            mRange = { eastl::min( mRange.x, height ), eastl::max( mRange.y, height ) };
        }

        mRange = { std::floor( mRange.x ), std::ceil( mRange.y ) };

        if ( mPrecision == HeightPrecision::e32Bit ) {
            mFloats.assign( heights.begin(), heights.end() );
            return;
        }

        mShorts.resize( heights.size() );
        Store( heights, GetFullRegion() );
    }

    auto Heightmap::Store( const eastl::span<const core::f32> heights, const HeightmapRegion &region ) -> void {
        const core::f32 scale{ kLargestShort / ( mRange.y - mRange.x ) };

        for ( auto row{ region.mFirst.y }; row <= region.mLast.y; ++row ) {
            const auto first{ static_cast<core::usize>( row ) * mWidth };

            for ( auto index{ first + region.mFirst.x }; index <= first + region.mLast.x; ++index ) {
                if ( mPrecision == HeightPrecision::e32Bit ) {
                    mFloats[index] = heights[index];
                }
                else {
                    mShorts[index] = static_cast<core::u16>( glm::clamp( ( heights[index] - mRange.x ) * scale + 0.5f, 0.0f, kLargestShort ) );
                }
            }
        }
    }

    auto Heightmap::GetWidth() const -> core::u32 {
        return mWidth;
    }

    auto Heightmap::GetHeight() const -> core::u32 {
        return mHeight;
    }

    auto Heightmap::GetPrecision() const -> HeightPrecision {
        return mPrecision;
    }

    auto Heightmap::GetRange() const -> core::float2 {
        return mRange;
    }

    auto Heightmap::GetData() const -> eastl::span<const core::ubyte> {
        if ( mPrecision == HeightPrecision::e32Bit ) {
            return { reinterpret_cast<const core::ubyte *>( mFloats.data() ), mFloats.size() * sizeof( core::f32 ) };
        }

        return { reinterpret_cast<const core::ubyte *>( mShorts.data() ), mShorts.size() * sizeof( core::u16 ) };
    }

    auto Heightmap::Load( const core::u32 column, const core::u32 row ) const -> core::f32 {
        const auto index{ static_cast<core::usize>( row ) * mWidth + column };

        if ( mPrecision == HeightPrecision::e32Bit ) {
            return mFloats[index];
        }

        return mRange.x + static_cast<core::f32>( mShorts[index] ) * ( mRange.y - mRange.x ) / kLargestShort;
    }

    auto Heightmap::Sample( const core::float2 uv ) const -> core::f32 {
        const core::float2 point{ glm::clamp( uv, core::float2{ 0.0f }, core::float2{ 1.0f } ) * core::float2{ mWidth - 1, mHeight - 1 } };
        const core::uint2 low{ point };
        const core::uint2 high{ glm::min( low + 1u, core::uint2{ mWidth - 1, mHeight - 1 } ) };
        const core::float2 blend{ point - core::float2{ low } };

        return glm::mix( glm::mix( Load( low.x, low.y ), Load( high.x, low.y ), blend.x ),
            glm::mix( Load( low.x, high.y ), Load( high.x, high.y ), blend.x ), blend.y );
    }

    auto Heightmap::GetHeights() const -> eastl::vector<core::f32> {
        if ( mPrecision == HeightPrecision::e32Bit ) {
            return mFloats;
        }

        const core::f32 scale{ ( mRange.y - mRange.x ) / kLargestShort };
        eastl::vector<core::f32> heights( mShorts.size() );

        for ( core::usize index{}; index < heights.size(); ++index ) {
            heights[index] = mRange.x + static_cast<core::f32>( mShorts[index] ) * scale;
        }

        return heights;
    }

    auto Heightmap::GetRegionSince( const Heightmap *previous ) const -> eastl::optional<HeightmapRegion> {
        if ( !previous || mSource == 0 || previous->mIdentity != mSource ) {
            return eastl::nullopt;
        }

        return mRegion;
    }
}// namespace mikoto::asset
