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

#include <EASTL/array.h>

#include <Core/Blackboard.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/SubsurfaceScatteringModule.hh>

namespace mikoto::renderer {

    using namespace core;
    using namespace rhi;

    // Samples of the disc around each pixel.
    static constexpr u32 kTemporalScatterSamples{ 24 };
    static constexpr u32 kScatterSamples{ 48 };

    // Every subsurface image lives for one frame: lighting fills it, scattering
    // and the composite consume it. All of them alias other per-frame memory.
    static auto CreateSubsurfaceTarget( FrameGraph& graph, cstr name, u32 width, u32 height ) -> FGTextureHandle {
        return graph.CreateTransient( FGTextureDescription{}
            .SetName( name )
            .SetWidth( width )
            .SetHeight( height )
            .SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .SetUsage( TextureUsageFlagsBits::RenderTarget | TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::CopySource ) );
    }

    // Fullscreen triangle into one target, shared by scattering and the composite.
    static auto CreateFullscreenPipeline( FrameGraph& graph, cstr name, cstr shader ) -> FGPipelineHandle {
        return graph.Create( FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( PipelineType::eGraphics )
            .SetTopology( PrimitiveTopology::eTriangleList )
            .SetCullMode( CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .PushShader( "ThumbnailFullscreen_Vert.slang", FGStageType::eVertex )
            .PushShader( shader, FGStageType::ePixel ) );
    }

    static auto DrawFullscreen( RasterContext& ctx, FGTextureHandle output, FGPipelineHandle pipeline, u32 width, u32 height ) -> void {
        ctx.BeginRender( RenderBeginDescription{}
            .SetRenderArea( Rect{ as<i32>( width ), as<i32>( height ) } )
            .AddRenderTarget( output, Color{ 0, 0, 0, 0 }, LoadOp::eClear ) );
        ctx.SetViewport( ViewportState{}
            .AddViewportAndScissorRect( Viewport{ as<f32>( width ), as<f32>( height ) } ) );

        ctx.Bind( pipeline );
        ctx.Draw( 3 );
        ctx.EndRender();
    }

    auto SubsurfaceScatteringModule::RegisterScatterPass( FrameGraph& graph, RenderResolution resolution, const bool isTemporal ) -> void {
        const auto [renderWidth, renderHeight]{ InferDimensions( resolution ) };
        const u32 width{ as<u32>( renderWidth ) };
        const u32 height{ as<u32>( renderHeight ) };

        auto& info{ graph.GetOrCreate<SubsurfaceScatteringInfo>() };
        const auto output{ CreateSubsurfaceTarget( graph, "Subsurface_Scattered", width, height ) };
        info.mScattered = output;

        const auto pipeline{ CreateFullscreenPipeline( graph, "Subsurface_Scatter", "SubsurfaceScatter_Frag.slang" ) };
        const auto original{ info.mDiffuse };
        const auto metadata{ info.mIdentityDepth };
        const auto materials{ graph.GetData<GeometrySceneInfo>().mMaterialBuffer };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };

        graph.AddTask( FGTask::Raster( "Subsurface_Scatter", kPassGroup )
            .Reads( original )
            .Reads( metadata )
            .Reads( materials )
            .Reads( camera )
            .ColorAttachment( output )
            .Executes( [=]( RasterContext& ctx, Blackboard& ) {
                struct Parameters {
                    SPointer mMaterials;
                    SPointer mCamera;
                    u32 mOriginal;
                    u32 mMetadata;
                    u32 mWidth;
                    u32 mHeight;
                    u32 mSamples;
                    u32 mFrame;
                };

                ctx.SetParameters( Parameters{
                    .mMaterials = ctx.GetAddress( materials ),
                    .mCamera = ctx.GetAddress( camera ),
                    .mOriginal = ctx.GetSRV( original ),
                    .mMetadata = ctx.GetSRV( metadata ),
                    .mWidth = width,
                    .mHeight = height,
                    .mSamples = isTemporal ? kTemporalScatterSamples : kScatterSamples,
                    .mFrame = isTemporal ? as<u32>( RenderSystem::Get()->GetFrameIndex() ) : 0u,
                } );
                DrawFullscreen( ctx, output, pipeline, width, height );
            } ) );
    }

    auto SubsurfaceScatteringModule::RegisterCompositePass( FrameGraph& graph, RenderResolution resolution, Multisampling multisampling ) -> void {
        const auto [renderWidth, renderHeight]{ InferDimensions( resolution ) };
        const u32 width{ as<u32>( renderWidth ) };
        const u32 height{ as<u32>( renderHeight ) };

        const auto& info{ graph.GetData<SubsurfaceScatteringInfo>() };
        const auto& shading{ graph.GetData<GeomShadingModuleInfo>() };
        const auto& geometry{ graph.GetData<GeometrySceneInfo>() };

        if ( multisampling != Multisampling::eMsaaX1 ) {
            RegisterMultisampleComposite( graph, width, height, multisampling );
            return;
        }

        const auto original{ info.mDiffuse };
        const auto specular{ info.mSpecular };
        const auto ambient{ info.mAmbient };
        const auto metadata{ info.mIdentityDepth };
        const auto scattered{ info.mScattered };
        const auto materials{ geometry.mMaterialBuffer };
        const auto scene{ shading.mColorImage };
        const auto composite{ CreateSubsurfaceTarget( graph, "Subsurface_Composite", width, height ) };
        graph.GetOrCreate<SubsurfaceScatteringInfo>().mComposite = composite;

        const auto pipeline{ CreateFullscreenPipeline( graph, "Subsurface_Composite", "SubsurfaceComposite_Frag.slang" ) };

        auto task{ FGTask::Raster( "Subsurface_Composite", kPassGroup ) };

        for ( const auto handle: { original, scattered, specular, ambient, metadata, scene } ) {
            task.Reads( handle );
        }

        task.Reads( materials )
            .ColorAttachment( composite );

        graph.AddTask( task.Executes( [=]( RasterContext& ctx, Blackboard& ) {
            struct Parameters {
                SPointer mMaterials;
                u32 mOriginal;
                u32 mFiltered;
                u32 mSpecular;
                u32 mAmbient;
                u32 mScene;
                u32 mMetadata;
            } parameters{
                .mMaterials = ctx.GetAddress( materials ),
                .mOriginal = ctx.GetSRV( original ),
                .mFiltered = ctx.GetSRV( scattered ),
                .mSpecular = ctx.GetSRV( specular ),
                .mAmbient = ctx.GetSRV( ambient ),
                .mScene = ctx.GetSRV( scene ),
                .mMetadata = ctx.GetSRV( metadata ),
            };

            ctx.SetParameters( parameters );
            DrawFullscreen( ctx, composite, pipeline, width, height );
        } ) );
    }

    auto SubsurfaceScatteringModule::RegisterMultisampleComposite( FrameGraph& graph, u32 width, u32 height, Multisampling multisampling ) -> void {
        // Re-rasterize geometry to retain sample coverage and per-sample
        // occlusion. A fullscreen replacement would overwrite background
        // samples along silhouettes. No MSAA texture is sampled as Texture2D.
        const auto& info{ graph.GetData<SubsurfaceScatteringInfo>() };
        const auto& shading{ graph.GetData<GeomShadingModuleInfo>() };
        const auto& geometry{ graph.GetData<GeometrySceneInfo>() };

        const auto original{ info.mDiffuse };
        const auto metadata{ info.mIdentityDepth };
        const auto specular{ info.mSpecular };
        const auto ambient{ info.mAmbient };
        const auto scattered{ info.mScattered };
        const auto raster{ shading.mRasterColorImage };
        const auto depth{ shading.mRasterDepthImage };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };

        const GeometryPipelines pipelines{ .mVertex = graph.Create( FGPipelineDescription{}
            .SetName( "Subsurface_Composite_MSAA" )
            .SetPipelineType( PipelineType::eGraphics )
            .SetTopology( PrimitiveTopology::eTriangleList )
            .SetCullMode( CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .SetMultisampling( multisampling )
            .SetDepthFormat( Format::eD32 )
            .AddColorFormat( shading.mLightFormat )
            .PushShader( "SubsurfaceCompositeMSAA_Vert.slang", FGStageType::eVertex )
            .PushShader( "SubsurfaceCompositeMSAA_Frag.slang", FGStageType::ePixel ) ) };

        auto task{ FGTask::Raster( "Subsurface_Composite_MSAA", kPassGroup ) };

        for ( const auto handle: { original, scattered, specular, ambient, metadata } ) {
            task.Reads( handle );
        }

        task.Reads( FGPipelineStage::eVertexShader, camera )
            .Reads( geometry.mMaterialBuffer );

        // Vertex path only: the final stream keeps vertex lists for every class.
        UseGeometryDraws( task, geometry, graph.GetData<GeometryViewInfo>(), GeometryStream::eFinal );

        task.DepthAttachment( depth, FGResourceAccess::eRead )
            .ColorAttachment( raster );

        graph.AddTask( task.Executes( [=]( RasterContext& ctx, Blackboard& blackboard ) {
            const auto& data{ blackboard.Get<GeometrySceneInfo>() };
            const auto& view{ blackboard.Get<GeometryViewInfo>() };

            // Matches base/SubsurfaceCompositeMSAA.slang.
            struct Parameters {
                SPointer mScene;
                SPointer mInstances;
                SPointer mCamera;
                SPointer mMaterials;
                u32 mOriginal;
                u32 mFiltered;
                u32 mSpecular;
                u32 mAmbient;
                u32 mMetadata;
                u32 mSampler;
            } parameters{
                .mCamera = ctx.GetAddress( camera ),
                .mMaterials = ctx.GetAddress( data.mMaterialBuffer ),
                .mOriginal = ctx.GetSRV( original ),
                .mFiltered = ctx.GetSRV( scattered ),
                .mSpecular = ctx.GetSRV( specular ),
                .mAmbient = ctx.GetSRV( ambient ),
                .mMetadata = ctx.GetSRV( metadata ),
                .mSampler = ctx.GetSampler( data.mMaterialSampler ),
            };

            ctx.BeginRender( RenderBeginDescription{}
                .SetRenderArea( Rect{ as<i32>( width ), as<i32>( height ) } )
                .AddRenderTarget( raster, Color{ 0, 0, 0, 0 }, LoadOp::eLoad )
                .AddDepthTarget( depth, LoadOp::eLoad ) );
            ctx.SetViewport( ViewportState{}
                .AddViewportAndScissorRect( Viewport{ as<f32>( width ), as<f32>( height ) } ) );

            // Opaque and mask instances; blended surfaces are not diffused.
            const auto addresses{ GetGeometryAddresses( ctx, data, view, GeometryStream::eFinal ) };

            for ( const auto geometryClass: { GeometryClass::eOpaque, GeometryClass::eMask } ) {
                RecordGeometryClass( ctx, data, view, addresses, GeometryStream::eFinal, geometryClass, pipelines, parameters );
            }
            ctx.EndRender();
        } ) );
    }

    auto SubsurfaceScatteringModule::RegisterStorePass( FrameGraph& graph, RenderResolution resolution, Multisampling multisampling ) -> void {
        if ( multisampling != Multisampling::eMsaaX1 ) {
            return;
        }

        const auto [renderWidth, renderHeight]{ InferDimensions( resolution ) };
        const TextureSlice slice{ .mWidth = as<u32>( renderWidth ), .mHeight = as<u32>( renderHeight ) };
        const auto composite{ graph.GetData<SubsurfaceScatteringInfo>().mComposite };
        const auto scene{ graph.GetData<GeomShadingModuleInfo>().mColorImage };

        // Read and write different images during composition; store only afterwards.
        graph.AddTask( FGTask::Transfer( "Subsurface_Store", kPassGroup )
            .CopySource( composite )
            .CopyDestination( scene )
            .Executes( [=]( TransferContext& ctx, Blackboard& ) {
                ctx.CopyTexture( composite, slice, scene, slice );
            } ) );
    }

}// namespace mikoto::renderer
