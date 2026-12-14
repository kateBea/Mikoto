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

#include <EASTL/algorithm.h>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/MediaPlayer.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    struct VideoPresentationConstants {
        u32 mWidth{};
        u32 mHeight{};
        u32 mLuma{};
        u32 mChroma{};
        u32 mOutput{};
        u32 mSampler{};
        u32 mTransfer{};
        u32 mMatrix{};
        u32 mFullRange{};
        u32 mPadding[3]{};
        float4 mUvRect{};
        float2 mChromaOffset{};
        float2 mPadding2{};
    };


    auto MediaPlayer::PrepareFrame( const scene::World *scene ) -> u64 {
        mFrames.clear();
        if ( !scene ) {
            return 0;
        }
        u64 revision{};
        const auto &registry{ scene->GetRegistry() };

        // CPU playback selects pictures and prepares immutable decode descriptions
        // before any graph setup. Setup and recording share these strong snapshots.
        for ( const auto [entity, component, tag]: registry.view<scene::VideoComponent, scene::TagComponent>().each() ) {
            auto data{ component.GetRenderData() };
            if ( !tag.IsActive() || !data ) {
                continue;
            }
            const auto *source{ registry.try_get<scene::MaterialComponent>( entity ) };
            data->UpdateMaterial( source ? source->GetMaterial().As<material::SurfaceMaterial>() : material::SurfaceMaterialHandle{}, component.GetOutputMap() );
            data->Prepare();
            data->UploadBitstream();
            revision = revision * 1099511628211ull ^ ( as<u64>( tag.GetGuid() ) ^ data->GetRevision() ^ rc_cast<u64>( data.GetPtr() ) );

            FrameSnapshot snapshot{
                .mPlayback = data,
                .mFrame = data->GetCurrentFrame(),
                .mOutput = data->GetOutputTexture(),
            };
            const auto &bitstream{ data->GetBitstream() };
            if ( bitstream && data->GetPlayback()->GetState() != mediaplayer::PlaybackState::eFailed ) {
                for ( const auto &work: data->GetDecodeWork() ) {
                    if ( work.mFrame->mRecorded ) {
                        continue;
                    }
                    auto &operation{ snapshot.mDecodes.emplace_back( work ) };
                    operation.mDescription.mBitstream = bitstream->mBuffer;
                    operation.mDescription.mBitstreamRange = bitstream->mPictures.at( operation.mDescription.mPicture->GetSampleIndex() );
                }
            }
            snapshot.mNeedsConversion = snapshot.mFrame && snapshot.mOutput &&
                !data->HasPresented( snapshot.mFrame->mGeneration );
            mFrames.push_back( eastl::move( snapshot ) );
        }
        return revision;
    }

    auto MediaPlayer::RegisterPasses( FrameGraph &graph ) -> void {
        if ( !RenderSystem::Get()->GetGpuDevice()->GetQueue( QueueType::eVideoDecode ) ) {
            return;
        }

        mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Video plane sampler" )
            .SetFilter( SamplerFilter::eLinear )
            .SetWrap( SamplerWrapMode::eClampToEdge ) );

        mPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Video_Presentation" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "VideoPresent_Comp.slang", FGStageType::eCompute ) );

        // Decode and presentation images are imported per frame, so both tasks
        // declare their resources in frame setups instead of statically.
        graph.AddTask( FGTask::Video( "Video_Decode" )
            .Executes( [this]( VideoContext &context, Blackboard & ) {
                RecordDecodeWork( context );
            } ) );

        graph.SetFrameResourceSetup( "Video_Decode", [this]( FGNodeBuilder &builder, Blackboard & ) {
            PrepareDecodeResources( builder );
        } );

        graph.AddTask( FGTask::Compute( "Video_Presentation" )
            .Executes( [this]( ComputeContext &context, Blackboard & ) {
                Present( context );
            } ) );

        graph.SetFrameResourceSetup( "Video_Presentation", [this]( FGNodeBuilder &builder, Blackboard & ) {
            PreparePresentationResources( builder );
        } );
    }

    auto MediaPlayer::PrepareDecodeResources( FGNodeBuilder &builder ) -> void {
        struct ImageUse {
            FGTextureHandle mImage{};
            FGPipelineStage mStage{};
            FGResourceAccess mAccess{};
        };

        ankerl::unordered_dense::map<FGResourceHandle, ImageUse> images{};
        const auto declareImage{ [&]( const VideoSurfaceHandle &surface, FGPipelineStage stage, bool write ) {
            const auto image{ builder.ImportTexture( surface->GetImage() ) };
            auto [entry, added]{ images.try_emplace( image.mHandle, ImageUse{
                .mImage = image,
                .mStage = stage,
                .mAccess = write ? FGResourceAccess::eWrite : FGResourceAccess::eRead,
            } ) };
            if ( write ) {
                entry->second.mAccess = FGResourceAccess::eWrite;
            }
        } };
        for ( auto &snapshot: mFrames ) {
            // Another view may already have recorded the shared component's work.
            eastl::erase_if( snapshot.mDecodes, []( const VideoDecodeWork &work ) {
                return work.mFrame->mRecorded;
            } );
            for ( const auto &work: snapshot.mDecodes ) {
                const auto &decode{ work.mDescription };
                builder.UseResource( builder.ImportBuffer( decode.mBitstream ), FGPipelineStage::eVideoDecodeSource, FGResourceAccess::eRead );
                const bool coincident{ decode.mDecoder->UsesCoincidentOutput() };
                if ( !coincident ) {
                    declareImage( decode.mOutput, FGPipelineStage::eVideoDecodeOutput, true );
                }
                declareImage( decode.mReconstruction.mSurface, FGPipelineStage::eVideoDecodeReference, true );
                for ( const auto &reference: decode.mReferences ) {
                    declareImage( reference.mSurface, FGPipelineStage::eVideoDecodeReference, false );
                }
            }
        }
        // A batch can read an earlier reconstruction as a later reference. Native
        // decode recording supplies those intra-pass dependencies; the graph tracks
        // the union as a write and exposes every real allocation to later readers.
        for ( const auto &[handle, usage]: images ) {
            builder.UseResource( usage.mImage, usage.mStage, usage.mAccess );
        }
    }

    auto MediaPlayer::PreparePresentationResources( FGNodeBuilder &builder ) -> void {
        for ( auto &snapshot: mFrames ) {
            snapshot.mNeedsConversion = snapshot.mNeedsConversion &&
                !snapshot.mPlayback->HasPresented( snapshot.mFrame->mGeneration );
            if ( !snapshot.mNeedsConversion ) {
                continue;
            }
            const auto storage{ builder.ImportTexture( snapshot.mFrame->mSurface->GetImage() ) };
            snapshot.mLuma = builder.ImportTexture( snapshot.mFrame->mSurface->GetLumaImage(), storage );
            snapshot.mChroma = builder.ImportTexture( snapshot.mFrame->mSurface->GetChromaImage(), storage );
            snapshot.mOutputImage = builder.ImportTexture( snapshot.mOutput );
            builder.UseResource( snapshot.mLuma, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
            builder.UseResource( snapshot.mChroma, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
            builder.UseResource( snapshot.mOutputImage, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
        }
    }

    auto MediaPlayer::RegisterMaterialConsumers( FrameGraph &graph ) -> void {
        if ( !mPipeline.mHandle ) {
            return;
        }
        const auto *geometry{ graph.GetBlackboard().TryGet<GeometrySceneInfo>() };
        const auto materialBuffer{ geometry ? geometry->mMaterialBuffer.mHandle : 0 };
        for ( const auto &[name, pass]: graph.GetNodeControl().mNodes ) {
            eastl::vector<FGPipelineStage> stages{};
            if ( const auto material{ pass.mResourceUsages.find( materialBuffer ) }; materialBuffer && material != pass.mResourceUsages.end() &&
                 material->second.mAccess != FGResourceAccess::eWrite ) {
                for ( const auto stage: material->second.mStages ) {
                    if ( stage != FGPipelineStage::eCopy ) {
                        stages.push_back( stage );
                    }
                }
            }
            // The tracer packs its own scene/material buffer. This is its actual
            // material-reading pass; upload, denoising and unrelated UI passes do
            // not acquire video-image dependencies.
            if ( name == "RayTracing_Lighting" ) {
                stages.push_back( FGPipelineStage::eRayTracingShader );
            }
            if ( stages.empty() ) {
                continue;
            }
            // Video reads supplement each consumer's own declarations, including
            // shared skinning's per-frame write/read selection.
            graph.AddFrameResourceSetup( name,
                [this, stages]( FGNodeBuilder &builder, Blackboard & ) {
                    for ( const auto &snapshot: mFrames ) {
                        if ( !snapshot.mOutput ) {
                            continue;
                        }
                        const bool presented{ snapshot.mFrame && snapshot.mPlayback->HasPresented( snapshot.mFrame->mGeneration ) };
                        const auto output{ builder.ImportTexture( snapshot.mOutput, presented ? ResourceUsage{
                            .mStages = PipelineStageFlagsBits::AllCommands,
                            .mAccess = BarrierAccessFlagsBits::ShaderSampledRead,
                            .mLayout = TextureLayoutBits::ShaderResource,
                        } : ResourceUsage{} ) };
                        for ( const auto stage: stages ) {
                            builder.UseResource( output, stage, FGResourceAccess::eRead );
                        }
                    }
                } );
        }
    }

    auto MediaPlayer::RecordDecodeWork( VideoContext &context ) -> void {
        for ( auto &snapshot: mFrames ) {
            for ( auto &work: snapshot.mDecodes ) {
                context.DecodeVideo( work.mDescription );
                work.mFrame->mRecorded = true;
            }
            snapshot.mPlayback->ClearRecordedDecodeWork();
        }
    }

    auto MediaPlayer::Present( ComputeContext& context ) -> void {
        for ( auto &snapshot: mFrames ) {
            const auto &frame{ snapshot.mFrame };
            auto &playback{ snapshot.mPlayback };

            if ( !snapshot.mNeedsConversion || !frame->mRecorded ) {
                continue;
            }

            const auto &output{ snapshot.mOutput };
            const auto& track{ playback->GetPlayback()->GetClip()->GetInfo().mVideo };

            const auto decodedImage{ frame->mSurface->GetImage() };
            const float2 decodedExtent{ decodedImage->GetWidth(), decodedImage->GetHeight() };

            VideoPresentationConstants constants{};
            constants.mWidth = output->GetWidth();
            constants.mHeight = output->GetHeight();

            constants.mLuma = context.GetSRV( snapshot.mLuma );
            constants.mChroma = context.GetSRV( snapshot.mChroma );
            
            constants.mSampler = context.GetSampler( mSampler );
            constants.mOutput = context.GetUAV( snapshot.mOutputImage );
            
            constants.mTransfer = track.mTransferCharacteristics;
            constants.mMatrix = track.mMatrixCoefficients;
            constants.mFullRange = track.mFullRange;

            // Decoder storage can exceed the coded extent 
            // to satisfy backend alignment requirements.
            constants.mUvRect = { 
                track.mWidth / decodedExtent.x, 
                track.mHeight / decodedExtent.y,
                track.mCropLeft / decodedExtent.x, 
                track.mCropTop / decodedExtent.y 
            };

            constants.mChromaOffset = track.mChromaOffset / decodedExtent;

            context.Bind( mPipeline );
            context.SetParameters( constants );
            context.Dispatch( ( output->GetWidth() + 7 ) / 8, ( output->GetHeight() + 7 ) / 8, 1 );

            playback->MarkPresented( frame->mGeneration );
        }
    }
}
