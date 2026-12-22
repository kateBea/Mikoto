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

#include <bit>
#include <cmath>
#include <filesystem>

#include <EASTL/vector.h>

#include <glm/common.hpp>
#include <glm/gtc/packing.hpp>

#include <Assets/ImageProcessing.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Logging/Logger.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/ReflectionProbes/ReflectionProbeBake.hh>
#include <Renderer/ReflectionProbes/ReflectionProbeWorld.hh>
#include <Renderer/Rhi/GpuDevice.hh>

namespace mikoto::renderer {

    // The smallest cell of a face: one compressed block.
    static constexpr core::u32 kMinCell{ 4 };
    static constexpr core::u32 kChannels{ 4 };
    static constexpr core::f32 kMaxHalf{ 65504.0f };

    auto GetReflectionProbeAtlasSize( core::u32 size ) -> core::uint2 {
        core::u32 height{};

        for ( core::u32 mip{}; mip < static_cast<core::u32>( std::bit_width( size ) ); ++mip ) {
            height += glm::max( size >> mip, kMinCell );
        }

        return { size * kReflectionProbeFaceCount, height };
    }

    auto WriteReflectionProbeBake( const ReflectionProbeBakeFile &file, core::u32 size, eastl::span<const core::u16> texels ) -> bool {
        MKT_BEGIN_PROFILER();

        try {
            const auto extent{ GetReflectionProbeAtlasSize( size ) };
            const auto count{ core::usize{ extent.x } * extent.y * kChannels };

            if ( texels.size() < count ) {
                MKT_THROW_RUNTIME_ERROR( "The cube was not read back whole." );
            }

            // BC6H holds nonnegative finite RGB; the encoder takes floats with an opaque alpha.
            eastl::vector<core::f32> pixels( count );

            for ( core::usize index{}; index < count; ++index ) {
                const auto value{ glm::unpackHalf1x16( texels[index] ) };
                pixels[index] = index % kChannels == kChannels - 1 ? 1.0f : std::isfinite( value ) ? glm::clamp( value, 0.0f, kMaxHalf ) : 0.0f;
            }

            auto image{ asset::ImageHandle::New() };
            image->mWidth = extent.x;
            image->mHeight = extent.y;
            image->mChannels = kChannels;
            image->mFormat = asset::ImageFormat::eRGBA32_FLOAT;
            image->mBufferSpan = memory::BufferSpanHandle::New( pixels.data(), pixels.size() * sizeof( core::f32 ) );

            std::filesystem::create_directories( file.mPath.GetPathTyped<std::filesystem::path>().parent_path() );
            asset::WriteImageCompressed( file.mPath, asset::CompressImage( image ), file.mStamp );
            return true;
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "Reflection probe not saved to '{}': {}", file.mPath.GetC_Str(), error.what() );
            return false;
        }
    }

    auto LoadReflectionProbeBake( const ReflectionProbeBakeFile &file, core::u32 size ) -> rhi::TextureHandle {
        MKT_BEGIN_PROFILER();
        auto image{ asset::LoadCachedImage( file.mPath, file.mStamp ) };
        const auto extent{ GetReflectionProbeAtlasSize( size ) };

        if ( !image || image->mWidth != extent.x || image->mHeight != extent.y ) {
            return {};
        }

        auto *device{ RenderSystem::Get().GetGpuDevice() };
        image = asset::PrepareImageForUpload( image, *device );
        return device->CreateTexture( rhi::TextureCreateDescription{}
            .SetName( "ReflectionProbe_Atlas" )
            .SetImageData( image )
            .SetMipCount( image->mMipCount )
            .SetWidth( image->mWidth )
            .SetHeight( image->mHeight )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetFormat( asset::GetTextureFormat( image->mFormat ) )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopyDest ) );
    }
}// namespace mikoto::renderer
