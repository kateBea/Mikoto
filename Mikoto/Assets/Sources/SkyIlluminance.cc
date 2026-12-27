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

#include <cmath>
#include <numbers>

#include <glm/glm.hpp>

#include <Assets/SkyIlluminance.hh>

namespace mikoto::asset {
    using namespace mikoto::core;

    static constexpr f32 kPi{ std::numbers::pi_v<f32> };
    static constexpr float3 kLuminanceWeights{ 0.2126f, 0.7152f, 0.0722f };
    static constexpr u32 kChannels{ 4 };

    // Larger pictures are read at every n-th pixel of a row; what is lost is far below what an eye sees.
    static constexpr u32 kLargestWidth{ 1024 };

    static auto IsReadable( const Image &image ) -> bool {
        const auto texel{ image.mFormat == ImageFormat::eRGBA32_FLOAT ? kChannels * sizeof( f32 ) : image.mFormat == ImageFormat::eRGBA8_UINT ? kChannels : usize{} };
        const auto bytes{ usize{ image.mWidth } * image.mHeight * texel };
        return bytes > 0 && image.mBufferSpan && image.mBufferSpan->GetSize() >= bytes;
    }

    static auto GetLuminance( const Image &image, const u32 x, const u32 y ) -> f32 {
        const auto index{ ( usize{ y } * image.mWidth + x ) * kChannels };

        if ( image.mFormat == ImageFormat::eRGBA32_FLOAT ) {
            const auto *texel{ static_cast<const f32 *>( image.mBufferSpan->GetData() ) + index };
            return glm::dot( float3{ texel[0], texel[1], texel[2] }, kLuminanceWeights );
        }

        static constexpr f32 kLargestByte{ 255.0f };
        const auto *texel{ static_cast<const u8 *>( image.mBufferSpan->GetData() ) + index };
        return glm::dot( float3{ texel[0], texel[1], texel[2] }, kLuminanceWeights ) / kLargestByte;
    }

    auto MeasureSkyIlluminance( const Image &panorama ) -> eastl::optional<f32> {
        if ( !IsReadable( panorama ) ) {
            return eastl::nullopt;
        }

        const auto stride{ glm::max( panorama.mWidth / kLargestWidth, 1u ) };
        const auto rowAngle{ kPi / static_cast<f32>( panorama.mHeight ) };
        f64 sum{};

        for ( u32 y{}; y * 2 < panorama.mHeight; ++y ) {
            f64 row{};
            u32 count{};

            for ( u32 x{}; x < panorama.mWidth; x += stride ) {
                row += GetLuminance( panorama, x, y );
                ++count;
            }

            // The mean of the row, times the solid angle of its ring, times the cosine to the zenith.
            const auto zenith{ glm::min( ( static_cast<f32>( y ) + 0.5f ) * rowAngle, kPi * 0.5f ) };
            sum += row / count * 2.0f * kPi * std::sin( zenith ) * std::cos( zenith ) * rowAngle;
        }

        return static_cast<f32>( sum );
    }

    // The light of a face's part above the horizon. The face is a unit square one half away from the center.
    static auto MeasureFace( const Image &face, const bool isTop ) -> f64 {
        const auto stride{ glm::max( face.mWidth / kLargestWidth, 1u ) };
        const auto rows{ isTop ? face.mHeight : face.mHeight / 2 };
        f64 sum{};
        f64 count{};

        for ( u32 y{}; y < rows; ++y ) {
            for ( u32 x{}; x < face.mWidth; x += stride ) {
                const auto u{ 2.0f * ( static_cast<f32>( x ) + 0.5f ) / static_cast<f32>( face.mWidth ) - 1.0f };
                const auto v{ 1.0f - 2.0f * ( static_cast<f32>( y ) + 0.5f ) / static_cast<f32>( face.mHeight ) };
                const auto length{ std::sqrt( 1.0f + u * u + v * v ) };

                // A texel's solid angle is its area over the cube of its distance.
                sum += GetLuminance( face, x, y ) * ( isTop ? 1.0f : v ) / length / ( length * length * length );
                ++count;
            }
        }

        const auto area{ isTop ? 4.0 : 2.0 };
        return count > 0.0 ? sum / count * area : 0.0;
    }

    auto MeasureSkyIlluminance( const Image &top, const eastl::span<const ImageHandle> sides ) -> eastl::optional<f32> {
        if ( !IsReadable( top ) ) {
            return eastl::nullopt;
        }

        auto sum{ MeasureFace( top, true ) };

        for ( const auto &side: sides ) {
            if ( !side || !IsReadable( *side ) ) {
                return eastl::nullopt;
            }

            sum += MeasureFace( *side, false );
        }

        return static_cast<f32>( sum );
    }
}// namespace mikoto::asset
