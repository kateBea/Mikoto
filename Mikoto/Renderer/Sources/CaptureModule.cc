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

#include <EASTL/numeric_limits.h>
#include <EASTL/vector.h>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Assets/ImageProcessing.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Rhi/Utility.hh>
#include <Renderer/ForwardRenderer/Passes/CaptureModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>

namespace mikoto::renderer {

    /** Each pixel the mean of factor times factor, without what is left at the right and the bottom. */
    static auto Shrink( const eastl::vector<core::u8> &pixels, const core::uint2 &size, const core::u32 factor ) -> eastl::vector<core::u8> {
        static constexpr core::u32 kChannels{ 4 };
        const auto result{ size / factor };
        eastl::vector<core::u8> shrunk( core::usize{ result.x } * result.y * kChannels );

        for ( core::u32 y{}; y < result.y; ++y ) {
            for ( core::u32 x{}; x < result.x; ++x ) {
                for ( core::u32 channel{}; channel < kChannels; ++channel ) {
                    core::u32 sum{};

                    for ( core::u32 row{}; row < factor; ++row ) {
                        const auto first{ ( core::usize{ y * factor + row } * size.x + x * factor ) * kChannels + channel };

                        for ( core::u32 column{}; column < factor; ++column ) {
                            sum += pixels[first + column * kChannels];
                        }
                    }

                    shrunk[( core::usize{ y } * result.x + x ) * kChannels + channel] = static_cast<core::u8>( sum / ( factor * factor ) );
                }
            }
        }

        return shrunk;
    }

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
        graph.AddTask( FGTask::Transfer( "ImageCapture_Copy", kPassGroup )
            .CopySource( mSource )
            .CopyDestination( mReadback )
            .KeepAlive()
            .RunsWhen( [this] { return mArmed; } )
            .Executes( [this]( TransferContext &ctx, core::Blackboard & ) {
                ctx.CopyTextureToBuffer( mSource, mReadback );
                mArmed = false;
            } ) );
    }

    auto CaptureModule::Arm( FrameGraph &graph, const CaptureRequest &request ) -> bool {
        if ( mArmed || mInFlight || mReadback.mHandle == 0 ) {
            return false;
        }

        mRequest = request;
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

        // BGRA to RGBA: swap the first and third channel of every pixel. What was on the screen is opaque.
        const core::usize size{ core::usize{ width } * height * kBytesPerPixel };
        eastl::vector<core::u8> pixels( bytes, bytes + size );

        for ( core::usize offset{}; offset < size; offset += kBytesPerPixel ) {
            eastl::swap( pixels[offset], pixels[offset + 2] );
            pixels[offset + 3] = eastl::numeric_limits<core::u8>::max();
        }

        core::uint2 pictureSize{ width, height };

        if ( mRequest.mMaxHeight > 0 && height > mRequest.mMaxHeight ) {
            const auto factor{ ( height + mRequest.mMaxHeight - 1 ) / mRequest.mMaxHeight };
            pixels = Shrink( pixels, pictureSize, factor );
            pictureSize /= factor;
        }

        try {
            asset::WriteImage( mRequest.mFile, pixels.data(), pictureSize.x, pictureSize.y, asset::ImageFormat::eRGBA8_UINT );
            MKT_CORE_LOGGER_INFO( "Saved the viewport image to {}.", mRequest.mFile.GetC_Str() );
        } catch ( const std::exception &exception ) {
            MKT_CORE_LOGGER_ERROR( "Image capture failed: {}", exception.what() );
        }
    }
}// namespace mikoto::renderer
