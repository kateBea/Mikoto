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

#include <ankerl/unordered_dense.h>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/MediaPlayer.hh>

#include <Scene/Components/VideoScreen.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    auto MediaPlayer::PrepareFrame( const scene::World *scene ) -> u64 {
        mFrames.clear();

        if ( !scene ) {
            return 0;
        }

        u64 revision{};
        const auto &registry{ scene->GetRegistry() };

        // CPU playback selects pictures and prepares immutable decode descriptions
        // before any graph setup. Setup and recording share these strong snapshots.
        for ( const auto [entity, component, tag]: registry.view<scene::VideoScreen, scene::TagComponent>().each() ) {
            auto player{ component.GetPlayer() };

            if ( !tag.IsActive() || !player ) {
                continue;
            }

            player->SetPicture( component.GetMaterial().GetPicture() );
            player->Prepare();
            revision = revision * 1099511628211ull ^ ( as<u64>( tag.GetGuid() ) ^ player->GetRevision() ^ rc_cast<u64>( player.GetPtr() ) );

            FrameSnapshot snapshot{
                .mPlayer = player,
                .mFrame = player->GetCurrentFrame(),
                .mOutput = player->GetTexture(),
            };

            if ( player->GetPlayback()->GetState() != mediaplayer::PlaybackState::eFailed ) {
                for ( const auto &work: player->GetDecodeWork() ) {
                    if ( !work.mFrame->mRecorded ) {
                        snapshot.mDecodes.push_back( work );
                    }
                }
            }

            snapshot.mNeedsConversion = snapshot.mFrame && snapshot.mOutput && !player->HasConverted();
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

        mMipPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Video_Mip" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "VideoMip_Comp.slang", FGStageType::eCompute ) );

        // Decode, conversion and mip images are imported per frame, so every task
        // declares its resources in frame setups instead of statically.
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

        // A level reads the one above, written by the previous task: one task per level.
        for ( u32 level{ 1 }; level < kMaxMipLevels; ++level ) {
            const auto name{ string::Format( "Video_Mip{}", level ) };

            graph.AddTask( FGTask::Compute( name )
                .Executes( [this, level]( ComputeContext &context, Blackboard & ) {
                    BuildMip( context, level );
                } ) );
            graph.SetFrameResourceSetup( name, [this, level]( FGNodeBuilder &builder, Blackboard & ) {
                PrepareMipResources( builder, level );
            } );
        }

        graph.AddTask( FGTask::Transfer( "Video_MipCopy" )
            .Executes( [this]( TransferContext &context, Blackboard & ) {
                CopyMips( context );
            } ) );

        graph.SetFrameResourceSetup( "Video_MipCopy", [this]( FGNodeBuilder &builder, Blackboard & ) {
            PrepareMipCopyResources( builder );
        } );
    }

    auto MediaPlayer::PrepareDecodeResources( FGNodeBuilder &builder ) -> void {
        struct ImageUse {
            FGTextureHandle mImage{};
            FGPipelineStage mStage{};
            FGResourceAccess mAccess{};
        };

        ankerl::unordered_dense::map<FGResourceHandle, ImageUse> images{};
        const auto declareImage{ [&]( const rhi::VideoSurfaceHandle &surface, FGPipelineStage stage, bool write ) {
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
            eastl::erase_if( snapshot.mDecodes, []( const mediaplayer::VideoDecodeWork &work ) {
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
            snapshot.mNeedsConversion = snapshot.mNeedsConversion && !snapshot.mPlayer->HasConverted();

            if ( !snapshot.mNeedsConversion ) {
                continue;
            }

            const auto surface{ snapshot.mPlayer->GetConversionSource() };
            const auto storage{ builder.ImportTexture( surface->GetImage() ) };
            snapshot.mLuma = builder.ImportTexture( surface->GetLumaImage(), storage );
            snapshot.mChroma = builder.ImportTexture( surface->GetChromaImage(), storage );
            snapshot.mOutputImage = builder.ImportTexture( snapshot.mOutput );

            builder.UseResource( snapshot.mLuma, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
            builder.UseResource( snapshot.mChroma, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
            builder.UseResource( snapshot.mOutputImage, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
        }
    }

    auto MediaPlayer::PrepareMipResources( FGNodeBuilder &builder, const u32 level ) -> void {
        for ( auto &snapshot: mFrames ) {
            if ( !snapshot.mNeedsConversion || level >= snapshot.mPlayer->GetMipCount() ) {
                continue;
            }

            if ( snapshot.mMips.size() < level ) {
                snapshot.mMips.push_back( builder.ImportTexture( snapshot.mPlayer->GetMipScratch( level ) ) );
            }

            const auto source{ level == 1 ? snapshot.mOutputImage : snapshot.mMips[level - 2] };
            builder.UseResource( source, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
            builder.UseResource( snapshot.mMips[level - 1], FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
        }
    }

    auto MediaPlayer::PrepareMipCopyResources( FGNodeBuilder &builder ) -> void {
        for ( auto &snapshot: mFrames ) {
            if ( !snapshot.mNeedsConversion || snapshot.mMips.empty() ) {
                continue;
            }

            for ( const auto mip: snapshot.mMips ) {
                builder.UseResource( mip, FGPipelineStage::eCopy, FGResourceAccess::eRead );
            }

            builder.UseResource( snapshot.mOutputImage, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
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

                        const bool presented{ snapshot.mPlayer->HasConverted() };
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

            snapshot.mPlayer->ClearRecordedDecodeWork();
        }
    }

    auto MediaPlayer::Present( ComputeContext &context ) -> void {
        for ( auto &snapshot: mFrames ) {
            if ( !snapshot.mNeedsConversion || !snapshot.mFrame->mRecorded ) {
                continue;
            }

            const auto &player{ *snapshot.mPlayer };
            const auto groups{ player.GetConversionGroups() };

            context.Bind( mPipeline );
            context.SetParameters( player.MakeConversionParameters( context.GetSRV( snapshot.mLuma ), context.GetSRV( snapshot.mChroma ), context.GetUAV( snapshot.mOutputImage ), context.GetSampler( mSampler ) ) );
            context.Dispatch( groups.x, groups.y, groups.z );

            // Without mip maps the frame is complete here; otherwise once its levels are copied.
            if ( player.GetMipCount() == 1 ) {
                snapshot.mPlayer->MarkConverted();
            }
        }
    }

    auto MediaPlayer::BuildMip( ComputeContext &context, const u32 level ) -> void {
        for ( auto &snapshot: mFrames ) {
            if ( !snapshot.mNeedsConversion || !snapshot.mFrame->mRecorded || level >= snapshot.mPlayer->GetMipCount() ) {
                continue;
            }

            const auto &player{ *snapshot.mPlayer };
            const auto source{ level == 1 ? snapshot.mOutputImage : snapshot.mMips[level - 2] };
            const auto groups{ player.GetMipGroups( level ) };

            context.Bind( mMipPipeline );
            context.SetParameters( player.MakeMipParameters( level, context.GetSRV( source ), context.GetUAV( snapshot.mMips[level - 1] ), context.GetSampler( mSampler ) ) );
            context.Dispatch( groups.x, groups.y, groups.z );
        }
    }

    auto MediaPlayer::CopyMips( TransferContext &context ) -> void {
        for ( auto &snapshot: mFrames ) {
            if ( !snapshot.mNeedsConversion || !snapshot.mFrame->mRecorded ) {
                continue;
            }

            auto &player{ *snapshot.mPlayer };

            for ( u32 level{ 1 }; level <= snapshot.mMips.size(); ++level ) {
                const auto size{ player.GetMipSize( level ) };
                const TextureSlice source{ .mWidth = size.x, .mHeight = size.y };
                const TextureSlice destination{ .mWidth = size.x, .mHeight = size.y, .mMipLevel = level };
                context.CopyTexture( snapshot.mMips[level - 1], source, snapshot.mOutputImage, destination );
            }

            // The frame is complete once its last level is in place.
            player.MarkConverted();
        }
    }
}// namespace mikoto::renderer
