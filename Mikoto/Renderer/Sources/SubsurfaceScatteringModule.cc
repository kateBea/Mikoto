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

// Pipeline reference (independent Slang/frame-graph implementation):
// https://github.com/iryoku/separable-sss
// https://bentobaux.github.io/posts/separable-subsurface-scattering-in-unity-6/
// https://github.com/bentoBAUX/Separable-Subsurface-Scattering-in-Unity-6
// https://iryoku.com/separable-sss/downloads/Separable-Subsurface-Scattering.pdf

#include <EASTL/array.h>

#include <Core/Blackboard.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/SubsurfaceScatteringModule.hh>

namespace mikoto::renderer {

    using namespace core;
    using namespace rhi;

    // Every subsurface image lives for one frame: lighting fills it, the two blurs
    // and the composite consume it. All of them alias other per-frame memory.
    static auto CreateSubsurfaceTarget( FrameGraph& graph, cstr name, u32 width, u32 height ) -> FGTextureHandle {
        return graph.CreateTransient( FGTextureDescription{}
            .SetName( name )
            .SetWidth( width )
            .SetHeight( height )
            .SetFormat( Format::eRGBA16_FLOAT )
            .SetUsage( TextureUsageFlagsBits::RenderTarget | TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::CopySource ) );
    }

    // Fullscreen triangle into one RGBA16F target, shared by the blurs and the composite.
    static auto CreateFullscreenPipeline( FrameGraph& graph, cstr name, cstr shader ) -> FGPipelineHandle {
        return graph.Create( FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( PipelineType::eGraphics )
            .SetTopology( PrimitiveTopology::eTriangleList )
            .SetCullMode( CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( Format::eRGBA16_FLOAT )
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

    auto SubsurfaceScatteringModule::RegisterBlurPass( FrameGraph& graph, u32 axis, RenderResolution resolution ) -> void {
        const auto [renderWidth, renderHeight]{ InferDimensions( resolution ) };
        const u32 width{ as<u32>( renderWidth ) };
        const u32 height{ as<u32>( renderHeight ) };

        auto& info{ graph.GetOrCreate<SubsurfaceScatteringInfo>() };
        const auto& geometry{ graph.GetData<GeometrySceneInfo>() };

        const auto name{ axis == 0 ? "Subsurface_Horizontal" : "Subsurface_Vertical" };
        const auto output{ CreateSubsurfaceTarget( graph, name, width, height ) };
        info.mFiltered[axis] = output;

        if ( axis == 0 ) {
            info.mBlurPipeline = CreateFullscreenPipeline( graph, "Subsurface_Blur", "SubsurfaceScattering_Frag.slang" );
        }

        const auto original{ info.mDiffuse };
        const auto metadata{ info.mIdentityDepth };
        const auto input{ axis == 0 ? original : info.mFiltered[0] };
        const auto materials{ geometry.mMaterialBuffer };
        const auto kernels{ geometry.mSubsurfaceBuffer };
        const auto pipeline{ info.mBlurPipeline };

        auto task{ FGTask::Raster( name ) };

        // The original carries the material key even after the RGB-only first blur.
        task.Reads( original );

        if ( input.mHandle != original.mHandle ) {
            task.Reads( input );
        }

        task.Reads( metadata )
            .Reads( materials )
            .Reads( kernels )
            .ColorAttachment( output );

        graph.AddTask( task.Executes( [=]( RasterContext& ctx, Blackboard& ) {
            struct Parameters {
                SPointer mMaterials;
                SPointer mKernels;
                u32 mOriginal;
                u32 mInput;
                u32 mMetadata;
                u32 mAxis;
                u32 mWidth;
                u32 mHeight;
            } parameters{
                .mMaterials = ctx.GetAddress( materials ),
                .mKernels = ctx.GetAddress( kernels ),
                .mOriginal = ctx.GetSRV( original ),
                .mInput = ctx.GetSRV( input ),
                .mMetadata = ctx.GetSRV( metadata ),
                .mAxis = axis,
                .mWidth = width,
                .mHeight = height,
            };

            ctx.SetParameters( parameters );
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
        const auto vertical{ info.mFiltered[1] };
        const auto materials{ geometry.mMaterialBuffer };
        const auto scene{ shading.mColorImage };
        const auto composite{ CreateSubsurfaceTarget( graph, "Subsurface_Composite", width, height ) };
        graph.GetOrCreate<SubsurfaceScatteringInfo>().mComposite = composite;

        const auto pipeline{ CreateFullscreenPipeline( graph, "Subsurface_Composite", "SubsurfaceComposite_Frag.slang" ) };

        auto task{ FGTask::Raster( "Subsurface_Composite" ) };

        for ( const auto handle: { original, vertical, specular, ambient, scene } ) {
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
                u32 mPadding{};
            } parameters{
                .mMaterials = ctx.GetAddress( materials ),
                .mOriginal = ctx.GetSRV( original ),
                .mFiltered = ctx.GetSRV( vertical ),
                .mSpecular = ctx.GetSRV( specular ),
                .mAmbient = ctx.GetSRV( ambient ),
                .mScene = ctx.GetSRV( scene ),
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
        const auto vertical{ info.mFiltered[1] };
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
            .AddColorFormat( Format::eRGBA16_FLOAT )
            .PushShader( "SubsurfaceCompositeMSAA_Vert.slang", FGStageType::eVertex )
            .PushShader( "SubsurfaceCompositeMSAA_Frag.slang", FGStageType::ePixel ) ) };

        auto task{ FGTask::Raster( "Subsurface_Composite_MSAA" ) };

        for ( const auto handle: { original, vertical, specular, ambient, metadata } ) {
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
                .mFiltered = ctx.GetSRV( vertical ),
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
        graph.AddTask( FGTask::Transfer( "Subsurface_Store" )
            .CopySource( composite )
            .CopyDestination( scene )
            .Executes( [=]( TransferContext& ctx, Blackboard& ) {
                ctx.CopyTexture( composite, slice, scene, slice );
            } ) );
    }

}// namespace mikoto::renderer
