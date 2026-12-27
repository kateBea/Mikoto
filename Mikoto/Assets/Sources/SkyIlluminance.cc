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
#include <iterator>
#include <numbers>

#include <EASTL/algorithm.h>
#include <EASTL/vector.h>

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

    /** A pixel of the sky, seen from the middle. */
    struct SkyTexel {
        float3 mDirection{};
        f32 mLuminance{};
        f32 mSolidAngle{};
    };

    template<typename Visit>
    static auto VisitPanorama( const Image &panorama, const Visit &visit ) -> void {
        const auto stride{ glm::max( panorama.mWidth / kLargestWidth, 1u ) };
        const auto rowAngle{ kPi / static_cast<f32>( panorama.mHeight ) };
        const auto columnAngle{ 2.0f * kPi / static_cast<f32>( panorama.mWidth ) };

        for ( u32 y{}; y * 2 < panorama.mHeight; ++y ) {
            const auto zenith{ ( static_cast<f32>( y ) + 0.5f ) * rowAngle };

            for ( u32 x{}; x < panorama.mWidth; x += stride ) {
                // The middle of a row is +X, a quarter to its right +Z ( SampleSphericalMap ).
                const auto azimuth{ ( static_cast<f32>( x ) + 0.5f ) * columnAngle - kPi };

                visit( SkyTexel{
                    .mDirection = { std::sin( zenith ) * std::cos( azimuth ), std::cos( zenith ), std::sin( zenith ) * std::sin( azimuth ) },
                    .mLuminance = GetLuminance( panorama, x, y ),
                    .mSolidAngle = std::sin( zenith ) * rowAngle * columnAngle,
                } );
            }
        }
    }

    /** How a cube's face stands in the world: where its picture's right, lower edge and middle are. */
    struct FaceAxes {
        float3 mRight{};
        float3 mDown{};
        float3 mForward{};
    };

    static constexpr FaceAxes kTopAxes{ { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 0.0f, 1.0f, 0.0f } };
    static constexpr FaceAxes kSideAxes[]{
        { { 0.0f, 0.0f, -1.0f }, { 0.0f, -1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f } },
        { { 0.0f, 0.0f, 1.0f }, { 0.0f, -1.0f, 0.0f }, { -1.0f, 0.0f, 0.0f } },
        { { 1.0f, 0.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } },
        { { -1.0f, 0.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, { 0.0f, 0.0f, -1.0f } },
    };

    template<typename Visit>
    static auto VisitFace( const Image &face, const FaceAxes &axes, const Visit &visit ) -> void {
        const auto stride{ glm::max( face.mWidth / kLargestWidth, 1u ) };
        const auto area{ 4.0f / ( static_cast<f32>( face.mWidth ) * static_cast<f32>( face.mHeight ) ) };

        for ( u32 y{}; y < face.mHeight; ++y ) {
            for ( u32 x{}; x < face.mWidth; x += stride ) {
                const auto u{ 2.0f * ( static_cast<f32>( x ) + 0.5f ) / static_cast<f32>( face.mWidth ) - 1.0f };
                const auto v{ 2.0f * ( static_cast<f32>( y ) + 0.5f ) / static_cast<f32>( face.mHeight ) - 1.0f };
                const auto point{ axes.mForward + axes.mRight * u + axes.mDown * v };

                if ( const auto length{ glm::length( point ) }; point.y > 0.0f ) {
                    visit( SkyTexel{
                        .mDirection = point / length,
                        .mLuminance = GetLuminance( face, x, y ),
                        .mSolidAngle = area / ( length * length * length ),
                    } );
                }
            }
        }
    }

    // Looks for the brightest patch first, so that a single bright pixel doesn't count, then for the middle of what shines
    // in it.
    template<typename VisitSky>
    static auto FindBrightest( const VisitSky &visitSky ) -> float3 {
        static constexpr u32 kCells{ 96 }; // Along each side of the unfolded sky: patches of one or two degrees.
        static constexpr f32 kSunCosine{ 0.995f }; // Within about six degrees of the patch.
        static constexpr f32 kShare{ 0.5f }; // Of the brightest pixel there.

        struct Cell {
            float3 mDirection{};
            f32 mLight{};
            f32 mSolidAngle{};

            MKT_NODISCARD auto GetLuminance() const -> f32 {
                return mSolidAngle > 0.0f ? mLight / mSolidAngle : -1.0f;
            }
        };

        eastl::vector<Cell> cells( usize{ kCells } * kCells );

        // The half octahedron over the horizon, turned by 45 degrees, is a square.
        const auto getIndex{ []( const f32 position ) {
            return glm::min( static_cast<u32>( ( position * 0.5f + 0.5f ) * kCells ), kCells - 1 );
        } };

        visitSky( [&]( const SkyTexel &texel ) {
            const auto &direction{ texel.mDirection };
            const auto sum{ std::abs( direction.x ) + direction.y + std::abs( direction.z ) };
            auto &cell{ cells[usize{ getIndex( ( direction.x + direction.z ) / sum ) } * kCells + getIndex( ( direction.x - direction.z ) / sum )] };
            cell.mDirection += direction * texel.mSolidAngle;
            cell.mLight += texel.mLuminance * texel.mSolidAngle;
            cell.mSolidAngle += texel.mSolidAngle;
        } );

        const auto brightest{ eastl::max_element( cells.begin(), cells.end(), []( const Cell &left, const Cell &right ) {
            return left.GetLuminance() < right.GetLuminance();
        } ) };
        const auto patch{ glm::normalize( brightest->mDirection ) };
        f32 peak{};

        visitSky( [&]( const SkyTexel &texel ) {
            if ( glm::dot( texel.mDirection, patch ) > kSunCosine ) {
                peak = glm::max( peak, texel.mLuminance );
            }
        } );

        float3 middle{};

        visitSky( [&]( const SkyTexel &texel ) {
            if ( glm::dot( texel.mDirection, patch ) > kSunCosine && texel.mLuminance >= peak * kShare ) {
                middle += texel.mDirection * ( texel.mLuminance * texel.mSolidAngle );
            }
        } );

        return glm::length( middle ) > 0.0f ? glm::normalize( middle ) : patch;
    }

    auto FindSkySun( const Image &panorama ) -> eastl::optional<float3> {
        if ( !IsReadable( panorama ) ) {
            return eastl::nullopt;
        }

        return FindBrightest( [&]( const auto &visit ) { VisitPanorama( panorama, visit ); } );
    }

    auto FindSkySun( const Image &top, const eastl::span<const ImageHandle> sides ) -> eastl::optional<float3> {
        const bool isReadable{ eastl::all_of( sides.begin(), sides.end(), []( const ImageHandle &side ) { return side && IsReadable( *side ); } ) };

        if ( !IsReadable( top ) || !isReadable || sides.size() != std::size( kSideAxes ) ) {
            return eastl::nullopt;
        }

        return FindBrightest( [&]( const auto &visit ) {
            VisitFace( top, kTopAxes, visit );

            for ( usize side{}; side < sides.size(); ++side ) {
                VisitFace( *sides[side], kSideAxes[side], visit );
            }
        } );
    }
}// namespace mikoto::asset
