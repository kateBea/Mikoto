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

#include <algorithm>
#include <cmath>

#include <stb_image_write.h>

#include <EASTL/array.h>

#include <Core/Exception.hh>

#include <Assets/ImageProcessing.hh>

#include <Application/GameIcon.hh>

namespace mikoto::runtime {

    static constexpr core::u32 kChannels{ 4 };
    static constexpr core::u32 kAlpha{ 3 };
    // What Windows draws in its lists, on the desktop and in the task bar.
    static constexpr eastl::array<core::u32, 7> kSizes{ 256, 128, 64, 48, 32, 24, 16 };

    // The mean of the pixels that each new one covers, those that can't be seen counting less.
    static auto Resize( const core::ubyte *pixels, const core::u32 width, const core::u32 height, const core::u32 size ) -> IconPicture {
        IconPicture picture{ .mSize = size };
        picture.mPixels.resize( static_cast<core::usize>( size ) * size * kChannels );

        const core::f64 step{ static_cast<core::f64>( std::max( width, height ) ) / size };
        const core::f64 left{ ( static_cast<core::f64>( width ) - step * size ) / 2.0 };
        const core::f64 top{ ( static_cast<core::f64>( height ) - step * size ) / 2.0 };

        for ( core::u32 y{}; y < size; ++y ) {
            for ( core::u32 x{}; x < size; ++x ) {
                const core::f64 x0{ left + x * step };
                const core::f64 y0{ top + y * step };
                const core::f64 x1{ x0 + step };
                const core::f64 y1{ y0 + step };
                eastl::array<core::f64, kChannels> sum{};
                core::f64 area{};

                for ( auto row{ std::floor( y0 ) }; row < y1; row += 1.0 ) {
                    for ( auto column{ std::floor( x0 ) }; column < x1; column += 1.0 ) {
                        const core::f64 covered{ ( std::min( column + 1.0, x1 ) - std::max( column, x0 ) ) * ( std::min( row + 1.0, y1 ) - std::max( row, y0 ) ) };
                        area += covered;

                        if ( column < 0.0 || row < 0.0 || column >= width || row >= height ) {
                            continue;
                        }

                        const auto *pixel{ pixels + ( static_cast<core::usize>( row ) * width + static_cast<core::usize>( column ) ) * kChannels };
                        const core::f64 weight{ covered * pixel[kAlpha] };
                        sum[0] += weight * pixel[0];
                        sum[1] += weight * pixel[1];
                        sum[2] += weight * pixel[2];
                        sum[kAlpha] += weight;
                    }
                }

                auto *pixel{ picture.mPixels.data() + ( static_cast<core::usize>( y ) * size + x ) * kChannels };

                for ( core::u32 channel{}; channel < kAlpha; ++channel ) {
                    pixel[channel] = static_cast<core::ubyte>( sum[kAlpha] > 0.0 ? std::lround( sum[channel] / sum[kAlpha] ) : 0 );
                }

                pixel[kAlpha] = static_cast<core::ubyte>( area > 0.0 ? std::lround( sum[kAlpha] / area ) : 0 );
            }
        }

        return picture;
    }

    auto ReadIcon( const std::filesystem::path &file ) -> eastl::vector<IconPicture> {
        const auto image{ asset::ProcessImage2D( filesystem::Path{ file } ) };

        if ( !image || image->mFormat != asset::ImageFormat::eRGBA8_UINT || image->mWidth == 0 || image->mHeight == 0 ) {
            MKT_THROW_RUNTIME_ERROR( "The icon has to be a PNG, JPG, TGA or BMP picture." );
        }

        const auto *pixels{ static_cast<const core::ubyte *>( image->mBufferSpan->GetData() ) };
        eastl::vector<IconPicture> pictures{};

        for ( const auto size: kSizes ) {
            pictures.push_back( Resize( pixels, image->mWidth, image->mHeight, size ) );
        }

        return pictures;
    }

    auto MakePng( const IconPicture &picture ) -> eastl::vector<core::ubyte> {
        eastl::vector<core::ubyte> file{};
        const auto size{ static_cast<int>( picture.mSize ) };
        const auto append{ []( void *context, void *data, const int count ) {
            auto &bytes{ *static_cast<eastl::vector<core::ubyte> *>( context ) };
            bytes.insert( bytes.end(), static_cast<const core::ubyte *>( data ), static_cast<const core::ubyte *>( data ) + count );
        } };

        if ( !stbi_write_png_to_func( append, &file, size, size, static_cast<int>( kChannels ), picture.mPixels.data(), size * static_cast<int>( kChannels ) ) ) {
            MKT_THROW_RUNTIME_ERROR( "The icon can't be made into a PNG picture." );
        }

        return file;
    }
}// namespace mikoto::runtime
