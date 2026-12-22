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

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/OutlineModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>
#include <Renderer/Rhi/Utility.hh>

namespace mikoto::renderer {

    // Coverage, group, style and distance as floats, exact for every integer up to 2048.
    static constexpr rhi::Format kSilhouetteFormat{ rhi::Format::eRGBA16_FLOAT };
    static constexpr rhi::Format kSeedFormat{ rhi::Format::eRG16_SNORM };
    static constexpr core::usize kInitialStyles{ 16 };
    static constexpr core::u32 kGroupShift{ 16 };
    static constexpr core::cstr kFullscreenVertexShader{ "FullQuad_Vert.slang" };

    // The largest jump a width needs: only distances within the width and the one-pixel
    // antialiased fringe matter.
    static auto GetFirstJump( core::f32 width ) -> core::u32 {
        const auto extent{ core::as<core::u32>( std::ceil( width + 1.0f ) ) };
        core::u32 power{ 1 };

        while ( power < extent ) {
            power *= 2;
        }

        return eastl::max( 1u, power / 2 );
    }

    OutlineModule::OutlineModule( eastl::string_view name, rhi::RenderResolution resolution )
        : mName{ name }, mResolution{ resolution }, mMaskPass{ GetName( "Mask" ), resolution } {
    }

    auto OutlineModule::RegisterMasks( FrameGraph &graph, rhi::Multisampling samples ) -> void {
        MKT_BEGIN_PROFILER();
        RegisterStyles( graph );
        RegisterMask( graph, samples );
        RegisterVisibleActors( graph );
        RegisterResolve( graph, samples );
        RegisterSeeds( graph );
        RegisterJumpFlood( graph );
    }

    auto OutlineModule::RegisterOverlay( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();
        const auto pipeline{ CreatePipeline( graph, "OverlayPipeline", "OutlineOverlay_Frag.slang", rhi::Format::eBGRA8_UNORM, true ) };

        graph.AddTask( FGTask::Raster( GetName( "Overlay" ) )
            .Reads( mStyleBuffer )
            .Reads( mSilhouette )
            .Reads( mSeeds[0] )
            .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .ColorAttachment( graph.GetData<PresentationPassData>().mColorImage )
            .Executes( [this, pipeline]( RasterContext &context, core::Blackboard &blackboard ) {
                if ( !mMaskPass.IsActive() ) {
                    return;
                }

                // Matches OutlineOverlay_Frag DrawParams.
                struct Parameters {
                    core::u64 mStyles{};
                    core::u64 mCamera{};
                    core::u32 mSeeds{};
                    core::u32 mSilhouette{};
                    core::u32 mSceneDepth{};
                    core::u32 mPadding{};
                } parameters{
                    .mStyles = context.GetAddress( mStyleBuffer ),
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mSeeds = context.GetSRV( mSeeds[0] ),
                    .mSilhouette = context.GetSRV( mSilhouette ),
                    .mSceneDepth = context.GetSRV( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                };
                context.SetParameters( parameters );
                BeginRender( context, blackboard.Get<PresentationPassData>().mColorImage, pipeline, rhi::Color{}, rhi::LoadOp::eLoad );
                context.Draw( 3 );
                context.EndRender();
            } ) );
    }

    auto OutlineModule::GetSet() -> OutlineSet & {
        return mSet;
    }

    auto OutlineModule::GetMaskPass() -> ActorMaskPass & {
        return mMaskPass;
    }

    // Two passes: growing the buffer replaces it, so the copy is recorded after.
    auto OutlineModule::RegisterStyles( FrameGraph &graph ) -> void {
        mStyleBuffer = graph.Create( FGBufferDescription{}
            .SetName( GetName( "Styles" ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource | rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( kInitialStyles * sizeof( OutlineStyle ) ) );

        graph.AddTask( FGTask::Transfer( GetName( "PrepareStyles" ) )
            .CopyDestination( mStyleBuffer )
            .Executes( [this]( TransferContext &context ) {
                mUploads.Clear();

                if ( const auto &styles{ mSet.GetStyles() }; !mSet.IsEmpty() ) {
                    const auto bytes{ styles.size() * sizeof( OutlineStyle ) };
                    context.EnsureBufferCapacity( mStyleBuffer, bytes );
                    mUploads.Upload( mStyleBuffer, 0, styles.data(), bytes );
                    mFirstJump = GetFirstJump( mSet.GetMaxWidth() );
                }
            } ) );
        graph.AddTask( FGTask::Transfer( GetName( "UploadStyles" ) )
            .CopyDestination( mStyleBuffer )
            .Executes( [this]( TransferContext &context ) {
                mUploads.Submit( context );
            } ) );
    }

    // Every outlined actor without depth, so outlines show through what stands in front. Its
    // number is its group and style; matches UnpackOutlineActor in base/Outline_Helpers.slang.
    auto OutlineModule::RegisterMask( FrameGraph &graph, rhi::Multisampling samples ) -> void {
        mMask = CreateTarget( graph, "Mask", kActorMaskFormat, samples );
        mMaskPass.Register( graph, [this]( ActorMask &mask ) {
            if ( mSet.IsEmpty() ) {
                return;
            }

            mask.mGetValue = [this]( entt::entity entity ) -> core::u32 {
                const auto *item{ mSet.Find( entity ) };
                return item ? item->mGroup << kGroupShift | item->mStyle : 0u;
            };

            for ( const auto &[entity, item]: mSet.GetItems() ) {
                mask.mMeshes.push_back( entity );
            }
        } );
        mMaskPass.RegisterDraw( graph, { .mTarget = mMask, .mSamples = samples } );
    }

    // The scene's depth, moved back a little so nothing hides itself and a sole sunk into the
    // floor still counts, then the outlined actors over it: what is left of them is visible, and
    // the depth where it is becomes their own. One sample a pixel, as the prepass has.
    auto OutlineModule::RegisterVisibleActors( FrameGraph &graph ) -> void {
        const auto [width, height]{ rhi::InferDimensions( mResolution ) };
        const auto sceneDepth{ graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget };
        const auto cameraData{ graph.GetData<CameraModuleInfo>().mCameraData };

        mVisibleActors = CreateTarget( graph, "VisibleActors", kActorMaskFormat );
        mVisibleDepth = graph.CreateTransient( FGTextureDescription{}
            .SetName( GetName( "VisibleDepth" ) )
            .SetWidth( core::as<core::u32>( width ) )
            .SetHeight( core::as<core::u32>( height ) )
            .SetFormat( rhi::Format::eD32 )
            .SetUsage( rhi::TextureUsageFlagsBits::DepthTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( GetName( "OccludersPipeline" ) )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .PushShader( kFullscreenVertexShader, FGStageType::eVertex )
            .PushShader( "OutlineOccluders_Frag.slang", FGStageType::ePixel ) ) };

        graph.AddTask( FGTask::Raster( GetName( "Occluders" ) )
            .Reads( sceneDepth )
            .Reads( cameraData )
            .DepthAttachment( mVisibleDepth )
            .Executes( [this, pipeline, sceneDepth, cameraData]( RasterContext &context ) {
                if ( !NeedsVisibleActors() ) {
                    return;
                }

                // Matches OutlineOccluders_Frag DrawParams.
                struct Parameters {
                    core::u64 mCamera{};
                    core::u32 mSceneDepth{};
                    core::u32 mPadding{};
                } parameters{
                    .mCamera = context.GetAddress( cameraData ),
                    .mSceneDepth = context.GetSRV( sceneDepth ),
                };
                const auto [width, height]{ rhi::InferDimensions( mResolution ) };
                context.SetParameters( parameters );
                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
                    .AddDepthTarget( mVisibleDepth ) );
                context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect(
                    rhi::Viewport( core::as<core::f32>( width ), core::as<core::f32>( height ) ) ) );
                context.Bind( pipeline );
                context.Draw( 3 );
                context.EndRender();
            } ) );

        mMaskPass.RegisterDraw( graph, {
            .mName = "DrawVisible",
            .mTarget = mVisibleActors,
            .mDepth = mVisibleDepth,
            .mClearDepth = false,
            .mIsNeeded = [this] { return NeedsVisibleActors(); },
        } );
    }

    auto OutlineModule::RegisterResolve( FrameGraph &graph, rhi::Multisampling samples ) -> void {
        mSilhouette = CreateTarget( graph, "Silhouette", kSilhouetteFormat );
        const auto pipeline{ CreatePipeline( graph, "ResolvePipeline",
            samples == rhi::Multisampling::eMsaaX1 ? "OutlineResolve_Frag.slang" : "OutlineResolveMSAA_Frag.slang", kSilhouetteFormat ) };

        graph.AddTask( FGTask::Raster( GetName( "Resolve" ) )
            .Reads( mMask )
            .Reads( mVisibleActors )
            .Reads( mVisibleDepth )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .ColorAttachment( mSilhouette )
            .Executes( [this, pipeline]( RasterContext &context, core::Blackboard &blackboard ) {
                if ( !mMaskPass.IsActive() ) {
                    return;
                }

                // Matches base/OutlineResolve_Helpers.slang DrawParams.
                struct Parameters {
                    core::u64 mCamera{};
                    core::u32 mMask{};
                    core::u32 mVisibleActors{};
                    core::u32 mVisibleDepth{};
                    core::u32 mHasVisibleActors{};
                } parameters{
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mMask = context.GetSRV( mMask ),
                    .mVisibleActors = context.GetSRV( mVisibleActors ),
                    .mVisibleDepth = context.GetSRV( mVisibleDepth ),
                    .mHasVisibleActors = NeedsVisibleActors() ? 1u : 0u,
                };
                context.SetParameters( parameters );
                BeginRender( context, mSilhouette, pipeline, rhi::kColorTransparent );
                context.Draw( 3 );
                context.EndRender();
            } ) );
    }

    auto OutlineModule::RegisterSeeds( FrameGraph &graph ) -> void {
        mSeeds[0] = CreateTarget( graph, "Seeds0", kSeedFormat );
        const auto pipeline{ CreatePipeline( graph, "SeedPipeline", "OutlineSeed_Frag.slang", kSeedFormat ) };

        graph.AddTask( FGTask::Raster( GetName( "Seeds" ) )
            .Reads( mSilhouette )
            .ColorAttachment( mSeeds[0] )
            .Executes( [this, pipeline]( RasterContext &context ) {
                if ( !mMaskPass.IsActive() ) {
                    return;
                }

                // Matches OutlineSeed_Frag DrawParams.
                struct Parameters {
                    core::u32 mSilhouette{};
                } parameters{
                    .mSilhouette = context.GetSRV( mSilhouette ),
                };
                context.SetParameters( parameters );
                BeginRender( context, mSeeds[0], pipeline, rhi::Color{ -1.0f } );
                context.Draw( 3 );
                context.EndRender();
            } ) );
    }

    // The passes of every width exist; those above the widest outline's first jump return early.
    // Each step runs along X and then Y, so the result always ends in seed target 0.
    auto OutlineModule::RegisterJumpFlood( FrameGraph &graph ) -> void {
        mSeeds[1] = CreateTarget( graph, "Seeds1", kSeedFormat );
        const auto pipeline{ CreatePipeline( graph, "JumpPipeline", "OutlineJumpFlood_Frag.slang", kSeedFormat ) };

        for ( auto step{ GetFirstJump( kMaxOutlineWidth ) }; step > 0; step /= 2 ) {
            for ( core::u32 axis{}; axis < 2; ++axis ) {
                const auto input{ mSeeds[axis] };
                const auto output{ mSeeds[1 - axis] };

                graph.AddTask( FGTask::Raster( GetName( string::Format( "Jump{}{}", step, axis == 0 ? "X" : "Y" ) ) )
                    .Reads( input )
                    .ColorAttachment( output )
                    .Executes( [this, pipeline, input, output, step, axis]( RasterContext &context ) {
                        if ( !mMaskPass.IsActive() || step > mFirstJump ) {
                            return;
                        }

                        // Matches OutlineJumpFlood_Frag DrawParams.
                        struct Parameters {
                            core::u32 mSeeds{};
                            core::u32 mStep{};
                            core::u32 mAxis{};
                            core::u32 mPadding{};
                        } parameters{
                            .mSeeds = context.GetSRV( input ),
                            .mStep = step,
                            .mAxis = axis,
                        };
                        context.SetParameters( parameters );
                        BeginRender( context, output, pipeline, rhi::Color{ -1.0f } );
                        context.Draw( 3 );
                        context.EndRender();
                    } ) );
            }
        }
    }

    auto OutlineModule::BeginRender( RasterContext &context, FGTextureHandle target, FGPipelineHandle pipeline,
        rhi::Color clear, rhi::LoadOp load ) const -> void {
        const auto [width, height]{ rhi::InferDimensions( mResolution ) };
        context.BeginRender( RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
            .AddRenderTarget( target, clear, load ) );
        context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect(
            rhi::Viewport( core::as<core::f32>( width ), core::as<core::f32>( height ) ) ) );
        context.Bind( pipeline );
    }

    auto OutlineModule::NeedsVisibleActors() const -> bool {
        return mMaskPass.IsActive() && mSet.DependsOnVisibility();
    }

    // Everything lives between the mask and the overlay, so single-sample targets share memory.
    auto OutlineModule::CreateTarget( FrameGraph &graph, eastl::string_view name, rhi::Format format, rhi::Multisampling samples ) const -> FGTextureHandle {
        const auto [width, height]{ rhi::InferDimensions( mResolution ) };
        const auto description{ FGTextureDescription{}
            .SetName( GetName( name ) )
            .SetWidth( core::as<core::u32>( width ) )
            .SetHeight( core::as<core::u32>( height ) )
            .SetFormat( format )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource )
            .SetMultisampling( samples ) };
        return samples == rhi::Multisampling::eMsaaX1 ? graph.CreateTransient( description ) : graph.Create( description );
    }

    auto OutlineModule::CreatePipeline( FrameGraph &graph, eastl::string_view name, core::cstr fragment,
        rhi::Format format, bool blend ) const -> FGPipelineHandle {
        return graph.Create( FGPipelineDescription{}
            .SetName( GetName( name ) )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( blend )
            .AddColorFormat( format )
            .PushShader( kFullscreenVertexShader, FGStageType::eVertex )
            .PushShader( fragment, FGStageType::ePixel ) );
    }

    auto OutlineModule::GetName( eastl::string_view name ) const -> eastl::string {
        return string::Format( "{}_{}", mName, name );
    }
}// namespace mikoto::renderer
