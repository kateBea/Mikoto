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


#include <chrono>
#include <vector>

#include <EASTL/span.h>

#include <fmt/format.h>

#include <stb_image.h>
#include <stb_image_write.h>

#include <Mcp/McpPictures.hh>
#include <Mcp/McpProtocol.hh>

namespace mikoto::editor::mcp {

    static constexpr core::i32 kRgbaChannels{ 4 };

    struct Image {
        std::vector<core::u8> mPixels{};
        core::i32 mWidth{};
        core::i32 mHeight{};
    };

    // Averages blocks of factor × factor pixels; the factor makes the width at most maxWidth.
    static auto Downscale( const Image& source, const core::i32 maxWidth ) -> Image {
        const core::i32 factor{ ( source.mWidth + maxWidth - 1 ) / maxWidth };

        if ( factor <= 1 ) {
            return source;
        }

        Image result{ .mWidth = source.mWidth / factor, .mHeight = source.mHeight / factor };
        result.mPixels.resize( static_cast<core::usize>( result.mWidth ) * result.mHeight * kRgbaChannels );
        const core::u32 samples{ static_cast<core::u32>( factor * factor ) };

        for ( core::i32 y{}; y < result.mHeight; ++y ) {
            for ( core::i32 x{}; x < result.mWidth; ++x ) {
                for ( core::i32 channel{}; channel < kRgbaChannels; ++channel ) {
                    core::u32 sum{};

                    for ( core::i32 dy{}; dy < factor; ++dy ) {
                        for ( core::i32 dx{}; dx < factor; ++dx ) {
                            const auto index{ ( static_cast<core::usize>( y * factor + dy ) * source.mWidth + x * factor + dx ) * kRgbaChannels + channel };
                            sum += source.mPixels[index];
                        }
                    }

                    result.mPixels[( static_cast<core::usize>( y ) * result.mWidth + x ) * kRgbaChannels + channel] = static_cast<core::u8>( sum / samples );
                }
            }
        }

        return result;
    }

    // A whole PNG: decoding fails while the capture is still being written.
    static auto ReadPng( const std::filesystem::path& path ) -> eastl::optional<Image> {
        core::i32 width{};
        core::i32 height{};
        core::i32 channels{};
        auto* pixels{ stbi_load( path.string().c_str(), &width, &height, &channels, kRgbaChannels ) };

        if ( !pixels ) {
            return eastl::nullopt;
        }

        Image image{ .mPixels = std::vector<core::u8>( pixels, pixels + static_cast<core::usize>( width ) * height * kRgbaChannels ), .mWidth = width, .mHeight = height };
        stbi_image_free( pixels );
        return image;
    }

    static auto EncodePng( const Image& image ) -> std::vector<core::u8> {
        std::vector<core::u8> png{};
        stbi_write_png_to_func(
            []( void* context, void* data, const int size ) {
                auto& bytes{ *static_cast<std::vector<core::u8>*>( context ) };
                const auto* begin{ static_cast<const core::u8*>( data ) };
                bytes.insert( bytes.end(), begin, begin + size );
            },
            &png, image.mWidth, image.mHeight, kRgbaChannels, image.mPixels.data(), image.mWidth * kRgbaChannels );
        return png;
    }

    auto MakeCapturePath() -> std::filesystem::path {
        std::error_code error{};
        const auto folder{ std::filesystem::temp_directory_path( error ) / "MikotoMcp" };
        std::filesystem::create_directories( folder, error );
        return folder / fmt::format( "capture-{}.png", std::chrono::steady_clock::now().time_since_epoch().count() );
    }

    auto ReadPicture( const std::filesystem::path& path, const core::i32 maxWidth ) -> eastl::optional<EncodedPicture> {
        const auto image{ ReadPng( path ) };

        if ( !image ) {
            return eastl::nullopt;
        }

        const auto scaled{ Downscale( *image, maxWidth ) };
        const auto png{ EncodePng( scaled ) };
        return EncodedPicture{
            .mData = EncodeBase64( eastl::span<const core::u8>{ png.data(), png.size() } ),
            .mWidth = scaled.mWidth,
            .mHeight = scaled.mHeight,
        };
    }
}// namespace mikoto::editor::mcp
