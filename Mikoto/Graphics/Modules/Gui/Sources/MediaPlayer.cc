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

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Modules/Geometry/GeometryModule.hh>
#include <Graphics/Modules/Gui/MediaPlayer.hh>

#include <Scene/Components/TextureCapture.hh>
#include <Scene/Components/VideoScreen.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;
    using namespace mikoto::rhi;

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

        mPipeline = graph.CreateCompute( "Screen_Picture", "VideoPresent_Comp.slang" );

        mMipPipeline = graph.CreateCompute( "Screen_PictureMip", "VideoMip_Comp.slang" );

        // Decoded images, camera images and pictures are others from frame to frame, so sources bring them in.
        if ( RenderSystem::Get()->GetGpuDevice()->GetQueue( QueueType::eVideoDecode ) ) {
            const auto bitstreams{ graph.ImportBuffers( "Video bitstreams", [this] {
                return GetBitstreams();
            } ) };
            auto decode{ FGTask::VideoDecode( "Video_Decode", kPassGroup ) };
            decode.Uses( FGPipelineStage::eVideoDecodeSource, bitstreams, FGResourceAccess::eRead );

            const auto useImages{ [&]( const cstr name, const FGPipelineStage stage, const FGResourceAccess access ) {
                decode.Uses( stage, graph.ImportTextures( name, [this, stage, access] { return GetDecodeImages( stage, access ); } ), access );
            } };

            useImages( "Video outputs", FGPipelineStage::eVideoDecodeOutput, FGResourceAccess::eWrite );
            useImages( "Video reconstructions", FGPipelineStage::eVideoDecodeReference, FGResourceAccess::eWrite );
            useImages( "Video references", FGPipelineStage::eVideoDecodeReference, FGResourceAccess::eRead );

            graph.AddTask( decode.Executes( [this]( VideoDecodeContext &context ) {
                RecordDecodeWork( context );
            } ) );
        }

        const auto frames{ graph.ImportTextures( "Screen frames", [this] {
            return GetFrames();
        } ) };
        const auto pictures{ graph.ImportTextures( "Screen pictures", [this] {
            return GetPictures( 1 );
        } ) };
        const auto picturesWithMips{ graph.ImportTextures( "Screen pictures with mips", [this] {
            return GetPictures( 2 );
        } ) };

        graph.AddTask( FGTask::Compute( "Screen_Picture", kPassGroup )
            .Reads( frames )
            .Writes( pictures )
            .Executes( [this]( ComputeContext &context ) {
                Compose( context );
            } ) );

        graph.AddTask( FGTask::Compute( "Screen_PictureMips", kPassGroup )
            .Writes( picturesWithMips )
            .Executes( [this]( ComputeContext &context ) {
                BuildMips( context );
            } ) );
    }

    auto MediaPlayer::IsReady( const ScreenFrame &screen ) -> bool {
        return !screen.mDecoded || screen.mDecoded->mRecorded;
    }

    auto MediaPlayer::GetBitstreams() -> eastl::vector<FGFrameBuffer> {
        eastl::vector<FGFrameBuffer> bitstreams{};

        for ( auto &screen: mScreens ) {
            // Another view may already have recorded the shared component's work.
            eastl::erase_if( screen.mDecodes, []( const mediaplayer::VideoDecodeWork &work ) {
                return work.mFrame->mRecorded;
            } );

            for ( const auto &work: screen.mDecodes ) {
                bitstreams.push_back( { .mBuffer = work.mDescription.mBitstream } );
            }
        }

        return bitstreams;
    }

    auto MediaPlayer::GetDecodeImages( const FGPipelineStage stage, const FGResourceAccess access ) const -> eastl::vector<FGFrameTexture> {
        struct ImageUse {
            rhi::TextureHandle mImage{};
            FGPipelineStage mStage{};
            FGResourceAccess mAccess{};
        };

        // A batch can read an earlier reconstruction as a later reference. Native
        // decode recording supplies those intra-pass dependencies; the graph tracks
        // the union as a write and exposes every real allocation to later readers.
        eastl::vector<ImageUse> uses{};
        const auto note{ [&uses]( const rhi::VideoSurfaceHandle &surface, const FGPipelineStage imageStage, const FGResourceAccess imageAccess ) {
            const auto image{ surface->GetImage() };
            auto known{ eastl::find_if( uses.begin(), uses.end(), [&image]( const ImageUse &use ) { return use.mImage == image; } ) };

            if ( known == uses.end() ) {
                known = MKT_ADDRESSOF( uses.emplace_back( ImageUse{ .mImage = image, .mStage = imageStage, .mAccess = imageAccess } ) );
            }

            if ( imageAccess == FGResourceAccess::eWrite ) {
                known->mAccess = imageAccess;
            }
        } };

        for ( const auto &screen: mScreens ) {
            for ( const auto &work: screen.mDecodes ) {
                const auto &decode{ work.mDescription };

                if ( !decode.mDecoder->UsesCoincidentOutput() ) {
                    note( decode.mOutput, FGPipelineStage::eVideoDecodeOutput, FGResourceAccess::eWrite );
                }

                note( decode.mReconstruction.mSurface, FGPipelineStage::eVideoDecodeReference, FGResourceAccess::eWrite );

                for ( const auto &reference: decode.mReferences ) {
                    note( reference.mSurface, FGPipelineStage::eVideoDecodeReference, FGResourceAccess::eRead );
                }
            }
        }

        eastl::vector<FGFrameTexture> images{};

        for ( const auto &use: uses ) {
            if ( use.mStage == stage && use.mAccess == access ) {
                images.push_back( { .mTexture = use.mImage } );
            }
        }

        return images;
    }

    auto MediaPlayer::GetFrames() -> eastl::vector<FGFrameTexture> {
        eastl::vector<FGFrameTexture> frames{};

        for ( auto &screen: mScreens ) {
            // Another view may already have composed it.
            screen.mNeedsComposing = screen.mNeedsComposing && screen.mPicture->NeedsComposing();

            if ( !screen.mNeedsComposing ) {
                continue;
            }

            const auto &frame{ screen.mPicture->GetFrame() };

            if ( frame.mStorage ) {
                frames.push_back( { .mTexture = frame.mColor, .mStorage = frame.mStorage } );
                frames.push_back( { .mTexture = frame.mChroma, .mStorage = frame.mStorage } );
            }
            else {
                frames.push_back( { .mTexture = frame.mColor, .mInitialUsage = kSampledUsage } );
            }
        }

        return frames;
    }

    auto MediaPlayer::GetPictures( const u32 leastMipCount ) const -> eastl::vector<FGFrameTexture> {
        eastl::vector<FGFrameTexture> pictures{};

        for ( const auto &screen: mScreens ) {
            if ( screen.mNeedsComposing && screen.mPicture->GetMipCount() >= leastMipCount ) {
                pictures.push_back( { .mTexture = screen.mTexture } );
            }
        }

        return pictures;
    }

    auto MediaPlayer::GetShownPictures() const -> eastl::vector<FGFrameTexture> {
        eastl::vector<FGFrameTexture> pictures{};

        for ( const auto &screen: mScreens ) {
            // Without a picture yet, nothing samples it ( FindScreenContent's users ).
            if ( screen.mTexture && ( screen.mNeedsComposing || screen.mPicture->HasPicture() ) ) {
                pictures.push_back( { .mTexture = screen.mTexture, .mInitialUsage = screen.mNeedsComposing ? ResourceUsage{} : kSampledUsage } );
            }
        }

        return pictures;
    }

    auto MediaPlayer::RegisterMaterialConsumers( FrameGraph &graph ) -> void {
        if ( !mPipeline.mHandle ) {
            return;
        }
        const auto *geometry{ graph.TryGetData<GeometrySceneInfo>() };
        const auto materialBuffer{ geometry ? geometry->mMaterialBuffer.mHandle : 0 };
        const auto pictures{ graph.ImportTextures( "Shown screen pictures", [this] {
            return GetShownPictures();
        } ) };

        // Shaders find the pictures by number, so whoever reads materials declares them, too.
        graph.ForEachPass( [&]( const FGPass &pass ) {
            if ( const auto material{ pass.mUses.find( materialBuffer ) }; material != pass.mUses.end() && material->second.mAccess != FGResourceAccess::eWrite ) {
                for ( const auto stage: material->second.mStages ) {
                    if ( stage != FGPipelineStage::eCopy ) {
                        graph.AddRead( pass.mName, stage, pictures );
                    }
                }
            }

            // The tracer packs its own scene/material buffer. This is its actual
            // material-reading pass; upload, denoising and unrelated UI passes do
            // not acquire video-image dependencies. Its ray-query variant is a compute pass.
            if ( pass.mName == "RayTracing_Lighting" ) {
                graph.AddRead( pass.mName, pass.mType == FGPassType::eCompute ? FGPipelineStage::eComputeShader : FGPipelineStage::eRayTracingShader, pictures );
            }

            // An image of a canvas can show a screen's picture.
            if ( pass.mName == "Canvas_Render" || pass.mName == "Canvas_RenderOverlay" ) {
                graph.AddRead( pass.mName, FGPipelineStage::ePixelShader, pictures );
            }
        } );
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
            const auto &frame{ picture.GetFrame() };
            const auto color{ context.Find( frame.mColor ) };
            const auto groups{ picture.GetGroups() };

            context.Bind( mPipeline );
            context.SetParameters( picture.MakeParameters( context.GetSRV( color ), context.GetSRV( frame.mStorage ? context.Find( frame.mChroma ) : color ),
                context.GetUAV( context.Find( screen.mTexture ) ), context.GetSampler( mSampler ) ) );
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
            const auto output{ context.Find( screen.mTexture ) };
            context.Bind( mMipPipeline );

            for ( u32 level{ 1 }; level < picture.GetMipCount(); ++level ) {
                if ( level > 1 ) {
                    context.WaitForWrites( output );
                }

                const auto groups{ picture.GetMipGroups( level ) };
                context.SetParameters( picture.MakeMipParameters( level, context.GetUAV( output, level - 1 ), context.GetUAV( output, level ) ) );
                context.Dispatch( groups.x, groups.y, groups.z );
            }

            picture.MarkComposed();
        }
    }
}// namespace mikoto::graphics
