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

#include <format>
#include <limits>
#include <ranges>
#include <stdexcept>
#include <string_view>

#include <EASTL/algorithm.h>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Platform.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>

#include <Platform/Windows/Windows.hh>

#include <Renderer/Rhi/CommandList.hh>
#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/Utility.hh>
#include <Renderer/Rhi/Pipeline.hh>
#include <Renderer/Rhi/QueryPool.hh>

namespace mikoto::renderer::rhi {

    using namespace mikoto::core;

    auto GetTextureBarrier( ITexture* texture, const ResourceUsage& before,
        const ResourceUsage& after, const TextureSubresourceSet& range ) -> TextureBarrierDescription {
        return TextureBarrierDescription{}
            .SetTexture( texture )
            .SetSubresourceSet( range )
            .SetBeforeLayout( before.mLayout )
            .SetBeforeStage( before.mStages )
            .SetBeforeAccess( before.mAccess )
            .SetAfterLayout( after.mLayout )
            .SetAfterStage( after.mStages )
            .SetAfterAccess( after.mAccess );
    }

    // Format mapping table. The rows must be in the exactly same order as Format enum members are defined.
    static constexpr FormatInfo kFormatInfo[]{
        { Format::eUnknown, "UNKNOWN", 0, 0, FormatKind::Integer, false, false, false, false, false, false, false, false },
        { Format::eR8_UINT, "R8_UINT", 1, 1, FormatKind::Integer, true, false, false, false, false, false, false, false },
        { Format::eR8_SINT, "R8_SINT", 1, 1, FormatKind::Integer, true, false, false, false, false, false, true, false },
        { Format::eR8_UNORM, "R8_UNORM", 1, 1, FormatKind::Normalized, true, false, false, false, false, false, false, false },
        { Format::eR8_SNORM, "R8_SNORM", 1, 1, FormatKind::Normalized, true, false, false, false, false, false, true, false },
        { Format::eRG8_UINT, "RG8_UINT", 2, 1, FormatKind::Integer, true, true, false, false, false, false, false, false },
        { Format::eRG8_SINT, "RG8_SINT", 2, 1, FormatKind::Integer, true, true, false, false, false, false, true, false },
        { Format::eRG8_UNORM, "RG8_UNORM", 2, 1, FormatKind::Normalized, true, true, false, false, false, false, false, false },
        { Format::eRG8_SNORM, "RG8_SNORM", 2, 1, FormatKind::Normalized, true, true, false, false, false, false, true, false },
        { Format::eR16_UINT, "R16_UINT", 2, 1, FormatKind::Integer, true, false, false, false, false, false, false, false },
        { Format::eR16_SINT, "R16_SINT", 2, 1, FormatKind::Integer, true, false, false, false, false, false, true, false },
        { Format::eR16_UNORM, "R16_UNORM", 2, 1, FormatKind::Normalized, true, false, false, false, false, false, false, false },
        { Format::eR16_SNORM, "R16_SNORM", 2, 1, FormatKind::Normalized, true, false, false, false, false, false, true, false },
        { Format::eR16_FLOAT, "R16_FLOAT", 2, 1, FormatKind::Float, true, false, false, false, false, false, true, false },
        { Format::eBGRA4_UNORM, "BGRA4_UNORM", 2, 1, FormatKind::Normalized, true, true, true, true, false, false, false, false },
        { Format::eB5G6R5_UNORM, "B5G6R5_UNORM", 2, 1, FormatKind::Normalized, true, true, true, false, false, false, false, false },
        { Format::eB5G5R5A1_UNORM, "B5G5R5A1_UNORM", 2, 1, FormatKind::Normalized, true, true, true, true, false, false, false, false },
        { Format::eRGBA8_UINT, "RGBA8_UINT", 4, 1, FormatKind::Integer, true, true, true, true, false, false, false, false },
        { Format::eRGBA8_SINT, "RGBA8_SINT", 4, 1, FormatKind::Integer, true, true, true, true, false, false, true, false },
        { Format::eRGBA8_UNORM, "RGBA8_UNORM", 4, 1, FormatKind::Normalized, true, true, true, true, false, false, false, false },
        { Format::eRGBA8_SNORM, "RGBA8_SNORM", 4, 1, FormatKind::Normalized, true, true, true, true, false, false, true, false },
        { Format::eBGRA8_UNORM, "BGRA8_UNORM", 4, 1, FormatKind::Normalized, true, true, true, true, false, false, false, false },
        { Format::eBGRX8_UNORM, "BGRX8_UNORM", 4, 1, FormatKind::Normalized, true, true, true, false, false, false, false, false },
        { Format::eSRGBA8_UNORM, "SRGBA8_UNORM", 4, 1, FormatKind::Normalized, true, true, true, true, false, false, false, true },
        { Format::eSBGRA8_UNORM, "SBGRA8_UNORM", 4, 1, FormatKind::Normalized, true, true, true, true, false, false, false, true },
        { Format::eSBGRX8_UNORM, "SBGRX8_UNORM", 4, 1, FormatKind::Normalized, true, true, true, false, false, false, false, true },
        { Format::eR10G10B10A2_UNORM, "R10G10B10A2_UNORM", 4, 1, FormatKind::Normalized, true, true, true, true, false, false, false, false },
        { Format::eR11G11B10_FLOAT, "R11G11B10_FLOAT", 4, 1, FormatKind::Float, true, true, true, false, false, false, false, false },
        { Format::eRG16_UINT, "RG16_UINT", 4, 1, FormatKind::Integer, true, true, false, false, false, false, false, false },
        { Format::eRG16_SINT, "RG16_SINT", 4, 1, FormatKind::Integer, true, true, false, false, false, false, true, false },
        { Format::eRG16_UNORM, "RG16_UNORM", 4, 1, FormatKind::Normalized, true, true, false, false, false, false, false, false },
        { Format::eRG16_SNORM, "RG16_SNORM", 4, 1, FormatKind::Normalized, true, true, false, false, false, false, true, false },
        { Format::eRG16_FLOAT, "RG16_FLOAT", 4, 1, FormatKind::Float, true, true, false, false, false, false, true, false },
        { Format::eR32_UINT, "R32_UINT", 4, 1, FormatKind::Integer, true, false, false, false, false, false, false, false },
        { Format::eR32_SINT, "R32_SINT", 4, 1, FormatKind::Integer, true, false, false, false, false, false, true, false },
        { Format::eR32_FLOAT, "R32_FLOAT", 4, 1, FormatKind::Float, true, false, false, false, false, false, true, false },
        { Format::eRGBA16_UINT, "RGBA16_UINT", 8, 1, FormatKind::Integer, true, true, true, true, false, false, false, false },
        { Format::eRGBA16_SINT, "RGBA16_SINT", 8, 1, FormatKind::Integer, true, true, true, true, false, false, true, false },
        { Format::eRGBA16_FLOAT, "RGBA16_FLOAT", 8, 1, FormatKind::Float, true, true, true, true, false, false, true, false },
        { Format::eRGBA16_UNORM, "RGBA16_UNORM", 8, 1, FormatKind::Normalized, true, true, true, true, false, false, false, false },
        { Format::eRGBA16_SNORM, "RGBA16_SNORM", 8, 1, FormatKind::Normalized, true, true, true, true, false, false, true, false },
        { Format::eRG32_UINT, "RG32_UINT", 8, 1, FormatKind::Integer, true, true, false, false, false, false, false, false },
        { Format::eRG32_SINT, "RG32_SINT", 8, 1, FormatKind::Integer, true, true, false, false, false, false, true, false },
        { Format::eRG32_FLOAT, "RG32_FLOAT", 8, 1, FormatKind::Float, true, true, false, false, false, false, true, false },
        { Format::eRGB32_UINT, "RGB32_UINT", 12, 1, FormatKind::Integer, true, true, true, false, false, false, false, false },
        { Format::eRGB32_SINT, "RGB32_SINT", 12, 1, FormatKind::Integer, true, true, true, false, false, false, true, false },
        { Format::eRGB32_FLOAT, "RGB32_FLOAT", 12, 1, FormatKind::Float, true, true, true, false, false, false, true, false },
        { Format::eRGBA32_UINT, "RGBA32_UINT", 16, 1, FormatKind::Integer, true, true, true, true, false, false, false, false },
        { Format::eRGBA32_SINT, "RGBA32_SINT", 16, 1, FormatKind::Integer, true, true, true, true, false, false, true, false },
        { Format::eRGBA32_FLOAT, "RGBA32_FLOAT", 16, 1, FormatKind::Float, true, true, true, true, false, false, true, false },
        { Format::eD16, "D16", 2, 1, FormatKind::DepthStencil, false, false, false, false, true, false, false, false },
        { Format::eD24S8, "D24S8", 4, 1, FormatKind::DepthStencil, false, false, false, false, true, true, false, false },
        { Format::eX24G8_UINT, "X24G8_UINT", 4, 1, FormatKind::Integer, false, false, false, false, false, true, false, false },
        { Format::eD32, "D32", 4, 1, FormatKind::DepthStencil, false, false, false, false, true, false, false, false },
        { Format::eD32S8, "D32S8", 8, 1, FormatKind::DepthStencil, false, false, false, false, true, true, false, false },
        { Format::eX32G8_UINT, "X32G8_UINT", 8, 1, FormatKind::Integer, false, false, false, false, false, true, false, false },
        { Format::eBC1_UNORM, "BC1_UNORM", 8, 4, FormatKind::Normalized, true, true, true, true, false, false, false, false },
        { Format::eBC1_UNORM_SRGB, "BC1_UNORM_SRGB", 8, 4, FormatKind::Normalized, true, true, true, true, false, false, false, true },
        { Format::eBC2_UNORM, "BC2_UNORM", 16, 4, FormatKind::Normalized, true, true, true, true, false, false, false, false },
        { Format::eBC2_UNORM_SRGB, "BC2_UNORM_SRGB", 16, 4, FormatKind::Normalized, true, true, true, true, false, false, false, true },
        { Format::eBC3_UNORM, "BC3_UNORM", 16, 4, FormatKind::Normalized, true, true, true, true, false, false, false, false },
        { Format::eBC3_UNORM_SRGB, "BC3_UNORM_SRGB", 16, 4, FormatKind::Normalized, true, true, true, true, false, false, false, true },
        { Format::eBC4_UNORM, "BC4_UNORM", 8, 4, FormatKind::Normalized, true, false, false, false, false, false, false, false },
        { Format::eBC4_SNORM, "BC4_SNORM", 8, 4, FormatKind::Normalized, true, false, false, false, false, false, true, false },
        { Format::eBC5_UNORM, "BC5_UNORM", 16, 4, FormatKind::Normalized, true, true, false, false, false, false, false, false },
        { Format::eBC5_SNORM, "BC5_SNORM", 16, 4, FormatKind::Normalized, true, true, false, false, false, false, true, false },
        { Format::eBC6H_UFLOAT, "BC6H_UFLOAT", 16, 4, FormatKind::Float, true, true, true, false, false, false, false, false },
        { Format::eBC6H_SFLOAT, "BC6H_SFLOAT", 16, 4, FormatKind::Float, true, true, true, false, false, false, true, false },
        { Format::eBC7_UNORM, "BC7_UNORM", 16, 4, FormatKind::Normalized, true, true, true, true, false, false, false, false },
        { Format::eBC7_UNORM_SRGB, "BC7_UNORM_SRGB", 16, 4, FormatKind::Normalized, true, true, true, true, false, false, false, true },
        { Format::eASTC4X4_UNORM, "ASTC4X4_UNORM", 16, 4, FormatKind::Normalized, true, true, true, true, false, false, false, false },
        { Format::eASTC4X4_UNORM_SRGB, "ASTC4X4_UNORM_SRGB", 16, 4, FormatKind::Normalized, true, true, true, true, false, false, false, true },
        { Format::eNV12, "NV12", 6, 2, FormatKind::Normalized, true, true, true, false, false, false, false, false },
    };

    using namespace core;

    auto InferAPI( eastl::string_view apiName ) -> GraphicsAPI {
        MKT_BEGIN_PROFILER();

        if ( apiName.empty() ) {
            return GraphicsAPI::eInvalid;
        }

        eastl::string normalized{ apiName };
        eastl::transform(
            normalized.begin(),
            normalized.end(),
            normalized.begin(),
            []( char c ) {
            return core::as<char>( string::ToLower( c ) );
        } );

        if ( normalized == "vulkan" || normalized == "vk" ) {
            return GraphicsAPI::eVulkan;
        }

        if ( normalized == "d3d12" || normalized == "directx12" || normalized == "direct3d12" ) {
            return GraphicsAPI::eD3D12;
        }

        if ( normalized == "opengl" || normalized == "gl" || normalized == "opengl46" || normalized == "ogl" ) {
            return GraphicsAPI::eOpenGL;
        }

        if ( normalized == "opengles" || normalized == "gles" || normalized == "es" ) {
            return GraphicsAPI::eOpenGLES;
        }

        if ( normalized == "d3d11" || normalized == "directx11" || normalized == "direct3d11" ) {
            return GraphicsAPI::eD3D11;
        }

        return GraphicsAPI::eInvalid;
    }

    auto GetGraphicsApiName( GraphicsAPI api ) -> core::cstr {
        switch ( api ) {
            case GraphicsAPI::eVulkan: return "Vulkan";
            case GraphicsAPI::eD3D12: return "DirectX 12";
            case GraphicsAPI::eD3D11: return "DirectX 11";
            case GraphicsAPI::eOpenGL: return "OpenGL";
            case GraphicsAPI::eOpenGLES: return "OpenGL ES";
            case GraphicsAPI::eNull: return "None";
            default: return nullptr;
        }
    }

    auto GetGraphicsApiKey( const GraphicsAPI api ) -> core::cstr {
        switch ( api ) {
            case GraphicsAPI::eVulkan: return "vulkan";
            case GraphicsAPI::eD3D12: return "d3d12";
            case GraphicsAPI::eD3D11: return "d3d11";
            case GraphicsAPI::eOpenGL: return "opengl";
            case GraphicsAPI::eOpenGLES: return "opengles";
            default: return nullptr;
        }
    }

    auto IsGraphicsApiAvailable( const GraphicsAPI api ) -> bool {
        switch ( api ) {
            case GraphicsAPI::eVulkan:
            case GraphicsAPI::eOpenGL:
            case GraphicsAPI::eOpenGLES:
            case GraphicsAPI::eNull:
                return true;
            case GraphicsAPI::eD3D12:
            case GraphicsAPI::eD3D11:
#if defined( MIKOTO_PLATFORM_WINDOWS )
                return true;
#else
                return false;
#endif
            default:
                return false;
        }
    }

    auto GetFormatInfo( Format format ) -> const FormatInfo & {
        MKT_BEGIN_PROFILER();

        if ( core::u32( format ) >= core::u32( Format::eCount ) ) {
            return kFormatInfo[0];// UNKNOWN
        }

        const FormatInfo &info = kFormatInfo[core::u32( format )];
        assert( info.mFormat == format );
        return info;
    }

    MKT_NODISCARD static auto GetTextureMipUploadRegion( const ITexture &texture, const FormatInfo &format,
        core::u32 mipLevel ) -> TextureUploadRegion {
        const auto blockSize{ eastl::max( 1u, core::as<core::u32>( format.mBlockSize ) ) };
        const auto width{ eastl::max( 1u, texture.GetWidth() >> mipLevel ) };
        const auto height{ eastl::max( 1u, texture.GetHeight() >> mipLevel ) };
        const auto depth{ texture.GetDimension() == TextureDimension::eTexture3D
            ? eastl::max( 1u, texture.GetDepth() >> mipLevel ) : 1u };

        // Block-compressed tails still occupy a complete block, including 1x1 mips.
        const auto blockColumns{ ( width + blockSize - 1 ) / blockSize };
        const auto blockRows{ ( height + blockSize - 1 ) / blockSize };
        const auto rowPitch{ core::as<core::usize>( blockColumns ) * format.mBytesPerBlock };
        const auto slicePitch{ rowPitch * blockRows };

        return TextureUploadRegion{
            .mMip = mipLevel,
            .mWidth = width,
            .mHeight = height,
            .mDepth = depth,
            .mRowPitch = rowPitch,
            .mSlicePitch = slicePitch,
            .mSize = slicePitch * depth,
        };
    }

    MKT_NODISCARD static auto GetTextureLayerCount( const ITexture &texture ) -> core::u32 {
        constexpr core::u32 kCubeFaceCount{ 6 };
        return texture.GetDimension() == TextureDimension::eTextureCube ? kCubeFaceCount : 1u;
    }

    MKT_NODISCARD static auto DescribeTextureForError( const ITexture &texture ) -> std::string {
        const auto name{ texture.GetDebugName() };

        return std::format( "'{}' ({}x{}x{}, {}, {} mips)",
            name.empty() ? std::string_view{ "<unnamed>" } : std::string_view{ name.data(), name.size() },
            texture.GetWidth(), texture.GetHeight(), texture.GetDepth(),
            GetFormatInfo( texture.GetFormat() ).mName, texture.GetMipLevelCount() );
    }

    auto GetLinearFormat( const Format format ) -> Format {
        switch ( format ) {
            case Format::eSRGBA8_UNORM:
                return Format::eRGBA8_UNORM;
            case Format::eSBGRA8_UNORM:
                return Format::eBGRA8_UNORM;
            case Format::eSBGRX8_UNORM:
                return Format::eBGRX8_UNORM;
            case Format::eBC1_UNORM_SRGB:
                return Format::eBC1_UNORM;
            case Format::eBC2_UNORM_SRGB:
                return Format::eBC2_UNORM;
            case Format::eBC3_UNORM_SRGB:
                return Format::eBC3_UNORM;
            case Format::eBC7_UNORM_SRGB:
                return Format::eBC7_UNORM;
            case Format::eASTC4X4_UNORM_SRGB:
                return Format::eASTC4X4_UNORM;
            default:
                return format;
        }
    }

    auto GetTextureUploadRegions( const ITexture &texture, core::usize byteSize ) -> eastl::vector<TextureUploadRegion> {
        // Mip dimensions use shifts of a 32-bit base extent; larger indices are invalid.
        constexpr core::u32 kMaximumMipCount{ std::numeric_limits<core::u32>::digits };
        const auto mipCount{ texture.GetMipLevelCount() };

        if ( mipCount == 0 || mipCount > kMaximumMipCount ) {
            throw std::invalid_argument( "Invalid mip count for a texture upload." );
        }

        const auto &format{ GetFormatInfo( texture.GetFormat() ) };
        const auto layerCount{ GetTextureLayerCount( texture ) };

        // Every mip adds bytes, so the size says how many there are. The GPU Device may make the rest.
        core::u32 uploadMipCount{};
        core::usize uploadSize{};

        while ( uploadMipCount < mipCount && uploadSize < byteSize ) {
            uploadSize += GetTextureMipUploadRegion( texture, format, uploadMipCount ).mSize * layerCount;
            ++uploadMipCount;
        }

        if ( uploadMipCount == 0 || uploadSize != byteSize ) {
            throw std::invalid_argument( std::format( "Texture {} cannot take {} bytes: its first {} mips need {}.",
                DescribeTextureForError( texture ), byteSize, uploadMipCount, uploadSize ) );
        }

        eastl::vector<TextureUploadRegion> regions{};
        regions.reserve( layerCount * uploadMipCount );

        // Initializer bytes are layer-major, then mip-major. All backends consume
        // these same packed offsets; API-specific alignment is handled by the uploader.
        core::usize offset{};
        for ( core::u32 layer{}; layer < layerCount; ++layer ) {
            for ( core::u32 mipLevel{}; mipLevel < uploadMipCount; ++mipLevel ) {
                auto region{ GetTextureMipUploadRegion( texture, format, mipLevel ) };
                region.mLayer = layer;
                region.mOffset = offset;
                offset += region.mSize;
                regions.push_back( region );
            }
        }

        return regions;
    }

    auto GetTextureReadbackRowSize( const ITexture& texture, const Rect& region, core::usize capacity ) -> core::usize {
        const auto& format{ GetFormatInfo( texture.GetFormat() ) };
        if ( texture.GetDimension() != TextureDimension::eTexture2D || texture.GetSampleCount() != Multisampling::eMsaaX1 ||
             !( texture.GetTextureUsage() & TextureUsageFlagsBits::CopySource ) || !format.mBytesPerBlock ||
             format.mBlockSize != 1 || format.mHasDepth || format.mHasStencil ) {
            return {};
        }

        if ( region.mMinX < 0 || region.mMinY < 0 || region.mMaxX <= region.mMinX || region.mMaxY <= region.mMinY ||
             core::as<core::u32>( region.mMaxX ) > texture.GetWidth() || core::as<core::u32>( region.mMaxY ) > texture.GetHeight() ) {
            return {};
        }

        const auto width{ core::as<core::usize>( region.mMaxX - region.mMinX ) };
        const auto height{ core::as<core::usize>( region.mMaxY - region.mMinY ) };
        if ( width > capacity / height / format.mBytesPerBlock ) {
            return {};
        }

        return width * format.mBytesPerBlock;
    }

    auto GetRenderDimensions( RenderResolution resolution ) -> core::uint2 {
        const auto [width, height]{ InferDimensions( resolution ) };
        return { static_cast<core::u32>( width ), static_cast<core::u32>( height ) };
    }

    auto InferDimensions( RenderResolution resolution ) -> eastl::pair<float, float> {
        MKT_BEGIN_PROFILER();

        switch ( resolution ) {
            case RenderResolution::e720P:
                return eastl::make_pair( 1280.0f, 720.0f );
            case RenderResolution::e1080P:
                return eastl::make_pair( 1920.0f, 1080.0f );
            case RenderResolution::e1440P:
                return eastl::make_pair( 2560.0f, 1440.0f );
            case RenderResolution::e3120P:
                return eastl::make_pair( 3840.0f, 2160.0f );
            case RenderResolution::eSquare128:
                return eastl::make_pair( 128.0f, 128.0f );
            case RenderResolution::eSquare256:
                return eastl::make_pair( 256.0f, 256.0f );
            case RenderResolution::eSquare512:
                return eastl::make_pair( 512.0f, 512.0f );
        }

        return eastl::make_pair( 1920.0f, 1080.0f );
    }

    auto InferDimensions( RenderResolution resolution, core::u32 mipLevel ) -> eastl::pair<core::u32, core::u32> {
        MKT_BEGIN_PROFILER();
        auto result{ InferDimensions( resolution ) };

        const core::u32 baseWidth{ core::as<core::u32>( result.first ) };
        const core::u32 baseHeight{ core::as<core::u32>( result.second ) };

        core::u32 width{ eastl::max( 1u, baseWidth >> mipLevel ) };
        core::u32 height{ eastl::max( 1u, baseHeight >> mipLevel ) };

        return eastl::make_pair( width, height );
    }

    auto InferDimensions( float width, float height, core::u32 mipLevel ) -> eastl::pair<core::u32, core::u32> {
        MKT_BEGIN_PROFILER();
        core::u32 baseWidth{ core::as<core::u32>( width ) };
        core::u32 baseHeight{ core::as<core::u32>( height ) };

        core::u32 mipWidth{ eastl::max( 1u, baseWidth >> mipLevel ) };
        core::u32 mipHeight{ eastl::max( 1u, baseHeight >> mipLevel ) };

        return { mipWidth, mipHeight };
    }

    auto InferElementCount( Format dataType, core::usize sizeBytes ) -> core::usize {
        MKT_BEGIN_PROFILER();
        const FormatInfo &info{ GetFormatInfo( dataType ) };
        return sizeBytes / info.mBytesPerBlock;
    }

    auto IsBuffer( ResourceType type ) noexcept -> bool {
        MKT_BEGIN_PROFILER();
        return type >= ResourceType::eTypedBuffer_SRV &&
               type <= ResourceType::eConstantBuffer;
    }

    auto IsTexture( ResourceType type ) noexcept -> bool {
        MKT_BEGIN_PROFILER();
        return ( type >= ResourceType::eTexture_SRV && type <= ResourceType::eTexture_UAV ) ||
               type == ResourceType::eSamplerFeedbackTexture_UAV;
    }

    auto IsQueueAny( QueueType target, std::initializer_list<QueueType> comp ) noexcept -> bool {
        return std::ranges::any_of(comp,
            [target](const QueueType type ) {
                return target == type;
            } );
    }

    auto IsSampler( ResourceType type ) noexcept -> bool {
        MKT_BEGIN_PROFILER();
        return type == ResourceType::eSampler ||
               type == ResourceType::eSamplerFeedbackTexture_UAV;
    }

    auto IsMultiple( core::usize value, core::usize compare ) -> bool {
        MKT_BEGIN_PROFILER();
        return value % compare == 0;
    }

    auto NextMultiple( core::usize value, core::usize multiple ) -> core::usize {
        MKT_BEGIN_PROFILER();

        if ( value % multiple == 0 ) {
            return value;
        }

        return value - ( value % multiple ) + multiple;
    }

    auto InferGpuDeviceType( eastl::string_view type ) -> GpuDeviceType {
        MKT_BEGIN_PROFILER();

        if ( type.empty() ) {
            return GpuDeviceType::eInvalid;
        }

        eastl::string normalized{ type };
        eastl::transform(
            normalized.begin(),
            normalized.end(),
            normalized.begin(),
            []( char c ) {
            return core::as<char>( string::ToLower( c ) );
        } );

        if ( normalized == "discrete" ) {
            return GpuDeviceType::eDiscrete;
        }

        if ( normalized == "integrated" ) {
            return GpuDeviceType::eIntegrated;
        }

        if ( normalized == "softwarerasterizer" ) {
            return GpuDeviceType::eSoftwareRasterizer;
        }

        return GpuDeviceType::eInvalid;
    }

    auto GetQueryTypeName( QueryType type ) -> cstr {
        constexpr eastl::array names{ "Timestamp", "Occlusion", "Pipeline statistics", "Transform feedback / stream output",
            "Mesh shader statistics", "Result status", "Video encode feedback", "Performance counters", "Intel performance", "Elapsed timer", "Compacted size" };
        const auto index{ static_cast<core::usize>( type ) };
        return index < names.size() ? names[index] : "Unknown";
    }

    auto GetPipelineStatisticName( PipelineStatistic type ) -> cstr {
        constexpr eastl::array names{ "Input vertices", "Input primitives", "Vertex shader invocations", "Geometry shader invocations",
            "Geometry primitives", "Clipping invocations", "Clipping primitives", "Pixel shader invocations", "Hull patches",
            "Domain shader invocations", "Compute shader invocations", "Task / amplification invocations", "Mesh shader invocations", "Mesh primitives" };
        const auto index{ static_cast<core::usize>( type ) };
        return index < names.size() ? names[index] : "Unknown";
    }

}// namespace mikoto::renderer::rhi
