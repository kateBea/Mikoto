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

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <MediaPlayer/Video/VideoRecorder.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/RenderSystem.hh>

namespace mikoto::mediaplayer {

    using namespace mikoto::core;
    using namespace mikoto::renderer;

    static constexpr const char *kConvertPass{ "Record_Convert" };
    static constexpr const char *kWritePass{ "Record_WritePicture" };
    static constexpr const char *kEncodePass{ "Record_Encode" };
    static constexpr const char *kReadPass{ "Record_ReadPicture" };

    // Images on their way at once: the GPU is one to three frames behind, and the encoder one more.
    static constexpr u32 kSlotCount{ 6 };

    // A key frame this often, in seconds, so seeking in the file is quick.
    static constexpr u32 kKeyFrameSeconds{ 2 };

    // H.264's quantizer for each quality.
    static constexpr eastl::array<u32, static_cast<usize>( RecordQuality::eCount )> kQuantizers{ 30, 24, 18 };

    // VideoEncode_Comp's thread group writes 8 x 8 chroma samples.
    static constexpr u32 kGroupSize{ 8 };

    // The state views leave their image in.
    static constexpr rhi::ResourceUsage kSampledUsage{
        .mStages = rhi::PipelineStageFlagsBits::AllCommands,
        .mAccess = rhi::BarrierAccessFlagsBits::ShaderSampledRead,
        .mLayout = rhi::TextureLayoutBits::ShaderResource,
    };

    // Mirrors VideoEncode_Comp.slang.
    struct alignas( 16 ) ConversionParameters {
        float2 mInverseSize{};
        u32 mSource{};
        u32 mLuma{};
        u32 mChroma{};
        u32 mSampler{};
        u32 mPadding[2]{};
    };

    auto VideoRecorder::IsSupported( rhi::IGpuDevice &device ) -> bool {
        return device.GetQueue( rhi::QueueType::eVideoEncode ) != nullptr;
    }

    VideoRecorder::VideoRecorder( rhi::IGpuDevice &device, const VideoRecordDescription &description )
        : mDevice{ &device }, mDescription{ description } {
        MKT_BEGIN_PROFILER();
        mDescription.mSize = { description.mSize.x & ~1u, description.mSize.y & ~1u };

        mEncoder = device.CreateVideoEncoder( rhi::VideoEncoderDescription{
            .mWidth = mDescription.mSize.x,
            .mHeight = mDescription.mSize.y,
            .mFrameRate = mDescription.mFrameRate,
            .mQuantizer = kQuantizers[static_cast<usize>( mDescription.mQuality )],
            .mKeyFrameInterval = mDescription.mFrameRate * kKeyFrameSeconds,
            .mSlotCount = kSlotCount,
        } );

        if ( !mEncoder ) {
            MKT_THROW_RUNTIME_ERROR( "This GPU has no video encoder." );
        }

        for ( u32 slot{}; slot < kSlotCount; ++slot ) {
            mSlots.push_back( { .mPicture = mEncoder->CreateSurface() } );
            mFreeSlots.push_back( slot );
        }

        BuildGraph();
        mWriter = eastl::make_unique<VideoFileWriter>( VideoFileDescription{
            .mFile = mDescription.mFile,
            .mSize = mDescription.mSize,
            .mParameterSets = mEncoder->GetParameterSets(),
            .mSampleRate = mDescription.mSampleRate,
        } );
    }

    VideoRecorder::~VideoRecorder() {
        mDevice->WaitIdle();
    }

    template<typename Work>
    auto VideoRecorder::Attempt( Work &&work ) -> void {
        if ( !mError.empty() ) {
            return;
        }

        try {
            work();
        } catch ( const std::exception &exception ) {
            mError = exception.what();
            MKT_CORE_LOGGER_ERROR( "Recording '{}' stopped: {}", mDescription.mFile.GetC_Str(), mError.c_str() );
        }
    }

    auto VideoRecorder::BuildGraph() -> void {
        mGraph = FrameGraph::Create( mDevice, RenderSystem::Get()->GetShaderLibrary() );
        auto &graph{ *mGraph };

        // As large as the encoder's pictures, which are whole macroblocks.
        const auto image{ mSlots.front().mPicture->GetImage() };

        const auto describePlane{ []( const char *name, u32 width, u32 height, rhi::Format format ) {
            return FGTextureDescription{}
                .SetName( name )
                .SetWidth( width )
                .SetHeight( height )
                .SetFormat( format )
                .SetUsage( rhi::TextureUsageFlagsBits::UnorderedAccess | rhi::TextureUsageFlagsBits::CopySource );
        } };

        mLuma = graph.Create( describePlane( "Record_Luma", image->GetWidth(), image->GetHeight(), rhi::Format::eR8_UNORM ) );
        mChroma = graph.Create( describePlane( "Record_Chroma", image->GetWidth() / 2, image->GetHeight() / 2, rhi::Format::eRG8_UNORM ) );
        mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Record_Sampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );
        mPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Record_Convert" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "VideoEncode_Comp.slang", FGStageType::eCompute ) );

        graph.AddTask( FGTask::Compute( kConvertPass )
            .Writes( mLuma )
            .Writes( mChroma )
            .Executes( [this]( ComputeContext &context ) {
                Convert( context );
            } ) );
        graph.SetFrameResourceSetup( kConvertPass, [this]( FGNodeBuilder &builder, Blackboard & ) {
            mImport = builder.ImportTexture( mImage, kSampledUsage );
            builder.UseResource( mImport, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
        } );

        // The picture goes from pass to pass, each on its queue. The last one declares a write so
        // that it comes after the encoder.
        const auto usePicture{ [this]( FGPipelineStage stage, FGResourceAccess access ) {
            return [this, stage, access]( FGNodeBuilder &builder, Blackboard & ) {
                builder.UseResource( builder.ImportTexture( mSlots[mSlot].mPicture->GetImage() ), stage, access );
            };
        } };

        graph.AddTask( FGTask::Transfer( kWritePass )
            .Reads( mLuma )
            .Reads( mChroma )
            .KeepAlive()
            .Executes( [this]( TransferContext &context ) {
                context.WriteVideoPicture( mSlots[mSlot].mPicture, mLuma, mChroma );
            } ) );
        graph.SetFrameResourceSetup( kWritePass, usePicture( FGPipelineStage::eCopy, FGResourceAccess::eWrite ) );

        graph.AddTask( FGTask::VideoEncode( kEncodePass )
            .Executes( [this]( VideoEncodeContext &context ) {
                context.EncodeVideo( rhi::VideoEncodeDescription{
                    .mEncoder = mEncoder,
                    .mPicture = mSlots[mSlot].mPicture,
                    .mSlot = mSlot,
                } );
            } ) );
        graph.SetFrameResourceSetup( kEncodePass, usePicture( FGPipelineStage::eVideoEncodeSource, FGResourceAccess::eRead ) );

        graph.AddTask( FGTask::Transfer( kReadPass )
            .KeepAlive()
            .Executes( [this]( TransferContext &context ) {
                context.ReadVideoPicture( mEncoder, mSlot );
            } ) );
        graph.SetFrameResourceSetup( kReadPass, usePicture( FGPipelineStage::eCopy, FGResourceAccess::eWrite ) );

        graph.Compile();
    }

    auto VideoRecorder::Convert( ComputeContext &context ) -> void {
        const auto picture{ mSlots[mSlot].mPicture->GetImage() };
        const auto groups{ []( u32 samples ) { return ( samples + kGroupSize - 1 ) / kGroupSize; } };

        context.Bind( mPipeline );
        context.SetParameters( ConversionParameters{
            .mInverseSize = 1.0f / float2{ mDescription.mSize },
            .mSource = context.GetSRV( mImport ),
            .mLuma = context.GetUAV( mLuma ),
            .mChroma = context.GetUAV( mChroma ),
            .mSampler = context.GetSampler( mSampler ),
        } );
        context.Dispatch( groups( picture->GetWidth() / 2 ), groups( picture->GetHeight() / 2 ), 1 );
    }

    auto VideoRecorder::Submit( rhi::TextureHandle image, const f64 time ) -> void {
        MKT_BEGIN_PROFILER();
        const auto frame{ static_cast<i64>( std::floor( time * mDescription.mFrameRate + 0.5 ) ) };

        if ( !image || frame <= mLastFrame ) {
            return;
        }

        Attempt( [&] {
            mGraph->ExecuteReadbacks();
            WriteEncoded();

            if ( mFreeSlots.empty() ) {
                WaitForEncoder();
            }

            mLastFrame = frame;
            mImage = eastl::move( image );
            mSlot = mFreeSlots.front();
            mFreeSlots.pop_front();
            mBusySlots.push_back( mSlot );
            mSlots[mSlot].mTime = eastl::max( time, 0.0 );
            mSlots[mSlot].mIsEncoded = false;

            // Runs once the GPU has finished this submission.
            mGraph->RegisterReadback( [this, slot = mSlot]( Blackboard &, const FGResourceManager & ) {
                mSlots[slot].mIsEncoded = true;
            } );
            mGraph->Execute();
        } );
    }

    auto VideoRecorder::WriteEncoded() -> void {
        while ( !mBusySlots.empty() && mSlots[mBusySlots.front()].mIsEncoded ) {
            const auto slot{ mBusySlots.front() };
            mBusySlots.pop_front();
            mFreeSlots.push_back( slot );
            mWriter->WritePicture( mEncoder->ReadPicture( slot ), mSlots[slot].mTime );
        }
    }

    auto VideoRecorder::WaitForEncoder() -> void {
        mDevice->WaitIdle();
        mGraph->ExecuteReadbacks();
        WriteEncoded();
    }

    auto VideoRecorder::SubmitSound( const eastl::span<const f32> samples ) -> void {
        Attempt( [&] {
            mWriter->WriteSound( samples );
        } );
    }

    auto VideoRecorder::Finish( const f64 time ) -> void {
        MKT_BEGIN_PROFILER();
        Attempt( [&] {
            WaitForEncoder();
            mWriter->Finish( time );
        } );
    }

    auto VideoRecorder::GetFile() const -> const filesystem::Path & {
        return mDescription.mFile;
    }

    auto VideoRecorder::GetError() const -> const eastl::string & {
        return mError;
    }
}// namespace mikoto::mediaplayer
