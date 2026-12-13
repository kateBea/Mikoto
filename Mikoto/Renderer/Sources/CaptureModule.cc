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

#include <EASTL/vector.h>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Assets/ImageProcessing.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Rhi/Utility.hh>
#include <Renderer/ForwardRenderer/Passes/CaptureModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>

namespace mikoto::renderer {

    CaptureModule::CaptureModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto CaptureModule::RegisterCapture( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        // Whole pixels: InferDimensions gives floats.
        const auto dimensions{ rhi::GetRenderDimensions( mResolution ) };
        const core::u32 width{ dimensions.x };
        const core::u32 height{ dimensions.y };

        mSource = graph.GetData<PresentationPassData>().mColorImage;
        mReadback = graph.Create( FGBufferDescription{}
            .SetName( "ImageCapture_Readback" )
            .SetSizeBytes( core::usize{ width } * height * kBytesPerPixel )
            .SetUsage( rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eReadback ) );

        // Nothing in the graph reads the readback buffer: keep the pass from being culled.
        graph.AddTask( FGTask::Transfer( "ImageCapture_Copy" )
            .CopySource( mSource )
            .CopyDestination( mReadback )
            .KeepAlive()
            .Executes( [this]( TransferContext &ctx, core::Blackboard & ) {
                if ( !mArmed ) {
                    return;
                }

                ctx.CopyTextureToBuffer( mSource, mReadback );
                mArmed = false;
            } ) );
    }

    auto CaptureModule::Arm( FrameGraph &graph, const filesystem::Path &file ) -> bool {
        if ( mArmed || mInFlight || mReadback.mHandle == 0 ) {
            return false;
        }

        mFile = file;
        mArmed = true;
        mInFlight = true;

        // One-shot: it waits for the submission of the frame executed next, which records the copy.
        graph.RegisterReadback( [this]( core::Blackboard &, const FGResourceManager &resources ) {
            WriteFile( resources );
        } );

        return true;
    }

    auto CaptureModule::WriteFile( const FGResourceManager &resources ) -> void {
        MKT_BEGIN_PROFILER();

        mInFlight = false;

        // Whole pixels: InferDimensions gives floats.
        const auto dimensions{ rhi::GetRenderDimensions( mResolution ) };
        const core::u32 width{ dimensions.x };
        const core::u32 height{ dimensions.y };
        const auto *bytes{ static_cast<const core::u8 *>( resources.GetBufferMappedAddress( mReadback ) ) };

        if ( !bytes ) {
            MKT_CORE_LOGGER_ERROR( "Image capture failed: the readback buffer is not mapped." );
            return;
        }

        // BGRA to RGBA: swap the first and third channel of every pixel.
        const core::usize size{ core::usize{ width } * height * kBytesPerPixel };
        eastl::vector<core::u8> pixels( bytes, bytes + size );

        for ( core::usize offset{}; offset < size; offset += kBytesPerPixel ) {
            eastl::swap( pixels[offset], pixels[offset + 2] );
        }

        try {
            asset::WriteImage( mFile, pixels.data(), width, height, asset::ImageFormat::eRGBA8_UINT );
            MKT_CORE_LOGGER_INFO( "Saved the viewport image to {}.", mFile.GetC_Str() );
        } catch ( const std::exception &exception ) {
            MKT_CORE_LOGGER_ERROR( "Image capture failed: {}", exception.what() );
        }
    }
}// namespace mikoto::renderer
