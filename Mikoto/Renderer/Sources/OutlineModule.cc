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

#include <glm/glm.hpp>

#include <Core/Core.hh>
#include <Core/Profiler.hh>

#include <Renderer/Rhi/Utility.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/OutlineModule.hh>
#include <Renderer/ForwardRenderer/Passes/MousePickingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>

namespace mikoto::renderer {

    // Only distances inside width + the one-pixel antialiasing fringe matter.
    static auto FirstOutlineJump( core::f32 width ) -> core::u32 {
        const auto extent{ core::as<core::u32>( std::ceil( width + 1.0f ) ) };
        core::u32 power{ 1 };

        while ( power < extent ) {
            power *= 2;
        }

        return eastl::max( 1u, power / 2 );
    }

    static auto CreateOutlineTexture( FrameGraph& graph, eastl::string_view name,
        rhi::RenderResolution resolution, rhi::Format format, rhi::TextureUsageFlags usage,
        rhi::Multisampling samples = rhi::Multisampling::eMsaaX1 ) -> FGTextureHandle {
        const auto [width, height]{ rhi::InferDimensions( resolution ) };
        return graph.Create( FGTextureDescription{}.SetName( name ).SetWidth( core::as<core::u32>( width ) ).SetHeight( core::as<core::u32>( height ) ).SetFormat( format ).SetUsage( usage ).SetMultisampling( samples ) );
    }

    // Jump-flood ping-pong targets live only between seed init and composite.
    static auto CreateTransientOutlineTexture( FrameGraph& graph, eastl::string_view name,
        rhi::RenderResolution resolution, rhi::Format format, rhi::TextureUsageFlags usage ) -> FGTextureHandle {
        const auto [width, height]{ rhi::InferDimensions( resolution ) };
        return graph.CreateTransient( FGTextureDescription{}
            .SetName( name )
            .SetWidth( core::as<core::u32>( width ) )
            .SetHeight( core::as<core::u32>( height ) )
            .SetFormat( format )
            .SetUsage( usage ) );
    }

    static auto CreateOutlinePipeline( FrameGraph& graph, eastl::string_view name,
        const char* fragment, rhi::Format format,
        rhi::Multisampling samples = rhi::Multisampling::eMsaaX1,
        bool blend = false, const char* vertex = "FullQuad_Vert.slang" ) -> FGPipelineHandle {
        return graph.Create( FGPipelineDescription{}.SetName( name ).SetPipelineType( rhi::PipelineType::eGraphics ).SetTopology( rhi::PrimitiveTopology::eTriangleList ).SetCullMode( rhi::CullMode::eNone ).SetDepthTest( false ).SetDepthWrite( false ).SetBlendEnable( blend ).SetMultisampling( samples ).AddColorFormat( format ).PushShader( vertex, FGStageType::eVertex ).PushShader( fragment, FGStageType::ePixel ) );
    }

    static auto BeginOutlineRender( RasterContext& ctx, FGTextureHandle target,
        FGPipelineHandle pipeline, rhi::RenderResolution resolution, rhi::Color clear,
        rhi::LoadOp load = rhi::LoadOp::eClear ) -> void {
        const auto [width, height]{ rhi::InferDimensions( resolution ) };
        ctx.BeginRender( RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
            .AddRenderTarget( target, clear, load ) );
        ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect(
            rhi::Viewport( core::as<core::f32>( width ), core::as<core::f32>( height ) ) ) );
        ctx.Bind( pipeline );
    }

    OutlineModule::OutlineModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto OutlineModule::SetGeometryManager( GeometryModule& geometry ) -> void {
        if ( mGeometry != &geometry ) {
            mGeometry = &geometry;
            BumpRevision();
        }
    }

    auto OutlineModule::SetEnabled( bool enabled ) -> void {
        if ( mEnabled != enabled ) {
            mEnabled = enabled;
            BumpRevision();
        }
    }

    auto OutlineModule::SetStyle( const core::float4& color, core::f32 width ) -> void {
        const auto sanitizedColor{ glm::clamp( color, core::float4{ 0 }, core::float4{ 1 } ) };
        const auto sanitizedWidth{ glm::clamp( width, 1.0f, kMaxOutlineWidth ) };

        if ( mColor != sanitizedColor || mWidth != sanitizedWidth ) {
            mColor = sanitizedColor;
            mWidth = sanitizedWidth;
            BumpRevision();
        }
    }

    auto OutlineModule::RegisterHighlightFilter( FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();
        auto& info{ graph.GetOrCreate<OutlineModuleInfo>() };
        info.mHighlightedDraws = graph.Create( FGBufferDescription{}
            .SetName( "Outline_HighlightedDraws" )
            .SetUsage( rhi::BufferUsageFlagsBits::IndirectDraw | rhi::BufferUsageFlagsBits::CopySource | rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( 16 * sizeof( DrawIndexedIndirectCommand ) ) );
        info.mHighlightedInstances = graph.Create( FGBufferDescription{}
            .SetName( "Outline_HighlightedInstances" )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource | rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( 16 * sizeof( core::u32 ) ) );

        // World extraction ( and so HighlightComponent membership ) finished during preparation.
        graph.AddTask( FGTask::Transfer( "Outline_HighlightPrepare" )
            .CopyDestination( graph.GetData<OutlineModuleInfo>().mHighlightedDraws )
            .CopyDestination( graph.GetData<OutlineModuleInfo>().mHighlightedInstances )
            .Executes( [this]( TransferContext& ctx, core::Blackboard& b ) {
                mUploads.Clear();
                auto& outline{ b.Get<OutlineModuleInfo>() };

                if ( !IsRevision( outline.mSettingsRevision ) ) {
                    outline.mColor = mColor;
                    outline.mWidth = mWidth;
                    outline.mFirstJumpStep = FirstOutlineJump( mWidth );
                    outline.mSettingsRevision = GetRevision();
                }

                mHighlightedDraws.clear();
                mHighlightedInstances.clear();

                if ( mEnabled && mGeometry && mColor.a > 0 ) {
                    mGeometry->AppendHighlightedDraws( mHighlightedDraws, mHighlightedInstances );
                }

                outline.mDrawCount = core::as<core::u32>( mHighlightedDraws.size() );
                outline.mEnabled = outline.mDrawCount != 0;

                if ( !outline.mEnabled ) {
                    return;
                }

                const auto bytes{ mHighlightedDraws.size() * sizeof( DrawIndexedIndirectCommand ) };
                ctx.EnsureBufferCapacity( outline.mHighlightedDraws, bytes );
                mUploads.Upload( outline.mHighlightedDraws, 0, mHighlightedDraws.data(), bytes );

                const auto instanceBytes{ mHighlightedInstances.size() * sizeof( core::u32 ) };
                ctx.EnsureBufferCapacity( outline.mHighlightedInstances, instanceBytes );
                mUploads.Upload( outline.mHighlightedInstances, 0, mHighlightedInstances.data(), instanceBytes );
            } ) );
        graph.AddTask( FGTask::Transfer( "Outline_HighlightFilter" )
            .CopyDestination( graph.GetData<OutlineModuleInfo>().mHighlightedDraws )
            .CopyDestination( graph.GetData<OutlineModuleInfo>().mHighlightedInstances )
            .Executes( [this]( TransferContext& ctx, core::Blackboard& ) {
                mUploads.Submit( ctx );
            } ) );
    }

    auto OutlineModule::RegisterInteriorMask( FrameGraph& graph, rhi::Multisampling samples ) -> void {
        MKT_BEGIN_PROFILER_NAMED();
        auto& info{ graph.GetOrCreate<OutlineModuleInfo>() };
        // Use the HDR format covered by the renderer's device sample-count check.
        // White covered samples also supply the BUFFERFILL silhouette; no second mesh draw is needed.
        info.mInteriorMask = CreateOutlineTexture( graph, "Outline_InteriorMask", mResolution,
            rhi::Format::eRGBA16_FLOAT, rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopySource, samples );
        const auto pipeline{ CreateOutlinePipeline( graph, "Outline_InteriorPipeline",
            "OutlineSilhouette_Frag.slang", rhi::Format::eRGBA16_FLOAT, samples, false,
            "OutlineSilhouette_Vert.slang" ) };
        {
            const auto& scene{ graph.GetData<GeometrySceneInfo>() };

            auto task{ FGTask::Raster( "Outline_InteriorMask" ) };

            task.Reads( FGPipelineStage::eVertexShader, graph.GetData<CameraModuleInfo>().mCameraData );

            task.IndexBuffer( scene.mIndexBuffer );
            UseGeometryScene( task, scene, FGPipelineStage::eVertexShader );

            task.Reads( scene.mMaterialBuffer )
                .Reads( FGPipelineStage::eVertexShader, graph.GetData<OutlineModuleInfo>().mHighlightedInstances )
                .IndirectArguments( graph.GetData<OutlineModuleInfo>().mHighlightedDraws )
                .ColorAttachment( graph.GetData<OutlineModuleInfo>().mInteriorMask );

            graph.AddTask( task.Executes( [this, pipeline]( RasterContext& ctx, core::Blackboard& b ) {
                const auto& outline{ b.Get<OutlineModuleInfo>() };

                if ( !outline.mEnabled ) {
                    return;
                }

                const auto& scene{ b.Get<GeometrySceneInfo>() };

                // Matches OutlineSilhouette_Vert DrawParams; one instanced draw per highlighted instance.
                struct Parameters {
                    core::u64 mScene{};
                    core::u64 mInstances{};
                    core::u64 mCamera{};
                    core::u64 mMaterials{};
                    core::u32 mSampler{};
                } params{
                    .mScene = ctx.GetAddress( scene.mSceneBuffer ),
                    .mInstances = ctx.GetAddress( outline.mHighlightedInstances ),
                    .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                    .mMaterials = ctx.GetAddress( scene.mMaterialBuffer ),
                    .mSampler = ctx.GetSampler( scene.mMaterialSampler ),
                };
                ctx.SetParameters( params );
                BeginOutlineRender( ctx, outline.mInteriorMask, pipeline, mResolution, rhi::Color{ 0.0f } );
                ctx.DrawIndexedIndirect( DrawIndexedIndirectState{}
                    .SetIndexBuffer( scene.mIndexBuffer )
                    .SetBuffer( outline.mHighlightedDraws )
                    .SetDrawCount( outline.mDrawCount ) );
                ctx.EndRender();
            } ) );
        }
    }

    auto OutlineModule::RegisterSilhouette( FrameGraph& graph, rhi::Multisampling samples ) -> void {
        MKT_BEGIN_PROFILER_NAMED();
        auto& info{ graph.GetOrCreate<OutlineModuleInfo>() };

        if ( samples == rhi::Multisampling::eMsaaX1 ) {
            info.mSilhouette = info.mInteriorMask;
            return;
        }

        info.mSilhouette = CreateOutlineTexture( graph, "Outline_Silhouette", mResolution,
            rhi::Format::eRGBA16_FLOAT, rhi::TextureUsageFlagsBits::CopyDest | rhi::TextureUsageFlagsBits::ShaderResource );
        const auto source{ info.mInteriorMask };
        const auto target{ info.mSilhouette };
        graph.AddTask( FGTask::Transfer( "Outline_SilhouetteResolve" )
            .Reads( FGPipelineStage::eResolve, source )
            .Writes( FGPipelineStage::eResolve, target )
            .Executes( [source, target]( TransferContext& ctx, core::Blackboard& b ) {
                if ( b.Get<OutlineModuleInfo>().mEnabled ) {
                    ctx.Resolve( source, target );
                }
            } ) );
    }

    auto OutlineModule::RegisterSeedInit( FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();
        auto& info{ graph.GetOrCreate<OutlineModuleInfo>() };
        info.mSeeds[0] = CreateTransientOutlineTexture( graph, "Outline_Seeds0", mResolution, rhi::Format::eRG16_SNORM,
            rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource );
        const auto pipeline{ CreateOutlinePipeline( graph, "Outline_SeedPipeline", "OutlineSeed_Frag.slang", rhi::Format::eRG16_SNORM ) };
        {
            const auto& outline{ graph.GetData<OutlineModuleInfo>() };

            graph.AddTask( FGTask::Raster( "Outline_SeedInit" )
                .Reads( outline.mSilhouette )
                .ColorAttachment( outline.mSeeds[0] )
                .Executes( [this, pipeline]( RasterContext& ctx, core::Blackboard& b ) {
                    const auto& outline{ b.Get<OutlineModuleInfo>() };

                    if ( !outline.mEnabled ) {
                        return;
                    }

                    struct Parameters {
                        core::u32 mSilhouette;
                    } params{
                        .mSilhouette = ctx.GetSRV( outline.mSilhouette ),
                    };
                    ctx.SetParameters( params );
                    BeginOutlineRender( ctx, outline.mSeeds[0], pipeline, mResolution, rhi::Color{ -1.0f } );
                    ctx.Draw( 3 );
                    ctx.EndRender();
                } ) );
        }
    }

    auto OutlineModule::RegisterJumpFlood( FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();
        auto& info{ graph.GetOrCreate<OutlineModuleInfo>() };
        info.mSeeds[1] = CreateTransientOutlineTexture( graph, "Outline_Seeds1", mResolution, rhi::Format::eRG16_SNORM,
            rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource );
        const auto pipeline{ CreateOutlinePipeline( graph, "Outline_JumpPipeline", "OutlineJumpFlood_Frag.slang", rhi::Format::eRG16_SNORM ) };

        for ( core::u32 step{ FirstOutlineJump( kMaxOutlineWidth ) }; step; step /= 2 ) {
            for ( core::u32 axis{}; axis < 2; ++axis ) {
                const auto input{ info.mSeeds[axis] };
                const auto output{ info.mSeeds[1 - axis] };
                graph.AddTask( FGTask::Raster( string::Format( "Outline_JFA_{}_Step{}", axis == 0 ? "X" : "Y", step ) )
                    .Reads( input )
                    .ColorAttachment( output )
                    .Executes( [this, pipeline, input, output, step, axis]( RasterContext& ctx, core::Blackboard& b ) {
                        const auto& outline{ b.Get<OutlineModuleInfo>() };

                        if ( !outline.mEnabled || step > outline.mFirstJumpStep ) {
                            return;
                        }

                        struct Parameters {
                            core::u32 mSeeds;
                            core::u32 mStep;
                            core::u32 mAxis;
                            core::u32 mPadding;
                        } params{
                            .mSeeds = ctx.GetSRV( input ),
                            .mStep = step,
                            .mAxis = axis,
                            .mPadding = 0,
                        };
                        ctx.SetParameters( params );
                        BeginOutlineRender( ctx, output, pipeline, mResolution, rhi::Color{ -1.0f } );
                        ctx.Draw( 3 );
                        ctx.EndRender();
                    } ) );
            }
        }
        // Every executed X/Y pair ends in seed 0. Skipping larger pairs cannot change parity.
    }

    auto OutlineModule::RegisterOutline( FrameGraph& graph, rhi::Multisampling samples ) -> void {
        MKT_BEGIN_PROFILER_NAMED();
        auto& info{ graph.GetOrCreate<OutlineModuleInfo>() };
        info.mResolvedColor = CreateOutlineTexture( graph, "Outline_Color", mResolution, rhi::Format::eRGBA16_FLOAT,
            rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::CopyDest | rhi::TextureUsageFlagsBits::ShaderResource );
        const bool multisampled{ samples != rhi::Multisampling::eMsaaX1 };
        const auto target{ multisampled ? CreateOutlineTexture( graph, "Outline_MSAA_Color", mResolution,
                                              rhi::Format::eRGBA16_FLOAT, rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::CopySource, samples )
                                        : info.mResolvedColor };
        const auto pipeline{ CreateOutlinePipeline( graph, "Outline_ColorPipeline",
            multisampled ? "OutlineCompositeMSAA_Frag.slang" : "OutlineComposite_Frag.slang", rhi::Format::eRGBA16_FLOAT, samples ) };
        {
            const auto& outline{ graph.GetData<OutlineModuleInfo>() };

            graph.AddTask( FGTask::Raster( "Outline_Render" )
                .Reads( outline.mSeeds[0] )
                .Reads( outline.mInteriorMask )
                .ColorAttachment( target )
                .Executes( [this, pipeline, target]( RasterContext& ctx, core::Blackboard& b ) {
                    const auto& outline{ b.Get<OutlineModuleInfo>() };

                    if ( !outline.mEnabled ) {
                        return;
                    }

                    struct Parameters {
                        core::float4 mColor;
                        core::u32 mSeeds;
                        core::f32 mWidth;
                        core::u32 mInterior;
                        core::u32 mPadding;
                    } params{
                        .mColor = outline.mColor,
                        .mSeeds = ctx.GetSRV( outline.mSeeds[0] ),
                        .mWidth = outline.mWidth,
                        .mInterior = ctx.GetSRV( outline.mInteriorMask ),
                        .mPadding = 0,
                    };
                    ctx.SetParameters( params );
                    // Kept separate from scene color so atmosphere cannot erase background outlines.
                    BeginOutlineRender( ctx, target, pipeline, mResolution, rhi::kColorTransparent );
                    ctx.Draw( 3 );
                    ctx.EndRender();
                } ) );
        }

        if ( multisampled ) {
            const auto resolved{ info.mResolvedColor };
            graph.AddTask( FGTask::Transfer( "Outline_ColorResolve" )
                .Reads( FGPipelineStage::eResolve, target )
                .Writes( FGPipelineStage::eResolve, resolved )
                .Executes( [target, resolved]( TransferContext& ctx, core::Blackboard& b ) {
                    if ( b.Get<OutlineModuleInfo>().mEnabled ) {
                        ctx.Resolve( target, resolved );
                    }
                } ) );
        }
    }

    auto OutlineModule::RegisterComposite( FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();
        const auto pipeline{ CreateOutlinePipeline( graph, "Outline_OverlayPipeline", "OutlineOverlay_Frag.slang",
            rhi::Format::eBGRA8_UNORM, rhi::Multisampling::eMsaaX1, true ) };
        graph.AddTask( FGTask::Raster( "Outline_Composite" )
            .Reads( graph.GetData<MousePickingModuleInfo>().mColorImage )
            .Reads( graph.GetData<OutlineModuleInfo>().mResolvedColor )
            .ColorAttachment( graph.GetData<PresentationPassData>().mColorImage )
            .Executes( [this, pipeline]( RasterContext& ctx, core::Blackboard& b ) {
                const auto& outline{ b.Get<OutlineModuleInfo>() };

                if ( !outline.mEnabled && !mTextureDropHover ) {
                    return;
                }

                struct Parameters {
                    core::u32 mOutline;
                    core::u32 mIDs;
                    core::u32 mHover;
                    core::u32 mShowOutline;
                } params{
                    .mOutline = ctx.GetSRV( outline.mResolvedColor ),
                    .mIDs = ctx.GetSRV( b.Get<MousePickingModuleInfo>().mColorImage ),
                    .mHover = mTextureDropHover,
                    .mShowOutline = outline.mEnabled ? 1u : 0u,
                };
                ctx.SetParameters( params );
                BeginOutlineRender( ctx, b.Get<PresentationPassData>().mColorImage, pipeline, mResolution,
                    rhi::Color{}, rhi::LoadOp::eLoad );
                ctx.Draw( 3 );
                ctx.EndRender();
            } ) );
    }
}// namespace mikoto::renderer
