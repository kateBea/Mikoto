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
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <mutex>

#include <EASTL/algorithm.h>
#include <EASTL/atomic.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <glm/gtc/packing.hpp>
#include <glm/gtx/compatibility.hpp>

#include <ktx.h>

// GCC 15 compiles stb_image's loop over the rows of an unpacked .hdr picture wrongly with these two
// optimizations: every second row stays empty, and the last ones are written past the end.
#if defined( __GNUC__ ) && !defined( __clang__ )
    #pragma GCC push_options
    #pragma GCC optimize( "no-code-hoisting", "no-tree-pre" )
#endif

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image.h>
#include <stb_image_write.h>

#if defined( __GNUC__ ) && !defined( __clang__ )
    #pragma GCC pop_options
#endif

#include <vulkan/vulkan_core.h>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Logging/Assert.hh>
#include <Logging/Logger.hh>

#include <Filesystem/CacheDirectories.hh>
#include <Filesystem/File.hh>
#include <Filesystem/FileService.hh>
#include <Filesystem/FileSystem.hh>
#include <Filesystem/Path.hh>

#include <Assets/Asset.hh>
#include <Assets/ImageProcessing.hh>
#include <Assets/TextureFile.hh>
#include <Assets/Utility.hh>

#include <Rhi/GpuDevice.hh>

// Refs: https://github.com/dfranx/DDS

namespace mikoto::asset {

    constexpr core::u32 kMaximumImageSize{ 16384 };

    // Zstandard's own default. Blocks shrink by a fifth to a half; more effort gains little.
    constexpr core::u32 kKtxCompressionLevel{ 3 };

    auto GetImageFormatName( ImageFormat format ) -> core::cstr {
        switch ( format ) {
            case ImageFormat::eCompressed_BC1:
                return "BC1";
            case ImageFormat::eCompressed_BC2:
                return "BC2";
            case ImageFormat::eCompressed_BC3:
                return "BC3";
            case ImageFormat::eCompressed_BC4:
                return "BC4";
            case ImageFormat::eCompressed_BC5:
                return "BC5";
            case ImageFormat::eCompressed_BC6:
                return "BC6H";
            case ImageFormat::eCompressed_BC7:
                return "BC7";
            case ImageFormat::eCompressed_ASTC:
                return "ASTC";
            case ImageFormat::eRGBA32_FLOAT:
                return "RGBA32F";
            default:
                return "RGBA8";
        }
    }

    auto IsBlockCompressed( ImageFormat format ) -> bool {
        return format >= ImageFormat::eCompressed_BC1 && format <= ImageFormat::eCompressed_ASTC;
    }

    auto GetImageLevelBytes( ImageFormat format, core::u32 width, core::u32 height ) -> core::usize {
        if ( IsBlockCompressed( format ) ) {
            const core::usize blockBytes{ format == ImageFormat::eCompressed_BC1 || format == ImageFormat::eCompressed_BC4 ? 8u : 16u };
            return core::usize{ ( width + 3 ) / 4 } * ( ( height + 3 ) / 4 ) * blockBytes;
        }

        return core::usize{ width } * height * 4 * ( format == ImageFormat::eRGBA32_FLOAT ? sizeof( core::f32 ) : 1 );
    }

    auto ValidateImage( const ImageHandle& image ) -> void {
        if ( !image || !image->mBufferSpan || !image->mWidth || !image->mHeight ||
             image->mWidth > kMaximumImageSize || image->mHeight > kMaximumImageSize ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid image dimensions or missing pixels." );
        }

        const bool compressed{ IsBlockCompressed( image->mFormat ) };
        core::usize expected{};
        core::u32 width{ image->mWidth }, height{ image->mHeight };
        if ( !image->mMipCount || image->mMipCount > 32 ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid image mip count." );
        }
        for ( core::u32 mip{}; mip < image->mMipCount; ++mip ) {
            expected += GetImageLevelBytes( image->mFormat, width, height );
            if ( width == 1 && height == 1 && mip + 1 < image->mMipCount ) {
                MKT_THROW_RUNTIME_ERROR( "Image mip chain extends past one texel." );
            }
            width = eastl::max( 1u, width / 2 );
            height = eastl::max( 1u, height / 2 );
        }

        if ( image->mBufferSpan->GetSize() != expected || ( !compressed && image->mChannels != 4 ) ) {
            MKT_THROW_RUNTIME_ERROR( "Image pixel size does not match its dimensions and format." );
        }
    }

    struct KtxDeleter {
        auto operator()( ktxTexture2* texture ) const -> void {
            ktxTexture_Destroy( ktxTexture( texture ) );
        }
    };
    using KtxImagePtr = eastl::unique_ptr<ktxTexture2, KtxDeleter>;

    static auto CheckKtx( KTX_error_code status ) -> void {
        if ( status != KTX_SUCCESS ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Ktx2 error: {}", ktxErrorString( status ) ) );
        }
    }

    auto IsKtx2( const void* data, core::usize size ) -> bool {
        return data && size >= kKtx2Signature.size() &&
               std::memcmp( data, kKtx2Signature.data(), kKtx2Signature.size() ) == 0;
    }

    static auto WriteImageUint8( const filesystem::Path& path, const void* data, core::u32 width, core::u32 height ) -> void {
        MKT_BEGIN_PROFILER();
        constexpr core::u32 kChannelNumber{ 4 };

        if ( !stbi_write_png( path.GetAbsolute().c_str(), width, height, kChannelNumber, data, width * kChannelNumber ) ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Could not write PNG image: {}", path.GetAbsolute() ) );
        }
    }

    static auto WriteImageFloat32( const filesystem::Path& path, const void* data, core::u32 width, core::u32 height ) -> void {
        MKT_BEGIN_PROFILER();
        constexpr core::u32 kChannelNumber{ 4 };

        if ( !stbi_write_hdr( path.GetAbsolute().c_str(), width, height, kChannelNumber, core::as<const float*>( data ) ) ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Could not write HDR image: {}", path.GetAbsolute() ) );
        }
    }


    auto ProcessImage2D( const filesystem::Path& filepath, bool preserve16Bit ) -> ImageHandle {
        MKT_BEGIN_PROFILER();
        return ProcessImage2D( filesystem::FileService::Get()->ReadFile( filepath ), preserve16Bit );
    }


    auto WriteImage( const filesystem::Path& path, const void* data, core::u32 width, core::u32 height, ImageFormat format ) -> void {
        MKT_BEGIN_PROFILER();

        switch ( format ) {
            case ImageFormat::eRGBA8_UINT:
                WriteImageUint8( path, data, width, height );
                break;
            case ImageFormat::eRGBA32_FLOAT:
                WriteImageFloat32( path, data, width, height );
                break;
            default:;
        }
    }

    auto ProcessImage2D( const void* data, core::usize sizeBytes, ImageFormat format ) -> ImageHandle {
        MKT_BEGIN_PROFILER();

        if ( !data || !sizeBytes || sizeBytes > static_cast<core::usize>( std::numeric_limits<int>::max() ) ) {
            MKT_THROW_RUNTIME_ERROR( "Image data is empty or exceeds the decoder size limit." );
        }
        // Container contents determine the format, not the filename or stb output hint.
        if ( IsKtx2( data, sizeBytes ) ) {
            return ProcessImageCompressed( data, sizeBytes );
        }

        const auto* encoded{ static_cast<const stbi_uc*>( data ) };
        const auto size{ static_cast<int>( sizeBytes ) };
        core::i32 width{};
        core::i32 height{};
        core::i32 channels{};

        if ( !stbi_info_from_memory( encoded, size, &width, &height, &channels ) ||
             width <= 0 || height <= 0 || width > 16384 || height > 16384 ) {
            MKT_THROW_RUNTIME_ERROR( "Unsupported image header or dimensions (maximum 16384)." );
        }

        if ( format != ImageFormat::eRGBA8_UINT && format != ImageFormat::eRGBA32_FLOAT ) {
            MKT_THROW_RUNTIME_ERROR( "stb image decoding requires RGBA8 or RGBA32F output." );
        }

        const bool hdr{ format == ImageFormat::eRGBA32_FLOAT };

        if ( hdr && stbi_is_16_bit_from_memory( encoded, size ) ) {
            // stbi_loadf promotes LDR through its color/gamma conversion path.
            // Decode 16-bit numerical data directly to retain every input level.
            const auto release16{ []( stbi_us* pixels ) {
                stbi_image_free( pixels );
            } };
            eastl::unique_ptr<stbi_us, decltype( release16 )> pixels{
                stbi_load_16_from_memory( encoded, size, &width, &height, &channels, STBI_rgb_alpha ), release16
            };

            if ( !pixels ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "Image decode failed: {}", stbi_failure_reason() ) );
            }

            eastl::vector<core::f32> samples( static_cast<core::usize>( width ) * height * 4 );

            for ( core::usize i{}; i < samples.size(); ++i ) {
                samples[i] = pixels.get()[i] / 65535.0f;
            }

            auto result{ ImageHandle::New() };
            result->mWidth = width;
            result->mHeight = height;
            result->mChannels = 4;
            result->mFormat = ImageFormat::eRGBA32_FLOAT;
            result->mBufferSpan = memory::BufferSpanHandle::New( samples.data(), samples.size() * sizeof( core::f32 ) );
            return result;
        }

        void* decoded{ hdr ? static_cast<void*>( stbi_loadf_from_memory( encoded, size, &width, &height, &channels, STBI_rgb_alpha ) ) : 
            static_cast<void*>( stbi_load_from_memory( encoded, size, &width, &height, &channels, STBI_rgb_alpha ) ) };

        if ( !decoded ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Image decode failed: {}", stbi_failure_reason() ) );
        }

        const auto release{ []( core::ubyte* pixels ) {
            stbi_image_free( pixels );
        } };
        eastl::unique_ptr<core::ubyte, decltype( release )> pixels{ static_cast<core::ubyte*>( decoded ), release };

        auto result{ ImageHandle::New() };
        result->mWidth = width;
        result->mHeight = height;
        result->mChannels = 4;
        result->mFormat = format;
        result->mBufferSpan = memory::BufferSpanHandle::New( decoded, core::usize{ static_cast<core::u32>( width ) } * height * 4 * ( hdr ? sizeof( core::f32 ) : 1 ) );
        return result;
    }

    auto ProcessImage2D( filesystem::FileHandle file, bool preserve16Bit ) -> ImageHandle {
        MKT_BEGIN_PROFILER();
        ImageHandle result{ ImageHandle::CreateEmpty() };

        if ( file.IsEmpty() ) {
            return result;
        }

        const auto size{ file->GetContentsString().size() };

        if ( !size || size > static_cast<core::usize>( std::numeric_limits<int>::max() ) ) {
            MKT_THROW_RUNTIME_ERROR( "Image file is empty or exceeds the decoder size limit." );
        }

        const auto* bytes{ reinterpret_cast<const stbi_uc*>( file->GetContentsBytes() ) };
        const bool hdr{ stbi_is_hdr_from_memory( bytes, static_cast<int>( size ) ) != 0 ||
                        ( preserve16Bit && stbi_is_16_bit_from_memory( bytes, static_cast<int>( size ) ) != 0 ) };
        result = ProcessImage2D( bytes, size, hdr ? ImageFormat::eRGBA32_FLOAT : ImageFormat::eRGBA8_UINT );
        result->mFileHandle = file;

        return result;
    }

    auto GetTextureFormat( ImageFormat format, TextureKind kind ) -> rhi::Format {
        using rhi::Format;
        const bool isColor{ kind == TextureKind::eColor };

        switch ( format ) {
            case ImageFormat::eRGBA8_UINT:
                return isColor ? Format::eSRGBA8_UNORM : Format::eRGBA8_UNORM;
            case ImageFormat::eRGBA32_FLOAT:
                return Format::eRGBA32_FLOAT;
            case ImageFormat::eCompressed_BC4:
                return Format::eBC4_UNORM;
            case ImageFormat::eCompressed_BC5:
                return Format::eBC5_UNORM;
            case ImageFormat::eCompressed_BC6:
                return Format::eBC6H_UFLOAT;
            case ImageFormat::eCompressed_BC7:
                return isColor ? Format::eBC7_UNORM_SRGB : Format::eBC7_UNORM;
            case ImageFormat::eCompressed_ASTC:
                return isColor ? Format::eASTC4X4_UNORM_SRGB : Format::eASTC4X4_UNORM;
            default:
                MKT_THROW_RUNTIME_ERROR( "Unsupported texture image format." );
        }
    }

    auto DescribeTexture( const Image& image ) -> rhi::TextureCreateDescription {
        return rhi::TextureCreateDescription{}
            .SetWidth( image.mWidth )
            .SetHeight( image.mHeight )
            .SetMipCount( image.mMipCount )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetFormat( GetTextureFormat( image.mFormat, image.mKind ) )
            .SetUsage( rhi::TextureUsageFlagsBits::CopyDest );
    }

    auto WriteImageCompressed( const filesystem::Path& path, const ImageHandle& image, eastl::string_view stamp ) -> void {
        ValidateImage( image );
        // VkFormat values are the KTX2 wire format, independent of the active RHI.
        ktxTextureCreateInfo info{};

        switch ( image->mFormat ) {
            case ImageFormat::eCompressed_BC4:
                info.vkFormat = VK_FORMAT_BC4_UNORM_BLOCK;
                break;
            case ImageFormat::eCompressed_BC5:
                info.vkFormat = VK_FORMAT_BC5_UNORM_BLOCK;
                break;
            case ImageFormat::eCompressed_BC6:
                info.vkFormat = VK_FORMAT_BC6H_UFLOAT_BLOCK;
                break;
            case ImageFormat::eCompressed_BC7:
                info.vkFormat = VK_FORMAT_BC7_UNORM_BLOCK;
                break;
            case ImageFormat::eCompressed_ASTC:
                info.vkFormat = VK_FORMAT_ASTC_4x4_UNORM_BLOCK;
                break;
            case ImageFormat::eRGBA8_UINT:
                info.vkFormat = VK_FORMAT_R8G8B8A8_UNORM;
                break;
            case ImageFormat::eRGBA32_FLOAT:
                info.vkFormat = VK_FORMAT_R32G32B32A32_SFLOAT;
                break;
            default:
                MKT_THROW_RUNTIME_ERROR( "KTX2 files hold BC4 to BC7, ASTC or plain RGBA here." );
        }

        info.baseWidth = image->mWidth;
        info.baseHeight = image->mHeight;
        info.baseDepth = 1;
        info.numDimensions = 2;
        info.numLevels = image->mMipCount;
        info.numLayers = 1;
        info.numFaces = 1;

        // Let the KTX container own a copy of the source pixels before encoding it.
        ktxTexture2* texture{};
        CheckKtx( ktxTexture2_Create( &info, KTX_TEXTURE_CREATE_ALLOC_STORAGE, &texture ) );

        core::usize offset{};
        KtxImagePtr owned{ texture };
        core::u32 width{ image->mWidth };
        core::u32 height{ image->mHeight };

        for ( core::u32 mip{}; mip < image->mMipCount; ++mip ) {
            const auto size{ GetImageLevelBytes( image->mFormat, width, height ) };
            CheckKtx( ktxTexture_SetImageFromMemory( ktxTexture( texture ), mip, 0, 0, core::as<const ktx_uint8_t *>( image->mBufferSpan->GetData() ) + offset, size ) );
            
            offset += size;
            width = eastl::max( 1u, width / 2 );
            height = eastl::max( 1u, height / 2 );
        }

        if ( !stamp.empty() ) {
            CheckKtx( ktxHashList_AddKVPair( &texture->kvDataHead, kImageStampKey.data(), static_cast<unsigned int>( stamp.size() ), stamp.data() ) );
        }

        CheckKtx( ktxTexture2_DeflateZstd( texture, kKtxCompressionLevel ) );

        // Retain the encoded allocation until the complete cache write succeeds.
        ktx_size_t size{};
        ktx_uint8_t* bytes{};
        CheckKtx( ktxTexture_WriteToMemory( ktxTexture( texture ), &bytes, &size ) );
        const auto release{ []( ktx_uint8_t* data ) {
            std::free( data );
        } };

        eastl::unique_ptr<ktx_uint8_t, decltype( release )> data{ bytes, release };

        if ( !filesystem::ReplaceFileContents( path, bytes, size ) ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot write the compressed texture file." );
        }
    }

    auto ProcessImageCompressed( filesystem::FileHandle file ) -> ImageHandle {
        if ( !file ) {
            MKT_THROW_RUNTIME_ERROR( "Missing KTX2 image file." );
        }

        return ProcessImageCompressed( file->GetContentsBytes(), file->GetContentsString().size() );
    }

    // What the numbers mean is the reader's to say, so both spellings of a color format do.
    auto GetKtxImageFormat( const core::u32 vulkanFormat ) -> ImageFormat {
        switch ( vulkanFormat ) {
            case VK_FORMAT_BC4_UNORM_BLOCK:
                return ImageFormat::eCompressed_BC4;
            case VK_FORMAT_BC5_UNORM_BLOCK:
                return ImageFormat::eCompressed_BC5;
            case VK_FORMAT_BC6H_UFLOAT_BLOCK:
                return ImageFormat::eCompressed_BC6;
            case VK_FORMAT_BC7_UNORM_BLOCK:
            case VK_FORMAT_BC7_SRGB_BLOCK:
                return ImageFormat::eCompressed_BC7;
            case VK_FORMAT_ASTC_4x4_UNORM_BLOCK:
            case VK_FORMAT_ASTC_4x4_SRGB_BLOCK:
                return ImageFormat::eCompressed_ASTC;
            case VK_FORMAT_R8G8B8A8_UNORM:
            case VK_FORMAT_R8G8B8A8_SRGB:
                return ImageFormat::eRGBA8_UINT;
            case VK_FORMAT_R32G32B32A32_SFLOAT:
                return ImageFormat::eRGBA32_FLOAT;
            default:
                MKT_THROW_RUNTIME_ERROR( "Unsupported KTX2 image format." );
        }
    }

    auto ProcessImageCompressed( const void* data, core::usize sizeBytes ) -> ImageHandle {
        if ( !IsKtx2( data, sizeBytes ) ) {
            MKT_THROW_RUNTIME_ERROR( "Expected a KTX2 image signature." );
        }

        ktxTexture2* texture{};
        CheckKtx( ktxTexture2_CreateFromMemory( static_cast<const ktx_uint8_t*>( data ),
            sizeBytes, KTX_TEXTURE_CREATE_NO_FLAGS, &texture ) );
        KtxImagePtr owned{ texture };

        if ( texture->numDimensions != 2 || !texture->numLevels || texture->numLevels > 32 || texture->numLayers != 1 ||
             texture->numFaces != 1 || texture->isArray || !texture->baseWidth || !texture->baseHeight ||
             texture->baseWidth > kMaximumImageSize || texture->baseHeight > kMaximumImageSize ||
             ( texture->supercompressionScheme != KTX_SS_NONE && texture->supercompressionScheme != KTX_SS_ZSTD ) ) {
            MKT_THROW_RUNTIME_ERROR( "Unsupported KTX2 image layout (requires 2D, plain or Zstandard)." );
        }

        auto image{ ImageHandle::New() };

        image->mFormat = GetKtxImageFormat( texture->vkFormat );

        CheckKtx( ktxTexture_LoadImageData( ktxTexture( texture ), nullptr, 0 ) );
        image->mWidth = texture->baseWidth;
        image->mHeight = texture->baseHeight;
        image->mMipCount = texture->numLevels;
        image->mChannels = image->mFormat == ImageFormat::eCompressed_BC6 ? 3 : 4;
        eastl::vector<core::ubyte> pixels{};
        core::u32 width{ image->mWidth }, height{ image->mHeight };
        for ( core::u32 mip{}; mip < image->mMipCount; ++mip ) {
            const auto size{ GetImageLevelBytes( image->mFormat, width, height ) };
            ktx_size_t offset{};
            CheckKtx( ktxTexture_GetImageOffset( ktxTexture( texture ), mip, 0, 0, &offset ) );
            if ( ktxTexture_GetImageSize( ktxTexture( texture ), mip ) != size || offset > texture->dataSize || size > texture->dataSize - offset ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid KTX2 mip byte count." );
            }
            pixels.insert( pixels.end(), texture->pData + offset, texture->pData + offset + size );
            width = eastl::max( 1u, width / 2 );
            height = eastl::max( 1u, height / 2 );
        }
        image->mBufferSpan = memory::BufferSpanHandle::New( pixels.data(), pixels.size() );
        ValidateImage( image );
        return image;
    }

    auto LoadCachedImage( const filesystem::Path& path, eastl::string_view stamp ) -> ImageHandle {
        MKT_BEGIN_PROFILER();

        try {
            const auto file{ TextureFile::Open( path ) };

            if ( !file || file->GetStamp() != stamp ) {
                return {};
            }

            auto image{ file->Read( 0 ) };
            filesystem::CacheDirectories::Touch( path );

            return image;
        } catch ( const std::exception& error ) {
            // An interrupted or damaged cache file can always be rebuilt.
            MKT_CORE_LOGGER_WARN( "Rebuilding the cached image '{}': {}", path.GetC_Str(), error.what() );
            return {};
        }
    }

}// namespace mikoto::asset
