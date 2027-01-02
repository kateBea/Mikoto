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

#include <limits>

#include <glm/gtc/packing.hpp>

#include <EASTL/numeric_limits.h>
#include <EASTL/vector.h>

#include <Assets/ImageProcessing.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Modules/PostProcessing/CaptureModule.hh>
#include <Graphics/Modules/PostProcessing/PresentationModule.hh>

#include <Logging/Logger.hh>

#include <Rhi/Utility.hh>

namespace mikoto::graphics {

    // =================================================
    // Pictures for files
    // =================================================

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
            .Executes( [this]( TransferContext &ctx ) {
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
        graph.RegisterReadback( [this]( core::Blackboard &, const FGResources &resources ) {
            WriteFile( resources );
        } );

        return true;
    }

    auto CaptureModule::WriteFile( const FGResources &resources ) -> void {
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

            if ( mRequest.mIsAnnounced ) {
                MKT_CORE_LOGGER_INFO( "Saved the viewport image to {}.", mRequest.mFile.GetC_Str() );
            }
        } catch ( const std::exception &exception ) {
            MKT_CORE_LOGGER_ERROR( "Image capture failed: {}", exception.what() );
        }
    }

    // =================================================
    // Reference pictures
    // =================================================

    auto ReferenceCaptureModule::GetBytesPerPixel() const -> core::u32 {
        return kChannels * ( mFormat == ReferenceCaptureFormat::eRgba32Float ? sizeof( core::f32 ) : sizeof( core::u16 ) );
    }

    auto ReferenceCaptureModule::RegisterCapture( FrameGraph &graph, const FGTextureHandle source, const core::uint2 dimensions,
        const ReferenceCaptureFormat format, const PathAovs &aovs ) -> void {
        MKT_BEGIN_PROFILER();

        mDimensions = dimensions;
        mFormat = format;
        mCopies.clear();

        const core::usize pixels{ core::usize{ mDimensions.x } * mDimensions.y };
        const auto addCopy{ [&]( FGTextureHandle texture, core::usize bytesPerPixel ) {
            mCopies.push_back( Copy{
                .mSource = texture,
                .mReadback = graph.Create( FGBufferDescription{}
                    .SetName( string::Format( "ReferenceCapture_Readback{}", mCopies.size() ) )
                    .SetSizeBytes( pixels * bytesPerPixel )
                    .SetUsage( rhi::BufferUsageFlagsBits::CopyDest )
                    .SetHeapType( rhi::HeapType::eReadback ) ),
            } );
        } };

        addCopy( source, GetBytesPerPixel() );
        if ( aovs.mAlbedoDepth.mHandle ) {
            for ( const auto aov: { aovs.mAlbedoDepth, aovs.mNormal, aovs.mSpecular } ) {
                addCopy( aov, kChannels * sizeof( core::f32 ) );
            }
        }

        // Nothing in the graph reads the readback buffers: keep the pass from being culled.
        auto task{ FGTask::Transfer( "ReferenceCapture_Copy", kPassGroup ) };
        for ( const auto &copy: mCopies ) {
            task.CopySource( copy.mSource ).CopyDestination( copy.mReadback );
        }

        graph.AddTask( task.KeepAlive().RunsWhen( [this] { return mArmed; } )
            .Executes( [this]( TransferContext &ctx ) {
            for ( const auto &copy: mCopies ) {
                ctx.CopyTextureToBuffer( copy.mSource, copy.mReadback );
            }
            mArmed = false;
        } ) );
    }

    auto ReferenceCaptureModule::Arm( FrameGraph &graph ) -> bool {
        if ( mArmed || mInFlight || mCopies.empty() ) {
            return false;
        }

        mArmed = true;
        mInFlight = true;
        mResult.reset();

        // One-shot: it waits for the submission of the frame executed next, which records the copy.
        graph.RegisterReadback( [this]( core::Blackboard &, const FGResources &resources ) {
            Read( resources );
        } );

        return true;
    }

    auto ReferenceCaptureModule::Take() -> eastl::optional<ReferenceImage> {
        auto result{ eastl::move( mResult ) };
        mResult.reset();
        return result;
    }

    auto ReferenceCaptureModule::Read( const FGResources &resources ) -> void {
        MKT_BEGIN_PROFILER();

        mInFlight = false;
        const auto *mapped{ resources.GetBufferMappedAddress( mCopies[eRadianceCopy].mReadback ) };

        if ( !mapped ) {
            MKT_CORE_LOGGER_ERROR( "Reference capture failed: the readback buffer is not mapped." );
            return;
        }

        // RGBA to RGB: the alpha channel carries no radiance.
        const core::usize count{ core::usize{ mDimensions.x } * mDimensions.y };
        ReferenceImage image{ .mWidth = mDimensions.x, .mHeight = mDimensions.y };
        image.mRgb.resize( count * kReferenceChannels );

        // Half floats widen exactly to single precision.
        const auto *full{ static_cast<const core::f32 *>( mapped ) };
        const auto *half{ static_cast<const core::u16 *>( mapped ) };

        for ( core::usize pixel{}; pixel < count; ++pixel ) {
            for ( core::u32 channel{}; channel < kReferenceChannels; ++channel ) {
                const auto source{ pixel * kChannels + channel };
                image.mRgb[pixel * kReferenceChannels + channel] = mFormat == ReferenceCaptureFormat::eRgba32Float ? full[source]
                                                                                                                    : glm::unpackHalf1x16( half[source] );
            }
        }

        ReadAovs( resources, image );
        mResult = eastl::move( image );
    }

    auto ReferenceCaptureModule::ReadAovs( const FGResources &resources, ReferenceImage &image ) const -> void {
        if ( mCopies.size() < eCopyCount ) {
            return;
        }

        const auto *albedoDepth{ static_cast<const core::f32 *>( resources.GetBufferMappedAddress( mCopies[eAlbedoDepthCopy].mReadback ) ) };
        const auto *normal{ static_cast<const core::f32 *>( resources.GetBufferMappedAddress( mCopies[eNormalCopy].mReadback ) ) };
        const auto *specular{ static_cast<const core::f32 *>( resources.GetBufferMappedAddress( mCopies[eSpecularCopy].mReadback ) ) };

        if ( !albedoDepth || !normal || !specular ) {
            MKT_CORE_LOGGER_ERROR( "Reference capture: the AOV readback buffers are not mapped; saving the beauty alone." );
            return;
        }

        const core::usize count{ core::usize{ mDimensions.x } * mDimensions.y };
        image.mAlbedo.resize( count * kReferenceChannels );
        image.mSpecularAlbedo.resize( count * kReferenceChannels );
        image.mNormal.resize( count * kReferenceChannels );
        image.mDepth.resize( count );
        image.mCoverage.resize( count );

        // Alpha of the normal is the share of samples that hit; the depth's alpha is the hit distance
        // times that share, and the normal is the mean over every sample: both divide by it.
        for ( core::usize pixel{}; pixel < count; ++pixel ) {
            const auto *texel{ normal + pixel * kChannels };
            const core::f32 coverage{ texel[3] };
            const glm::vec3 meanNormal{ texel[0], texel[1], texel[2] };
            const glm::vec3 unitNormal{ coverage > 0.0f && glm::length( meanNormal ) > 0.0f ? glm::normalize( meanNormal ) : glm::vec3{ 0.0f } };

            image.mCoverage[pixel] = coverage;
            image.mDepth[pixel] = coverage > 0.0f ? albedoDepth[pixel * kChannels + 3] / coverage : std::numeric_limits<core::f32>::infinity();

            for ( core::u32 channel{}; channel < kReferenceChannels; ++channel ) {
                image.mAlbedo[pixel * kReferenceChannels + channel] = albedoDepth[pixel * kChannels + channel];
                image.mSpecularAlbedo[pixel * kReferenceChannels + channel] = specular[pixel * kChannels + channel];
                image.mNormal[pixel * kReferenceChannels + channel] = unitNormal[channel];
            }
        }
    }

}// namespace mikoto::graphics
