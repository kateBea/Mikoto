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

#include <Scene/Components/TextureCapture.hh>
#include <Scene/Components/VideoScreen.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    // The state a composed picture, or a camera's image, is left in between graphs.
    static constexpr ResourceUsage kSampledUsage{
        .mStages = PipelineStageFlagsBits::AllCommands,
        .mAccess = BarrierAccessFlagsBits::ShaderSampledRead,
        .mLayout = TextureLayoutBits::ShaderResource,
    };

    // FNV-1a's prime, to combine the screens' revisions.
    static constexpr u64 kHashPrime{ 1099511628211ull };

    auto MediaPlayer::PrepareFrame( const scene::World *scene ) -> u64 {
        mScreens.clear();

        if ( !scene ) {
            return 0;
        }

        u64 revision{};
        const auto &registry{ scene->GetRegistry() };

        const auto combine{ [&]( const scene::TagComponent &tag, u64 screenRevision, const void *screen ) {
            revision = revision * kHashPrime ^ ( as<u64>( tag.GetGuid() ) ^ screenRevision ^ rc_cast<u64>( screen ) );
        } };

        // CPU playback selects pictures and prepares immutable decode descriptions
        // before any graph setup. Setup and recording share these strong snapshots.
        for ( const auto [entity, component, tag]: registry.view<scene::VideoScreen, scene::TagComponent>().each() ) {
            auto player{ component.GetPlayer() };

            if ( !tag.IsActive() || !player ) {
                continue;
            }

            auto picture{ player->GetPicture() };
            picture->SetSettings( component.GetMaterial().GetSettings().GetPicture() );
            player->Prepare();
            combine( tag, player->GetRevision() + picture->GetRevision(), player.GetPtr() );

            ScreenFrame screen{
                .mPicture = picture,
                .mTexture = picture->GetTexture(),
                .mPlayer = player,
                .mDecoded = player->GetCurrentFrame(),
                .mNeedsComposing = picture->NeedsComposing(),
            };

            if ( player->GetPlayback()->GetState() != mediaplayer::PlaybackState::eFailed ) {
                for ( const auto &work: player->GetDecodeWork() ) {
                    if ( !work.mFrame->mRecorded ) {
                        screen.mDecodes.push_back( work );
                    }
                }
            }

            mScreens.push_back( eastl::move( screen ) );
        }

        for ( const auto [entity, capture, tag]: registry.view<scene::TextureCapture, scene::TagComponent>().each() ) {
            auto picture{ capture.GetPicture() };

            if ( !tag.IsActive() || !picture ) {
                continue;
            }

            picture->SetSettings( capture.GetMaterial().GetSettings().GetPicture() );

            // Its own view writes the image the picture is composed from: there, the last picture shows.
            if ( !capture.IsDrawing() ) {
                combine( tag, picture->GetRevision(), picture.GetPtr() );
            }

            mScreens.push_back( ScreenFrame{
                .mPicture = picture,
                .mTexture = picture->GetTexture(),
                .mNeedsComposing = picture->NeedsComposing() && !capture.IsDrawing(),
            } );
        }

        return revision;
    }

    auto MediaPlayer::RegisterPasses( FrameGraph &graph ) -> void {
        mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Screen picture sampler" )
            .SetFilter( SamplerFilter::eLinear )
            .SetWrap( SamplerWrapMode::eClampToEdge ) );

        mPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Screen_Picture" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "VideoPresent_Comp.slang", FGStageType::eCompute ) );

        mMipPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Screen_PictureMip" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "VideoMip_Comp.slang", FGStageType::eCompute ) );

        // Decoded images, camera images and pictures are imported per frame, so every task
        // declares its resources in frame setups instead of statically.
        if ( RenderSystem::Get()->GetGpuDevice()->GetQueue( QueueType::eVideoDecode ) ) {
            graph.AddTask( FGTask::VideoDecode( "Video_Decode", kPassGroup )
                .Executes( [this]( VideoDecodeContext &context, Blackboard & ) {
                    RecordDecodeWork( context );
                } ) );

            graph.SetFrameResourceSetup( "Video_Decode", [this]( FGNodeBuilder &builder, Blackboard & ) {
                PrepareDecodeResources( builder );
            } );
        }

        graph.AddTask( FGTask::Compute( "Screen_Picture", kPassGroup )
            .Executes( [this]( ComputeContext &context, Blackboard & ) {
                Compose( context );
            } ) );

        graph.SetFrameResourceSetup( "Screen_Picture", [this]( FGNodeBuilder &builder, Blackboard & ) {
            PrepareComposeResources( builder );
        } );

        graph.AddTask( FGTask::Compute( "Screen_PictureMips", kPassGroup )
            .Executes( [this]( ComputeContext &context, Blackboard & ) {
                BuildMips( context );
            } ) );

        graph.SetFrameResourceSetup( "Screen_PictureMips", [this]( FGNodeBuilder &builder, Blackboard & ) {
            PrepareMipResources( builder );
        } );
    }

    auto MediaPlayer::IsReady( const ScreenFrame &screen ) -> bool {
        return !screen.mDecoded || screen.mDecoded->mRecorded;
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

        for ( auto &screen: mScreens ) {
            // Another view may already have recorded the shared component's work.
            eastl::erase_if( screen.mDecodes, []( const mediaplayer::VideoDecodeWork &work ) {
                return work.mFrame->mRecorded;
            } );
            for ( const auto &work: screen.mDecodes ) {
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

    auto MediaPlayer::PrepareComposeResources( FGNodeBuilder &builder ) -> void {
        for ( auto &screen: mScreens ) {
            // Another view may already have composed it.
            screen.mNeedsComposing = screen.mNeedsComposing && screen.mPicture->NeedsComposing();

            if ( !screen.mNeedsComposing ) {
                continue;
            }

            const auto &frame{ screen.mPicture->GetFrame() };

            if ( frame.mStorage ) {
                const auto storage{ builder.ImportTexture( frame.mStorage ) };
                screen.mColor = builder.ImportTexture( frame.mColor, storage );
                screen.mChroma = builder.ImportTexture( frame.mChroma, storage );
                builder.UseResource( screen.mChroma, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
            }
            else {
                screen.mColor = builder.ImportTexture( frame.mColor, kSampledUsage );
                screen.mChroma = screen.mColor;
            }

            screen.mOutput = builder.ImportTexture( screen.mTexture );
            builder.UseResource( screen.mColor, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
            builder.UseResource( screen.mOutput, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
        }
    }

    auto MediaPlayer::PrepareMipResources( FGNodeBuilder &builder ) -> void {
        for ( const auto &screen: mScreens ) {
            if ( screen.mNeedsComposing && screen.mPicture->GetMipCount() > 1 ) {
                builder.UseResource( screen.mOutput, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
            }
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
            // not acquire video-image dependencies. Its ray-query variant is a compute pass.
            if ( name == "RayTracing_Lighting" ) {
                stages.push_back( pass.mType == FGPassType::eCompute ? FGPipelineStage::eComputeShader : FGPipelineStage::eRayTracingShader );
            }
            // An image of a canvas can show a screen's picture.
            if ( name == "Canvas_Render" || name == "Canvas_RenderOverlay" ) {
                stages.push_back( FGPipelineStage::ePixelShader );
            }
            if ( stages.empty() ) {
                continue;
            }
            // Video reads supplement each consumer's own declarations, including
            // shared skinning's per-frame write/read selection.
            graph.AddFrameResourceSetup( name,
                [this, stages]( FGNodeBuilder &builder, Blackboard & ) {
                    for ( const auto &screen: mScreens ) {
                        // Without a picture yet, nothing samples it ( FindScreenContent's users ).
                        if ( !screen.mTexture || !( screen.mNeedsComposing || screen.mPicture->HasPicture() ) ) {
                            continue;
                        }

                        const auto output{ builder.ImportTexture( screen.mTexture, screen.mNeedsComposing ? ResourceUsage{} : kSampledUsage ) };

                        for ( const auto stage: stages ) {
                            builder.UseResource( output, stage, FGResourceAccess::eRead );
                        }
                    }
                } );
        }
    }

    auto MediaPlayer::RecordDecodeWork( VideoDecodeContext &context ) -> void {
        for ( auto &screen: mScreens ) {
            for ( auto &work: screen.mDecodes ) {
                context.DecodeVideo( work.mDescription );
                work.mFrame->mRecorded = true;
            }

            if ( screen.mPlayer ) {
                screen.mPlayer->ClearRecordedDecodeWork();
            }
        }
    }

    auto MediaPlayer::Compose( ComputeContext &context ) -> void {
        for ( auto &screen: mScreens ) {
            if ( !screen.mNeedsComposing || !IsReady( screen ) ) {
                continue;
            }

            auto &picture{ *screen.mPicture };
            const auto groups{ picture.GetGroups() };

            context.Bind( mPipeline );
            context.SetParameters( picture.MakeParameters( context.GetSRV( screen.mColor ), context.GetSRV( screen.mChroma ), context.GetUAV( screen.mOutput ), context.GetSampler( mSampler ) ) );
            context.Dispatch( groups.x, groups.y, groups.z );

            // Without mip maps the picture is complete here; otherwise with its last level.
            if ( picture.GetMipCount() == 1 ) {
                picture.MarkComposed();
            }
        }
    }

    auto MediaPlayer::BuildMips( ComputeContext &context ) -> void {
        for ( auto &screen: mScreens ) {
            if ( !screen.mNeedsComposing || !IsReady( screen ) || screen.mPicture->GetMipCount() == 1 ) {
                continue;
            }

            auto &picture{ *screen.mPicture };
            context.Bind( mMipPipeline );

            for ( u32 level{ 1 }; level < picture.GetMipCount(); ++level ) {
                if ( level > 1 ) {
                    context.WaitForWrites( screen.mOutput );
                }

                const auto groups{ picture.GetMipGroups( level ) };
                context.SetParameters( picture.MakeMipParameters( level, context.GetUAV( screen.mOutput, level - 1 ), context.GetUAV( screen.mOutput, level ) ) );
                context.Dispatch( groups.x, groups.y, groups.z );
            }

            picture.MarkComposed();
        }
    }
}// namespace mikoto::renderer
