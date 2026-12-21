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

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Application/ImageComparison.hh>

// FLIP is one header that defines Max, Min and its illuminants as macros: keep them in this file.
// https://github.com/NVlabs/flip
#include <FLIP.h>
#undef Max
#undef Min
#undef DEFAULT_ILLUMINANT
#undef INV_DEFAULT_ILLUMINANT

namespace mikoto::editor {

    using namespace mikoto::core;

    // Keeps black reference pixels from dividing by zero; 0.01 as in Rousselle et al. 2011.
    static constexpr f64 kRelativeMseEpsilon{ 0.01 };

    // RGBA8 output: the error map is opaque.
    static constexpr u32 kErrorMapChannels{ 4 };
    static constexpr u8 kOpaque{ 255 };
    static constexpr f32 kByteScale{ 255.0f };

    // A render's NaN or infinite samples are compared as black, so they show as errors.
    MKT_NODISCARD static auto Sanitize( const renderer::ReferenceImage &image, u32 &nonFinite ) -> eastl::vector<f32> {
        eastl::vector<f32> rgb{ image.mRgb };
        nonFinite = 0;

        for ( usize pixel{}; pixel < rgb.size(); pixel += renderer::kReferenceChannels ) {
            bool finite{ true };

            for ( u32 channel{}; channel < renderer::kReferenceChannels; ++channel ) {
                finite &= std::isfinite( rgb[pixel + channel] );
            }

            if ( !finite ) {
                ++nonFinite;

                for ( u32 channel{}; channel < renderer::kReferenceChannels; ++channel ) {
                    rgb[pixel + channel] = 0.0f;
                }
            }
        }

        return rgb;
    }

    MKT_NODISCARD static auto IsSameSize( const renderer::ReferenceImage &left, const renderer::ReferenceImage &right ) -> bool {
        return left.mWidth == right.mWidth && left.mHeight == right.mHeight && left.mRgb.size() == right.mRgb.size() && !left.mRgb.empty();
    }

    auto ComputeRelativeMse( const renderer::ReferenceImage &reference, const renderer::ReferenceImage &test ) -> f32 {
        if ( !IsSameSize( reference, test ) ) {
            return std::numeric_limits<f32>::infinity();
        }

        f64 sum{};
        usize count{};

        for ( usize index{}; index < reference.mRgb.size(); ++index ) {
            const f64 r{ reference.mRgb[index] };
            const f64 t{ test.mRgb[index] };

            if ( std::isfinite( r ) && std::isfinite( t ) ) {
                sum += ( t - r ) * ( t - r ) / ( r * r + kRelativeMseEpsilon );
                ++count;
            }
        }

        return count ? static_cast<f32>( sum / static_cast<f64>( count ) ) : 0.0f;
    }

    auto CompareImages( const renderer::ReferenceImage &reference, const renderer::ReferenceImage &test ) -> ImageComparison {
        MKT_BEGIN_PROFILER();

        if ( !IsSameSize( reference, test ) ) {
            MKT_THROW_RUNTIME_ERROR( "The render and its reference differ in size." );
        }

        ImageComparison result{ .mWidth = reference.mWidth, .mHeight = reference.mHeight };
        result.mRelativeMse = ComputeRelativeMse( reference, test );

        u32 referenceNonFinite{};
        const auto referenceRgb{ Sanitize( reference, referenceNonFinite ) };
        const auto testRgb{ Sanitize( test, result.mNonFinitePixels ) };

        const auto width{ static_cast<int>( reference.mWidth ) };
        const auto height{ static_cast<int>( reference.mHeight ) };

        FLIP::image<FLIP::color3> referenceImage{};
        FLIP::image<FLIP::color3> testImage{};
        referenceImage.setPixels( referenceRgb.data(), width, height );
        testImage.setPixels( testRgb.data(), width, height );

        // HDR-FLIP tone maps both images at a range of exposures, from where the reference's
        // brightest pixel stops clipping to where its median reaches mid grey, runs LDR-FLIP at
        // each and keeps every pixel's largest error. The default viewing setup is 67 pixels per
        // degree: a 0.7 m wide 4K monitor seen from 0.7 m.
        // https://research.nvidia.com/publication/2021-05_HDR-FLIP
        FLIP::Parameters parameters{};
        FLIP::image<f32> errorMap( width, height, 0.0f );
        FLIP::evaluate( referenceImage, testImage, true, parameters, errorMap );

        FLIP::image<FLIP::color3> magma( width, height );
        magma.colorMap( errorMap, FLIP::magmaMap );

        f64 errorSum{};
        result.mErrorMap.resize( usize{ reference.mWidth } * reference.mHeight * kErrorMapChannels );

        for ( int y{}; y < height; ++y ) {
            for ( int x{}; x < width; ++x ) {
                errorSum += errorMap.get( x, y );

                // The colour map is in sRGB already; only the bytes are left to write.
                const auto colour{ magma.get( x, y ) };
                auto *pixel{ result.mErrorMap.data() + ( usize( y ) * reference.mWidth + usize( x ) ) * kErrorMapChannels };
                pixel[0] = static_cast<u8>( std::lround( std::clamp( colour.r, 0.0f, 1.0f ) * kByteScale ) );
                pixel[1] = static_cast<u8>( std::lround( std::clamp( colour.g, 0.0f, 1.0f ) * kByteScale ) );
                pixel[2] = static_cast<u8>( std::lround( std::clamp( colour.b, 0.0f, 1.0f ) * kByteScale ) );
                pixel[3] = kOpaque;
            }
        }

        result.mMeanFlip = static_cast<f32>( errorSum / ( static_cast<f64>( width ) * height ) );
        return result;
    }
}// namespace mikoto::editor
