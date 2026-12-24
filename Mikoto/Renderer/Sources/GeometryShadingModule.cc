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

#include <cstring>

#include <EASTL/array.h>
#include <EASTL/bit.h>
#include <EASTL/fixed_hash_map.h>
#include <EASTL/utility.h>

#include <glm/glm.hpp>

#include <Core/Blackboard.hh>
#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Logging/Logger.hh>

#include <Math/Math.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/DecalModule.hh>
#include <Renderer/ForwardRenderer/Passes/DepthOfFieldModule.hh>
#include <Renderer/ForwardRenderer/Passes/ReflectionProbeModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/HairModule.hh>
#include <Renderer/ForwardRenderer/Passes/OpenPbrTablesModule.hh>
#include <Renderer/ForwardRenderer/Passes/IndirectLightingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PostProcessModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>
#include <Renderer/ForwardRenderer/Passes/SubsurfaceScatteringModule.hh>
#include <Renderer/ForwardRenderer/Passes/TransparencyModule.hh>
#include <Renderer/ForwardRenderer/Passes/VolumeModule.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    using namespace mikoto::scene;

    GeometryShadingModule::GeometryShadingModule( renderer::rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    // The view's screen-space AO, when a method published one. Path tracing and AO turned off
    // publish none; shading then reads no texture.
    struct ScreenSpaceOcclusion {
        FGTextureHandle mTarget{};
        bool mBentNormals{};
    };

    MKT_NODISCARD static auto FindScreenSpaceOcclusion( const PostProcessModuleInfo *info ) -> ScreenSpaceOcclusion {
        return info ? ScreenSpaceOcclusion{ info->mScreenSpaceAoTarget, info->mScreenSpaceAoHasBentNormals } : ScreenSpaceOcclusion{};
    }

    auto GeometryShadingModule::SetEnvironmentAllocated( bool allocated, core::u32 skyboxSize ) -> void {
        mSkyboxDimensions = allocated ? skyboxSize : 1u;
        mPrefilterDimensions = allocated ? eastl::min( kPrefilterSize, skyboxSize ) : 1u;

        // std::bit_width(n) returns how many bits are needed to
        // represent a positive integer each mip level halves the
        // dimension, and halving an integer is equivalent to
        // shifting its bits right once.
        mSkyboxMipLevels = eastl::bit_width( mSkyboxDimensions );
        mPrefilterMipLevels = eastl::bit_width( mPrefilterDimensions );
    }

    auto GeometryShadingModule::SetScene( const scene::World *scene ) -> void {
        MKT_BEGIN_PROFILER();
        mScene = scene;
    }

    auto GeometryShadingModule::SetCamera( const scene::Camera *camera ) -> void {
        MKT_BEGIN_PROFILER();
        mCamera = camera;
    }

    auto GeometryShadingModule::SetMultisampling( rhi::Multisampling samples ) -> void {
        mMultisampling = samples;
    }

    auto GeometryShadingModule::SetMergeWireframeToFinalOutput( bool merge ) -> void {
        MKT_BEGIN_PROFILER();
        mMergeWireframeToFinalImage = merge;
    }

    auto GeometryShadingModule::SetClearColor( const renderer::rhi::Color &color ) -> void {
        MKT_BEGIN_PROFILER();
        mClearColor = color;
    }

    auto GeometryShadingModule::SetResolution( renderer::rhi::RenderResolution resolution ) -> void {
        MKT_BEGIN_PROFILER();
        mResolution = resolution;
    }

    auto GeometryShadingModule::SetSkyboxMaterial( material::MaterialHandle material ) -> void {
        MKT_BEGIN_PROFILER();
        mSkyboxMaterial = material;
    }

    auto GeometryShadingModule::SetRenderBackground( SceneBackgroundType bg ) -> void {
        MKT_BEGIN_PROFILER();
        mBackgroundType = bg;
    }

    auto GeometryShadingModule::SetEnvironmentLightingEnabled( bool enabled ) -> void {
        MKT_BEGIN_PROFILER();
        mEnvironmentLightingEnabled = enabled;
    }

    auto GeometryShadingModule::SetAtmosphereEnabled( bool enabled ) -> void {
        mAtmosphereEnabled = enabled;
    }

    auto GeometryShadingModule::SetEnableSsao( bool enable ) -> void {
        MKT_BEGIN_PROFILER();
        mEnableSsao = enable;
    }

    auto GeometryShadingModule::IsSsaoEnabled() const -> bool {
        return mEnableSsao;
    }

    auto GeometryShadingModule::SetSsaoIntensity( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();
        mSsaoIntensity = value;
    }

    auto GeometryShadingModule::GetSsaoIntensity() const -> core::f32 {
        return mSsaoIntensity;
    }

    auto GeometryShadingModule::RegisterIrradiance( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        GeomShadingModuleInfo &info{ graph.GetOrCreate<GeomShadingModuleInfo>() };

        auto colorImage{ FGTextureDescription{}
            .SetName( "Irradiance_CubeRT" )
            .SetWidth( core::as<core::i32>( kIrradianceDimensions ) )
            .SetHeight( core::as<core::i32>( kIrradianceDimensions ) )
            .SetMipCount( core::as<core::i32>( kIrradianceMipLevels ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTextureCube )
            .SetMultisampling( renderer::rhi::Multisampling::eMsaaX1 )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | renderer::rhi::TextureUsageFlagsBits::ShaderResource )
            .SetFormat( renderer::rhi::Format::eRGBA32_FLOAT ) };// For HDR values
        info.mIrradianceCubeRT = graph.Create( colorImage );

        auto pipelineBuilder{ FGPipelineDescription{}
            .SetName( "Irradiance_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .AddColorFormat( renderer::rhi::Format::eRGBA32_FLOAT )
            .PushShader( "Irradiance_Vert.slang", FGStageType::eVertex )
            .PushShader( "Irradiance_Frag.slang", FGStageType::ePixel ) };
        info.mIrradiancePipeline = graph.Create( pipelineBuilder );

        {
            auto &data{ graph.GetOrCreate<GeomShadingModuleInfo>() };

            graph.AddTask( FGTask::Raster( "IrradiancePass" )
                .ColorAttachment( data.mIrradianceCubeRT )
                .Reads( data.mSkyboxCubeRT )
                .Reads( data.mAtmosphereCube )
                .Reads( FGPipelineStage::eVertexShader, data.mBoxVertexBuffer )
                .Reads( FGPipelineStage::eVertexShader, data.mBoxIndexBuffer )
                .Executes( [this]( RasterContext &ctx, core::Blackboard &blackboard ) {
                    const auto &data{ blackboard.Get<GeomShadingModuleInfo>() };

                    struct DrawParams {
                        core::float4x4 mMvp{};
                        core::f32 mDeltaPhi{};
                        core::f32 mDeltaTheta{};

                        core::u32 mSkyboxCubeID{};
                        core::u32 mBasicSamplerID{};

                        core::u32 mVertexBufferID{};
                        core::u32 mIndexBufferID{};
                    } params{
                        .mSkyboxCubeID = ctx.GetSRV( mAtmosphereEnabled ? data.mAtmosphereCube : data.mSkyboxCubeRT ),
                        .mBasicSamplerID = ctx.GetSampler( data.mSkyboxCubeSampler ),

                        .mVertexBufferID = ctx.GetSRV( data.mBoxVertexBuffer ),
                        .mIndexBufferID = ctx.GetSRV( data.mBoxIndexBuffer )
                    };

                    for ( core::u32 mipLevel{}; mipLevel < kIrradianceMipLevels; mipLevel++ ) {
                        for ( core::u32 face{}; face < rhi::kMaxCubeFaces; ++face ) {
                            core::f32 width{ core::as<core::f32>( kIrradianceDimensions * glm::pow( 0.5f, core::as<core::f32>( mipLevel ) ) ) };
                            core::f32 heigh{ core::as<core::f32>( kIrradianceDimensions * glm::pow( 0.5f, core::as<core::f32>( mipLevel ) ) ) };

                            params.mDeltaTheta = 0.5f * math::constants::kPi / ( mAtmosphereEnabled ? 16.0f : 64.0f );
                            params.mDeltaPhi = 2.0f * math::constants::kPi / ( mAtmosphereEnabled ? 32.0f : 180.0f );
                            params.mMvp = glm::perspective( core::as<core::f32>( math::constants::kPi / 2.0 ),
                                              1.0f, 0.1f, 512.0f ) *
                                          kMatrices[face];

                            ctx.SetParameters( params );

                            auto graphicsState{ RenderBeginDescription{}
                                .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( heigh ) } )
                                .AddRenderTarget( data.mIrradianceCubeRT, renderer::rhi::kColorCyan, renderer::rhi::LoadOp::eClear, face, mipLevel ) };
                            ctx.BeginRender( graphicsState );

                            ctx.SetViewport( renderer::rhi::ViewportState{}
                                    .AddViewportAndScissorRect( renderer::rhi::Viewport( width, heigh ) ) );

                            ctx.Bind( data.mIrradiancePipeline );
                            ctx.Draw( data.mBoxIndicesCount );

                            ctx.EndRender();
                        }
                    }
                } ) );
        }
    }

    auto GeometryShadingModule::RegisterSkyboxGeometryUpload( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();
        auto &info{ graph.GetOrCreate<GeomShadingModuleInfo>() };

        mBoxModel = asset::AssetRegistryService::Get()->LoadNow<asset::Model>( "Resources/Shapes/box/Box.gltf" ).Get();

        info.mBoxVerticesCount = mBoxModel->GetMeshNode( 0 ).GetVertexBuffer()->GetSizeBytes() / MKT_SIZEOF( asset::VertexDescription_Std430Alignment );
        info.mBoxIndicesCount = mBoxModel->GetMeshNode( 0 ).GetIndexBuffer()->GetSizeBytes() / MKT_SIZEOF( core::u32 );

        auto vertexDesc{ FGBufferDescription{}
            .SetName( "GeometryShadingBox_Vertices" )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured | renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetElementsSize( info.mBoxVerticesCount, MKT_SIZEOF( asset::VertexDescription_Std430Alignment ) )
            .SetHeapType( renderer::rhi::HeapType::eDeviceLocal ) };
        info.mBoxVertexBuffer = graph.Create( vertexDesc );

        auto indexDesc{ FGBufferDescription{}
            .SetName( "GeometryShadingBox_Indices" )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured | renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetElementsSize( info.mBoxIndicesCount, MKT_SIZEOF( core::u32 ) )
            .SetHeapType( renderer::rhi::HeapType::eDeviceLocal ) };
        info.mBoxIndexBuffer = graph.Create( indexDesc );

        // Declare both sides of the copy so externally uploaded model buffers
        // participate in the graph's transfer dependencies too.
        const auto vertices{ graph.ImportBuffer( mBoxModel->GetMeshNode( 0 ).GetVertexBuffer() ) };
        const auto indices{ graph.ImportBuffer( mBoxModel->GetMeshNode( 0 ).GetIndexBuffer() ) };
        {
            auto &data{ graph.GetOrCreate<GeomShadingModuleInfo>() };

            graph.AddTask( FGTask::Transfer( "GeometryShadingBox_Upload" )
                .CopySource( vertices )
                .CopySource( indices )
                .CopyDestination( data.mBoxVertexBuffer )
                .CopyDestination( data.mBoxIndexBuffer )
                .Executes( [vertices, indices]( TransferContext &ctx, core::Blackboard &blackboard ) {
                    const auto &data{ blackboard.Get<GeomShadingModuleInfo>() };

                    ctx.CopyBuffer( vertices, data.mBoxVertexBuffer );
                    ctx.CopyBuffer( indices, data.mBoxIndexBuffer );
                } ) );
        }

        graph.SetExecutionPolicy( "GeometryShadingBox_Upload", FGExecutionPolicy::eOnce );
    }

    auto GeometryShadingModule::RegisterPrefilter( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        auto &info{ graph.GetOrCreate<GeomShadingModuleInfo>() };

        auto iblSampler{ FGSamplerDescription{}
            .SetName( "IBLCubeSampler_Sampler01" )
            .SetMipLevels( core::as<core::f32>( glm::max( mSkyboxMipLevels, mPrefilterMipLevels ) - 1 ) )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( renderer::rhi::SamplerWrapMode::eClampToEdge )
            .SetBorderColor( renderer::rhi::kColorBlack ) };
        info.mSkyboxCubeSampler = graph.Create( iblSampler );

        auto colorImage{ FGTextureDescription{}
            .SetName( "Prefilter_CubeRT" )
            .SetWidth( core::as<core::i32>( mPrefilterDimensions ) )
            .SetHeight( core::as<core::i32>( mPrefilterDimensions ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTextureCube )
            .SetMultisampling( renderer::rhi::Multisampling::eMsaaX1 )
            .SetMipCount( mPrefilterMipLevels )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | renderer::rhi::TextureUsageFlagsBits::ShaderResource )
            .SetFormat( renderer::rhi::Format::eRGBA16_FLOAT ) };// For HDR values
        info.mPrefilterCubeRT = graph.Create( colorImage );

        // A smooth, disk-free atmosphere does not need the panorama's 1024
        // resolution or 1024 samples. Keep a smaller complete mip chain for
        // interactive sun edits without changing imported-environment quality.
        colorImage
            .SetName( "Atmosphere_PrefilterCube" )
            .SetWidth( 128 )
            .SetHeight( 128 )
            .SetMipCount( 8 );
        info.mAtmospherePrefilter = graph.Create( colorImage );

        auto pipelineBuilder{ FGPipelineDescription{}
            .SetName( "Prefilter_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .AddColorFormat( renderer::rhi::Format::eRGBA16_FLOAT )
            .PushShader( "Prefilter_Vert.slang", FGStageType::eVertex )
            .PushShader( "Prefilter_Frag.slang", FGStageType::ePixel ) };
        info.mPrefilterPipeline = graph.Create( pipelineBuilder );

        {
            auto &info{ graph.GetOrCreate<GeomShadingModuleInfo>() };

            graph.AddTask( FGTask::Raster( "PrefilterPass" )
                .ColorAttachment( info.mPrefilterCubeRT )
                .ColorAttachment( info.mAtmospherePrefilter )
                .Reads( info.mSkyboxCubeRT )
                .Reads( info.mAtmosphereCube )
                .Reads( FGPipelineStage::eVertexShader, info.mBoxVertexBuffer )
                .Reads( FGPipelineStage::eVertexShader, info.mBoxIndexBuffer )
                .Executes( [this]( RasterContext &ctx, core::Blackboard &blackboard ) {
                    const auto &data{ blackboard.Get<GeomShadingModuleInfo>() };

                    struct DrawParams {
                        core::float4x4 mMvp{};
                        core::f32 mRoughness{};
                        core::u32 mNumSamples{};

                        core::u32 mSkyboxCubeID{};
                        core::u32 mBasicSamplerID{};

                        core::u32 mVertexBufferID{};
                        core::u32 mIndexBufferID{};
                    } params{
                        .mNumSamples = mAtmosphereEnabled ? 64u : 1024u,
                        .mSkyboxCubeID = ctx.GetSRV( mAtmosphereEnabled ? data.mAtmosphereCube : data.mSkyboxCubeRT ),
                        .mBasicSamplerID = ctx.GetSampler( data.mSkyboxCubeSampler ),

                        .mVertexBufferID = ctx.GetSRV( data.mBoxVertexBuffer ),
                        .mIndexBufferID = ctx.GetSRV( data.mBoxIndexBuffer )
                    };

                    const core::u32 mipCount{ mAtmosphereEnabled ? 8u : mPrefilterMipLevels };
                    const core::u32 dimension{ mAtmosphereEnabled ? 128u : mPrefilterDimensions };

                    for ( core::u32 mipLevel{}; mipLevel < mipCount; mipLevel++ ) {
                        params.mRoughness = core::as<core::f32>( mipLevel ) / core::as<core::f32>( eastl::max( 1u, mipCount - 1 ) );

                        for ( core::u32 face{}; face < rhi::kMaxCubeFaces; ++face ) {
                            core::f32 width{ core::as<core::f32>( dimension * glm::pow( 0.5f, core::as<core::f32>( mipLevel ) ) ) };
                            core::f32 heigh{ core::as<core::f32>( dimension * glm::pow( 0.5f, core::as<core::f32>( mipLevel ) ) ) };

                            params.mMvp = glm::perspective( core::as<core::f32>( math::constants::kPi / 2.0 ), 1.0f, 0.1f, 512.0f ) * kMatrices[face];

                            ctx.SetParameters( params );

                            auto graphicsState{ RenderBeginDescription{}
                                .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( heigh ) } )
                                .AddRenderTarget( mAtmosphereEnabled ? data.mAtmospherePrefilter : data.mPrefilterCubeRT, renderer::rhi::kColorCyan, renderer::rhi::LoadOp::eClear, face, mipLevel ) };
                            ctx.BeginRender( graphicsState );

                            ctx.SetViewport( renderer::rhi::ViewportState{}
                                    .AddViewportAndScissorRect( renderer::rhi::Viewport( width, heigh ) ) );

                            ctx.Bind( data.mPrefilterPipeline );
                            ctx.Draw( data.mBoxIndicesCount );

                            ctx.EndRender();
                        }
                    }
                } ) );
        }
    }

    auto GeometryShadingModule::RegisterBrdfLut( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        GeomShadingModuleInfo &info{ graph.GetOrCreate<GeomShadingModuleInfo>() };

        auto colorImage{ FGTextureDescription{}
            .SetName( "BRDFLut_ColorImage01" )
            .SetWidth( core::as<core::i32>( 512 ) )
            .SetHeight( core::as<core::i32>( 512 ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetMultisampling( renderer::rhi::Multisampling::eMsaaX1 )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | renderer::rhi::TextureUsageFlagsBits::ShaderResource )
            .SetFormat( renderer::rhi::Format::eRG16_FLOAT ) };
        info.mBrdfColorTarget = graph.Create( colorImage );

        auto pipelineBuilder{ FGPipelineDescription{}
            .SetName( "BRDFLut_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( renderer::rhi::Format::eRG16_FLOAT )
            .PushShader( "BRDFLut_Vert.slang", FGStageType::eVertex )
            .PushShader( "BRDFLut_Frag.slang", FGStageType::ePixel ) };
        info.mBrdfPipeline = graph.Create( pipelineBuilder );

        {
            auto &info{ graph.GetOrCreate<GeomShadingModuleInfo>() };

            graph.AddTask( FGTask::Raster( "BRDFLut" )
                .ColorAttachment( info.mBrdfColorTarget )
                .Executes( []( RasterContext &ctx, core::Blackboard &b ) -> void {
                    const auto &info{ b.Get<GeomShadingModuleInfo>() };
                    auto graphicsState{ RenderBeginDescription{}
                        .SetRenderArea( renderer::rhi::Rect{ 512, 512 } )
                        .AddRenderTarget( info.mBrdfColorTarget, renderer::rhi::kColorCyan, renderer::rhi::LoadOp::eClear ) };
                    ctx.BeginRender( graphicsState );

                    ctx.SetViewport( renderer::rhi::ViewportState{}
                            .AddViewportAndScissorRect( renderer::rhi::Viewport( 512, 512 ) ) );

                    ctx.Bind( info.mBrdfPipeline );
                    ctx.Draw( 3 );

                    ctx.EndRender();
                } ) );
        }
    }

    auto GeometryShadingModule::SetExposure( float value ) -> void {
        MKT_BEGIN_PROFILER();
        mExposure = value;
    }

    auto GeometryShadingModule::SetAmbientScale( core::f32 ambient ) -> void {
        MKT_BEGIN_PROFILER();
        mAbientScale = ambient;
    }

    auto GeometryShadingModule::SetGamma( float value ) -> void {
        MKT_BEGIN_PROFILER();
        mGamma = value;
    }

    auto GeometryShadingModule::SetSkyboxBlur( core::f32 blur ) -> void {
        MKT_BEGIN_PROFILER();
        mSkyboxBlur = blur;
    }

    auto GeometryShadingModule::RegisterSkyboxProjection( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();
        auto &info{ graph.GetOrCreate<GeomShadingModuleInfo>() };

        auto samplerDesc{ FGSamplerDescription{}
            .SetName( "SkyboxProjection_Sampler01" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( renderer::rhi::SamplerWrapMode::eRepeat )
            .SetBorderColor( renderer::rhi::kColorWhite ) };
        info.mDefaultSampler = graph.Create( samplerDesc );

        auto skyboxCube{ FGTextureDescription{}
            .SetName( "SkyboxProjection_CubeRT" )
            .SetWidth( mSkyboxDimensions )
            .SetHeight( mSkyboxDimensions )
            .SetMipCount( mSkyboxMipLevels )
            .SetDimensions( renderer::rhi::TextureDimension::eTextureCube )
            .SetMultisampling( renderer::rhi::Multisampling::eMsaaX1 )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | renderer::rhi::TextureUsageFlagsBits::ShaderResource | renderer::rhi::TextureUsageFlagsBits::CopyDest )
            .SetFormat( renderer::rhi::Format::eRGBA32_FLOAT ) };// For HDR values
        info.mSkyboxCubeRT = graph.Create( skyboxCube );
        info.mAtmosphereCube = graph.GetOrCreate<AtmosphereModuleInfo>().mEnvironmentCube;

        info.mSkyboxGraph = graph.Create( FGBufferDescription{}
            .SetName( "Skybox_MaterialGraph" )
            .SetSizeBytes( sizeof( material::MaterialGraphBinding ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );
        graph.AddTask( FGTask::Transfer( "Skybox_MaterialGraphUpload" )
            .CopyDestination( graph.GetData<GeomShadingModuleInfo>().mSkyboxGraph )
            .Executes( [this, &graph]( TransferContext& context, core::Blackboard& blackboard ) {
                const auto buffer{ blackboard.Get<GeomShadingModuleInfo>().mSkyboxGraph };
                mSkyboxGraphPayload.Begin();
                material::MaterialGraphBinding binding{};
                if ( mSkyboxMaterial ) {
                    binding = mSkyboxGraphPayload.Append( context, mSkyboxMaterial->GetGraph()->GetProgram() );
                }
                const auto address{ mSkyboxGraphPayload.Prepare( context, buffer, sizeof( binding ) ) };
                if ( binding.mProgram != 0 ) {
                    binding.mProgram += address - 1;
                }
                // Texture residency can change without an authored edit. Rebuild
                // the source and derived environment together when bindings change.
                if ( std::memcmp( &binding, &mSkyboxGraphBinding, sizeof( binding ) ) != 0 || mSkyboxGraphPayload.HasChanges() ) {
                    mSkyboxGraphBinding = binding;
                    if ( mSkyboxMaterial && !mAtmosphereEnabled ) {
                        SetSkyboxPassesEnabled( graph, true );
                        graph.EnablePass( "PrefilterPass" );
                        graph.EnablePass( "IrradiancePass" );
                    }
                }
                context.Upload( buffer, 0, &binding, sizeof( binding ) );
                mSkyboxGraphPayload.Upload( context, buffer, sizeof( binding ) );
            } ) );

        info.mSkyboxProjectionPipeline_FlatImage = graph.Create( FGPipelineDescription{}
            .SetName( "SkyboxProjection_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .AddColorFormat( renderer::rhi::Format::eRGBA32_FLOAT )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .PushShader( "SkyboxProjection_Vert.slang", FGStageType::eVertex )
            .PushShader( "SkyboxProjection_Frag.slang", FGStageType::ePixel ) );

        {
            auto &data{ graph.GetOrCreate<GeomShadingModuleInfo>() };

            graph.AddTask( FGTask::Raster( "SkyboxProjection" )
                .Reads( data.mSkyboxGraph )
                .ColorAttachment( data.mSkyboxCubeRT )
                .Reads( FGPipelineStage::eVertexShader, data.mBoxVertexBuffer )
                .Reads( FGPipelineStage::eVertexShader, data.mBoxIndexBuffer )
                .Executes( [this]( RasterContext &ctx, core::Blackboard &blackboard ) {
                    if ( mSkyboxMaterial.IsEmpty() ) {
                        return;
                    }

                    auto *material{ core::checked_cast<material::SkyboxMaterial *>( mSkyboxMaterial.GetPtr() ) };

                    if ( !material->IsType( material::SkyboxType::eEquirectangular ) || material->GetEquirectangular().IsEmpty() ) {
                        return;
                    }

                    const auto &data{ blackboard.Get<GeomShadingModuleInfo>() };
                    const auto panorama{ ctx.GetExternalSRV( material->GetEquirectangular() ) };
                    struct DrawParams {
                        core::float4x4 mMvp{};
                        core::u32 mBasicSamplerID{};
                        core::u32 mEquirectangularID{};
                        core::u32 mVertexBufferID{};
                        core::u32 mIndexBufferID{};
                        core::u64 mGraph{};
                    } params{
                        .mBasicSamplerID = ctx.GetSampler( data.mDefaultSampler ),
                        .mEquirectangularID = panorama,
                        .mVertexBufferID = ctx.GetSRV( data.mBoxVertexBuffer ),
                        .mIndexBufferID = ctx.GetSRV( data.mBoxIndexBuffer ),
                        .mGraph = ctx.GetAddress( data.mSkyboxGraph )
                    };

                    for ( core::u32 face{}; face < rhi::kMaxCubeFaces; ++face ) {
                        params.mMvp = glm::perspective( core::as<core::f32>( math::constants::kPi / 2.0 ), 1.0f, 0.1f, 512.0f ) * kMatrices[face];
                        ctx.SetParameters( params );
                        ctx.BeginRender( RenderBeginDescription{}
                            .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( mSkyboxDimensions ), core::as<core::i32>( mSkyboxDimensions ) } )
                            .AddRenderTarget( data.mSkyboxCubeRT, renderer::rhi::kColorBlack, renderer::rhi::LoadOp::eClear, face, 0 ) );

                        ctx.SetViewport( renderer::rhi::ViewportState{}
                                .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<core::f32>( mSkyboxDimensions ),
                                    core::as<core::f32>( mSkyboxDimensions ) ) ) );

                        ctx.Bind( data.mSkyboxProjectionPipeline_FlatImage );
                        ctx.Draw( data.mBoxIndicesCount );
                        ctx.EndRender();
                    }
                } ) );
        }

        info.mSkyboxProjectionPipeline_Graphics = graph.Create( FGPipelineDescription{}
            .SetName( "SkyboxProjectionGraphics_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .AddColorFormat( renderer::rhi::Format::eRGBA32_FLOAT )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .PushShader( "SkyboxProjectionGraphics_Vert.slang", FGStageType::eVertex )
            .PushShader( "SkyboxProjectionGraphics_Frag.slang", FGStageType::ePixel ) );

        {
            auto &data{ graph.GetOrCreate<GeomShadingModuleInfo>() };

            graph.AddTask( FGTask::Raster( "SkyboxProjection_Graphics" )
                .Reads( data.mSkyboxGraph )
                .ColorAttachment( data.mSkyboxCubeRT )
                .Executes( [this]( RasterContext &ctx, core::Blackboard &blackboard ) {
                    if ( mSkyboxMaterial.IsEmpty() ) {
                        return;
                    }

                    auto *material{ core::checked_cast<material::SkyboxMaterial *>( mSkyboxMaterial.GetPtr() ) };

                    if ( !material->IsType( material::SkyboxType::eCubeFaces ) ) {
                        return;
                    }

                    // Cubemap array order is +X, -X, +Y, -Y, +Z, -Z. Face images
                    // use top-left UVs; Front is -Z in Mikoto's camera convention.
                    constexpr material::SkyboxFace faces[]{
                        material::SkyboxFace::eRight,
                        material::SkyboxFace::eLeft,
                        material::SkyboxFace::eTop,
                        material::SkyboxFace::eBottom,
                        material::SkyboxFace::eBack,
                        material::SkyboxFace::eFront
                    };

                    eastl::array<core::u32, rhi::kMaxCubeFaces> inputs{};
                    const auto &textures{ material->GetFaceTextures() };
                    // Validate every named face before writing any output. Do not
                    // retain handles from a previous material or insert missing keys.
                    for ( core::u32 face{}; face < rhi::kMaxCubeFaces; ++face ) {
                        const auto found{ textures.find( faces[face] ) };
                        const auto resource{ found == textures.end() ? core::Ref<asset::Texture>{} : found->second.GetIfReady() };

                        if ( !resource ) {
                            MKT_CORE_LOGGER_WARN( "Skybox requires all six named faces" );
                            return;
                        }

                        inputs[face] = ctx.GetExternalSRV( resource->GetResource() );
                    }

                    const auto &data{ blackboard.Get<GeomShadingModuleInfo>() };

                    for ( core::u32 face{}; face < rhi::kMaxCubeFaces; ++face ) {
                        struct DrawParams {
                            core::u32 mSamplerID{};
                            core::u32 mTextureID{};
                            core::u32 mDimension{};
                            core::u32 mFace{};
                            core::u64 mGraph{};
                        } params{
                            .mSamplerID = ctx.GetSampler( data.mSkyboxCubeSampler ),
                            .mTextureID = inputs[face],
                            .mDimension = mSkyboxDimensions,
                            .mFace = face,
                            .mGraph = ctx.GetAddress( data.mSkyboxGraph )
                        };

                        ctx.SetParameters( params );
                        ctx.BeginRender( RenderBeginDescription{}
                            .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( mSkyboxDimensions ), core::as<core::i32>( mSkyboxDimensions ) } )
                            .AddRenderTarget( data.mSkyboxCubeRT, renderer::rhi::kColorBlack, renderer::rhi::LoadOp::eClear, face, 0 ) );

                        ctx.SetViewport( renderer::rhi::ViewportState{}
                                .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<core::f32>( mSkyboxDimensions ),
                                    core::as<core::f32>( mSkyboxDimensions ) ) ) );

                        ctx.Bind( data.mSkyboxProjectionPipeline_Graphics );
                        ctx.Draw( 3 );
                        ctx.EndRender();
                    }
                } ) );
        }
    }


    auto GeometryShadingModule::SetSkyboxPassesEnabled( FrameGraph &graph, bool enabled ) -> void {
        MKT_BEGIN_PROFILER();
        // Atmosphere mode requests this every frame. Do not recull the graph
        // for an already-disabled group; enabling always wakes cached passes.
        if ( !enabled && mSkyboxPassesDisabled ) {
            return;
        }

        mSkyboxPassesDisabled = !enabled;
        auto setEnabled{ [&]( eastl::string_view name ) {
            if ( enabled ) {
                graph.EnablePass( name );
            }
            else {
                graph.DisablePass( name );
            }
        } };
        setEnabled( "SkyboxProjection" );
        setEnabled( "SkyboxProjection_Graphics" );

        for ( core::u32 mip{ 1 }; mip < mSkyboxMipLevels; ++mip ) {
            setEnabled( string::Format( "SkyboxMipmaps_Mip{}_Render", mip ) );
            setEnabled( string::Format( "SkyboxMipmaps_Mip{}_Copy", mip ) );
        }
    }


    auto GeometryShadingModule::RegisterSkyboxMipmaps( FrameGraph &graph ) -> void {
        // Projection writes only the base level of the source cubemap. GGX
        // prefiltering chooses a source LOD from each importance sample's PDF and
        // solid-angle footprint; it needs averaged radiance at those source levels.
        //
        // Without this chain, a few samples can hit tiny, very bright HDR texels
        // without averaging their larger footprints. This can bake yellow/white
        // dots ("fireflies") into the prefiltered map and therefore its reflections.
        // Allocating mip levels alone does not populate them.
        //
        // These are ordinary SOURCE mips. RegisterPrefilter separately generates
        // the roughness-dependent OUTPUT mips; generating those does not replace
        // this step. Register after projection and before prefiltering/skybox reads.
        //
        // OpenGL can generate this source chain with glGenerateMipmap after the
        // base faces are populated; the driver manages the internal mip ordering.
        // https://learnopengl.com/PBR/IBL/Specular-IBL
        // Vulkan has no single equivalent call, but formats supporting filtered
        // blits can use vkCmdBlitImage2 directly between successive image mips,
        // with barriers between levels. This would remove scratch and copy passes,
        // but requires mip-level graph tracking to manage those transitions.
        // https://docs.vulkan.org/tutorial/latest/09_Generating_Mipmaps.html
        // The 22-pass count below comes from this implementation, not an API limit.
        //
        // Each mip has one render pass covering all six scratch faces, followed by
        // one copy pass publishing those faces to the source cube. Whole-texture
        // tracking requires separate source and destination textures; UseResource
        // handles the render/copy transitions between passes. The next mip samples
        // only after all six faces are copied. A 2048 cube therefore uses 22 passes
        // for its 11 generated mips, rather than 132 passes split by face.
        // The passes sleep after execution and wake when the environment changes.

        MKT_BEGIN_PROFILER();

        const auto cube{ graph.GetOrCreate<GeomShadingModuleInfo>().mSkyboxCubeRT };
        // Keep all six downsampled faces until the copy pass. Reuse a half-size,
        // single-level scratch cube; smaller mips use its upper-left region.
        // The scratch only lives while mips are rebuilt, so it aliases other memory.
        const auto scratch{ graph.CreateTransient( FGTextureDescription{}
            .SetName( "SkyboxMip_Scratch" )
            .SetWidth( eastl::max( 1u, mSkyboxDimensions / 2 ) )
            .SetHeight( eastl::max( 1u, mSkyboxDimensions / 2 ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTextureCube )
            .SetFormat( renderer::rhi::Format::eRGBA32_FLOAT )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | renderer::rhi::TextureUsageFlagsBits::CopySource ) ) };

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "SkyboxMip_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .AddColorFormat( renderer::rhi::Format::eRGBA32_FLOAT )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .PushShader( "SkyboxProjectionGraphics_Vert.slang", FGStageType::eVertex )
            .PushShader( "SkyboxMip_Frag.slang", FGStageType::ePixel ) ) };

        mSkyboxPassesDisabled = false;

        // Batch face operations inside each pass while keeping mip dependencies
        // and resource transitions visible to the graph.
        for ( core::u32 mip{ 1 }; mip < mSkyboxMipLevels; ++mip ) {
            const core::u32 dimension{ glm::max( 1u, mSkyboxDimensions >> mip ) };

            const auto renderName{ string::Format( "SkyboxMipmaps_Mip{}_Render", mip ) };
            graph.AddTask( FGTask::Raster( renderName )
                .Reads( cube )
                .ColorAttachment( scratch )
                .Executes( [this, cube, scratch, pipeline, mip, dimension]( RasterContext &ctx, core::Blackboard &blackboard ) {
                    if ( mSkyboxMaterial.IsEmpty() || mAtmosphereEnabled ) {
                        return;
                    }

                    const auto &data{ blackboard.Get<GeomShadingModuleInfo>() };
                    struct DrawParams {
                        core::u32 mCubeID{};
                        core::u32 mSamplerID{};
                        core::u32 mSourceMip{};
                        core::u32 mFace{};
                        core::u32 mSourceDimension{};
                        core::u32 mDestinationDimension{};
                    } params{
                        .mCubeID = ctx.GetSRV( cube ),
                        .mSamplerID = ctx.GetSampler( data.mSkyboxCubeSampler ),
                        .mSourceMip = mip - 1,
                        .mSourceDimension = glm::max( 1u, mSkyboxDimensions >> ( mip - 1 ) ),
                        .mDestinationDimension = dimension
                    };

                    for ( core::u32 face{}; face < rhi::kMaxCubeFaces; ++face ) {
                        params.mFace = face;
                        ctx.SetParameters( params );
                        ctx.BeginRender( RenderBeginDescription{}
                            .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( dimension ), core::as<core::i32>( dimension ) } )
                            .AddRenderTarget( scratch, renderer::rhi::kColorBlack, renderer::rhi::LoadOp::eClear, face ) );

                        ctx.SetViewport( renderer::rhi::ViewportState{}
                                .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<core::f32>( dimension ),
                                    core::as<core::f32>( dimension ) ) ) );
                        ctx.Bind( pipeline );
                        ctx.Draw( 3 );
                        ctx.EndRender();
                    }
                } ) );

            graph.SetExecutionPolicy( renderName, FGExecutionPolicy::eOnWake );

            const auto copyName{ string::Format( "SkyboxMipmaps_Mip{}_Copy", mip ) };
            graph.AddTask( FGTask::Transfer( copyName )
                .CopySource( scratch )
                .CopyDestination( cube )
                .Executes( [this, cube, scratch, mip, dimension]( TransferContext &ctx, core::Blackboard & ) {
                    if ( mSkyboxMaterial.IsEmpty() || mAtmosphereEnabled ) {
                        return;
                    }

                    for ( core::u32 face{}; face < rhi::kMaxCubeFaces; ++face ) {
                        const renderer::rhi::TextureSlice source{ .mWidth = dimension, .mHeight = dimension, .mArrayLayer = face };
                        const renderer::rhi::TextureSlice destination{ .mWidth = dimension, .mHeight = dimension, .mMipLevel = mip, .mArrayLayer = face };

                        ctx.CopyTexture( scratch, source, cube, destination );
                    }
                } ) );

            graph.SetExecutionPolicy( copyName, FGExecutionPolicy::eOnWake );
        }
    }

    auto GeometryShadingModule::RegisterSkyboxRender( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        auto &info{ graph.GetOrCreate<GeomShadingModuleInfo>() };

        // Create shared resources
        const auto dimensions{ InferDimensions( mResolution ) };
        auto colorImage{ FGTextureDescription{}
            .SetName( "FinalShading_ColorImage01" )
            .SetWidth( core::as<core::i32>( dimensions.first ) )
            .SetHeight( core::as<core::i32>( dimensions.second ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget |
                           renderer::rhi::TextureUsageFlagsBits::ShaderResource | renderer::rhi::TextureUsageFlagsBits::CopyDest | renderer::rhi::TextureUsageFlagsBits::CopySource )
            .SetFormat( renderer::rhi::Format::eRGBA16_FLOAT ) };// Will support HDR values

        // Visibility shading writes the opaque radiance from a compute shader.
        if ( IsVisibilityShadingEnabled( graph ) ) {
            colorImage.SetUsage( colorImage.mUsage | renderer::rhi::TextureUsageFlagsBits::UnorderedAccess );
        }

        info.mColorImage = graph.Create( colorImage );

        info.mRasterColorImage = info.mColorImage;
        info.mRasterDepthImage = graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget;

        if ( mMultisampling != renderer::rhi::Multisampling::eMsaaX1 ) {
            info.mRasterColorImage = graph.Create( FGTextureDescription{}
                .SetName( "Shading_MSAA_Color" )
                .SetWidth( dimensions.first )
                .SetHeight( dimensions.second )
                .SetFormat( renderer::rhi::Format::eRGBA16_FLOAT )
                .SetMultisampling( mMultisampling )
                .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | renderer::rhi::TextureUsageFlagsBits::CopySource ) );

            info.mRasterDepthImage = graph.Create( FGTextureDescription{}
                .SetName( "Shading_MSAA_Depth" )
                .SetWidth( dimensions.first )
                .SetHeight( dimensions.second )
                .SetFormat( renderer::rhi::Format::eD32 )
                .SetMultisampling( mMultisampling )
                .SetUsage( renderer::rhi::TextureUsageFlagsBits::DepthTarget ) );
        }

        auto pipelineBuilder{ FGPipelineDescription{}
            .SetName( "SkyboxRender_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetMultisampling( mMultisampling )
            .SetDepthFormat( renderer::rhi::Format::eD32 )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( renderer::rhi::Format::eRGBA16_FLOAT )
            .PushShader( "Skybox_Vert.slang", FGStageType::eVertex )
            .PushShader( "Skybox_Frag.slang", FGStageType::ePixel ) };
        info.mSkyboxRenderPipeline = graph.Create( pipelineBuilder );

        {
            auto task{ FGTask::Raster( "SkyboxRender" ) };

            const CameraModuleInfo &cameraData{ graph.GetData<CameraModuleInfo>() };
            const PrepassModuleInfo &prePassData{ graph.GetData<PrepassModuleInfo>() };
            const GeomShadingModuleInfo &finalCompData{ graph.GetData<GeomShadingModuleInfo>() };

            task.ColorAttachment( finalCompData.mRasterColorImage )
                .Uses( FGPipelineStage::eDepthTarget, finalCompData.mRasterDepthImage, mMultisampling == renderer::rhi::Multisampling::eMsaaX1 ? FGResourceAccess::eRead : FGResourceAccess::eWrite );

            task.Reads( FGPipelineStage::eVertexShader, finalCompData.mBoxVertexBuffer )
                .Reads( FGPipelineStage::eVertexShader, finalCompData.mBoxIndexBuffer );

            // We can either render this guy or the prefilter image
            task.Reads( finalCompData.mSkyboxCubeRT )
                .Reads( finalCompData.mPrefilterCubeRT )
                .Reads( FGPipelineStage::eVertexShader, cameraData.mCameraData );

            graph.AddTask( task.Executes( [this]( RasterContext &ctx, core::Blackboard &b ) -> void {
                const auto &cameraData{ b.Get<CameraModuleInfo>() };
                const auto &prePassData{ b.Get<PrepassModuleInfo>() };
                const auto &finalCompData{ b.Get<GeomShadingModuleInfo>() };

                // NOTE: the material has either a rectangular image or 6 cube images
                // instead of expecting an actual cube image we can just use the 6 faces in the
                // skybox render pass and avoid this pass as we do not need to project anything

                // Just need to prepare this pass to accept 6 images in case we happen to have 6 faces available instead

                struct DrawParams {
                    core::u32 mCameraBufferID{};
                    core::u32 mBasicSamplerID{};

                    core::u32 mVertexBufferID{};
                    core::u32 mIndexBufferID{};

                    core::u32 mSkyboxCubeRtID{};
                    core::u32 mPrefilterCubeRtID{};

                    core::u32 mBackGroundType{};// Prefilter map, Original skybox, clear color

                    core::u32 mMaxMipLevel{};
                    core::f32 mExposure{ 1.0f };
                    core::f32 mGamma{ 2.0f };
                    core::f32 mSkyboxBlur{ .5f };
                } params{
                    .mCameraBufferID = ctx.GetSRV( cameraData.mCameraData ),
                    .mBasicSamplerID = ctx.GetSampler( finalCompData.mSkyboxCubeSampler ),

                    .mVertexBufferID = ctx.GetSRV( finalCompData.mBoxVertexBuffer ),
                    .mIndexBufferID = ctx.GetSRV( finalCompData.mBoxIndexBuffer ),

                    .mSkyboxCubeRtID = ctx.GetSRV( finalCompData.mSkyboxCubeRT ),
                    .mPrefilterCubeRtID = ctx.GetSRV( finalCompData.mPrefilterCubeRT ),

                    .mBackGroundType = core::as<core::u32>( mBackgroundType ),

                    .mMaxMipLevel = mPrefilterMipLevels,
                    .mSkyboxBlur = mSkyboxBlur
                };
                ctx.SetParameters( params );

                const auto dimensions{ InferDimensions( mResolution ) };
                auto graphicsState{ RenderBeginDescription{}
                    .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( dimensions.first ), core::as<core::i32>( dimensions.second ) } )
                    .AddDepthTarget( finalCompData.mRasterDepthImage, mMultisampling == renderer::rhi::Multisampling::eMsaaX1 ? renderer::rhi::LoadOp::eLoad : renderer::rhi::LoadOp::eClear )
                    .AddRenderTarget( finalCompData.mRasterColorImage, mClearColor, renderer::rhi::LoadOp::eClear ) };
                ctx.BeginRender( graphicsState );

                ctx.SetViewport( renderer::rhi::ViewportState{}
                        .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<core::f32>( dimensions.first ), core::as<core::f32>( dimensions.second ) ) ) );

                // For no clear color use background cube
                // otherwise just clear the image with specified solid color
                if ( !mAtmosphereEnabled && !mSkyboxMaterial.IsEmpty() && mBackgroundType != SceneBackgroundType::eClearColor ) {
                    ctx.Bind( finalCompData.mSkyboxRenderPipeline );
                    ctx.Draw( finalCompData.mBoxIndicesCount );
                }

                ctx.EndRender();
            } ) );
        }
    }

    auto GeometryShadingModule::RegisterTransparentPass( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();
        const auto *transparency{ graph.TryGetData<TransparencyModuleInfo>() };
        const bool orderIndependent{ transparency && transparency->mOrderIndependent && mMultisampling == renderer::rhi::Multisampling::eMsaaX1 };
        RegisterShadingPass( graph, ShadingPass{ .mTransparent = true, .mOrderIndependent = orderIndependent } );
    }

    auto GeometryShadingModule::RegisterAfterDepthOfField( FrameGraph &graph ) -> void {
        RegisterShadingPass( graph, ShadingPass{ .mTransparent = true, .mAfterDepthOfField = true } );
    }

    auto GeometryShadingModule::RegisterSubsurfaceLighting( FrameGraph &graph ) -> void {

        const auto dimensions{ InferDimensions( mResolution ) };
        const core::u32 width{ core::as<core::u32>( dimensions.first ) };
        const core::u32 height{ core::as<core::u32>( dimensions.second ) };
        // The captured lighting lives for one frame (blurs and composite read it), so
        // it aliases other per-frame memory.
        const auto texture{ [&]( core::cstr name, renderer::rhi::Format format ) {
            return graph.CreateTransient( FGTextureDescription{}
                .SetName( name )
                .SetWidth( width )
                .SetHeight( height )
                .SetFormat( format )
                .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget |
                               renderer::rhi::TextureUsageFlagsBits::ShaderResource |
                               renderer::rhi::TextureUsageFlagsBits::CopySource ) );
        } };

        // Float32 alpha preserves exact material/instance identities in large scenes.
        const auto original{ texture( "Subsurface_Diffuse", renderer::rhi::Format::eRGBA32_FLOAT ) };
        const auto metadata{ texture( "Subsurface_IdentityDepth", renderer::rhi::Format::eRGBA32_FLOAT ) };
        const auto specular{ texture( "Subsurface_Specular", renderer::rhi::Format::eRGBA16_FLOAT ) };
        const auto ambient{ texture( "Subsurface_Ambient", renderer::rhi::Format::eRGBA16_FLOAT ) };

        auto &info{ graph.GetOrCreate<SubsurfaceScatteringInfo>() };
        info.mDiffuse = original;
        info.mIdentityDepth = metadata;
        info.mSpecular = specular;
        info.mAmbient = ambient;

        RegisterShading( graph, false, true );
    }

    auto GeometryShadingModule::RegisterContourShell( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        // The silhouette shaders consume only the geometry and material pointers at the front
        // of the PBR layout. A path-traced composite needs no SSAO, reflection or lighting
        // resources just to draw an expanded outline shell. Contours use the vertex path.
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        const GeometryPipelines pipelines{ .mVertex = graph.Create( FGPipelineDescription{}
            .SetName( "Stylized_Contours_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( false )
            .SetDepthFormat( rhi::Format::eD32 )
            .SetMultisampling( rhi::Multisampling::eMsaaX1 )
            .AddColorFormat( rhi::Format::eRGBA16_FLOAT )
            .PushShader( "StylizedContour_Vert.slang", FGStageType::eVertex )
            .PushShader( "StylizedContour_Frag.slang", FGStageType::ePixel ) ) };
        {
            auto task{ FGTask::Raster( "Stylized_Contours" ) };
            UseGeometryDraws( task, scene, graph.GetData<GeometryViewInfo>(), GeometryStream::eFinal );

            task.Reads( scene.mMaterialBuffer )
                .Reads( FGPipelineStage::eVertexShader, graph.GetData<CameraModuleInfo>().mCameraData );

            const auto &lighting{ graph.GetData<GeomShadingModuleInfo>() };
            task.DepthAttachment( lighting.mRasterDepthImage, FGResourceAccess::eRead )
                .ColorAttachment( lighting.mRasterColorImage );

            graph.AddTask( task.RunsWhen( [&graph] { return graph.GetData<GeometrySceneInfo>().mHasStylizedContours; } )
                .Executes( [this, pipelines]( RasterContext &context, core::Blackboard &blackboard ) {
                const auto &scene{ blackboard.Get<GeometrySceneInfo>() };

                const auto &view{ blackboard.Get<GeometryViewInfo>() };
                const auto &lighting{ blackboard.Get<GeomShadingModuleInfo>() };
                const auto [width, height]{ InferDimensions( mResolution ) };

                // Prefix of StylizedContour_Vert's DrawParams.
                struct Parameters {
                    SPointer mScene{};
                    SPointer mInstances{};
                    SPointer mCamera{};
                    SPointer mMaterials{};
                } parameters{
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mMaterials = context.GetAddress( scene.mMaterialBuffer ),
                };

                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
                    .AddDepthTarget( lighting.mRasterDepthImage, rhi::LoadOp::eLoad )
                    .AddRenderTarget( lighting.mRasterColorImage, rhi::Color{}, rhi::LoadOp::eLoad ) );
                context.SetViewport( rhi::ViewportState{}
                    .AddViewportAndScissorRect( rhi::Viewport{ core::as<core::f32>( width ), core::as<core::f32>( height ) } ) );

                const auto addresses{ GetGeometryAddresses( context, scene, view, GeometryStream::eFinal ) };

                for ( const auto geometryClass: { GeometryClass::eOpaque, GeometryClass::eMask, GeometryClass::eBlend } ) {
                    RecordGeometryClass( context, scene, view, addresses, GeometryStream::eFinal, geometryClass, pipelines, parameters );
                }

                context.EndRender();
            } ) );
        }
    }

    auto GeometryShadingModule::RegisterContours( FrameGraph &graph, bool rasterLighting ) -> void {
        if ( rasterLighting ) {
            RegisterShading( graph, false, false, true );
        }
        else {
            RegisterContourShell( graph );
        }

        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };
        const auto mask{ prepass.mGBufferContourTarget };
        const auto normal{ prepass.mGBufferNormalTarget };
        const auto position{ prepass.mGBufferPositionTarget };
        const auto target{ graph.GetData<GeomShadingModuleInfo>().mRasterColorImage };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };
        const auto dimensions{ InferDimensions( mResolution ) };

        const core::u32 width{ core::as<core::u32>( dimensions.first ) };
        const core::u32 height{ core::as<core::u32>( dimensions.second ) };
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Stylized_Creases_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( true )
            .SetMultisampling( mMultisampling )
            .AddColorFormat( renderer::rhi::Format::eRGBA16_FLOAT )
            .PushShader( "ThumbnailFullscreen_Vert.slang", FGStageType::eVertex )
            .PushShader( "StylizedCrease_Frag.slang", FGStageType::ePixel ) ) };

        {
            auto task{ FGTask::Raster( "Stylized_Creases" ) };

            for ( auto texture: { mask, normal, position } ) {
                task.Reads( texture );
            }

            task.Reads( camera )
                .ColorAttachment( target );

            graph.AddTask( task.RunsWhen( [&graph] { return graph.GetData<GeometrySceneInfo>().mHasStylizedContours; } )
                .Executes( [=, this]( RasterContext &ctx, core::Blackboard &blackboard ) {
                struct Parameters {
                    SPointer mCamera{};
                    core::u32 mMask{};
                    core::u32 mNormal{};
                    core::u32 mPosition{};
                    core::u32 mWidth{};
                    core::u32 mHeight{};
                    core::u32 mPadding{};
                } params{
                    .mCamera = ctx.GetAddress( camera ),
                    .mMask = ctx.GetSRV( mask ),
                    .mNormal = ctx.GetSRV( normal ),
                    .mPosition = ctx.GetSRV( position ),
                    .mWidth = width,
                    .mHeight = height,
                    .mPadding = 0
                };

                ctx.SetParameters( params );
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( width ),
                            core::as<core::i32>( height ) } )
                    .AddRenderTarget( target, renderer::rhi::Color{ 0, 0, 0, 0 }, renderer::rhi::LoadOp::eLoad ) );

                ctx.SetViewport( renderer::rhi::ViewportState{}
                        .AddViewportAndScissorRect( renderer::rhi::Viewport{ core::as<core::f32>( width ), core::as<core::f32>( height ) } ) );

                ctx.Bind( pipeline );
                ctx.Draw( 3 );
                ctx.EndRender();
            } ) );
        }
    }

    auto GeometryShadingModule::RegisterShading( FrameGraph &graph, bool transparent, bool subsurface, bool contour ) -> void {
        RegisterShadingPass( graph, ShadingPass{ .mTransparent = transparent, .mSubsurface = subsurface, .mContour = contour } );
    }

    auto GeometryShadingModule::RegisterWaterRefraction( FrameGraph &graph, const WaterRefractionLayer &layer, core::u32 index ) -> void {
        RegisterShadingPass( graph, ShadingPass{ .mRefraction = layer, .mRefractionIndex = index } );
    }

    auto GeometryShadingModule::RegisterShadingPass( FrameGraph &graph, const ShadingPass &pass ) -> void {
        MKT_BEGIN_PROFILER_NAMED();
        const bool transparent{ pass.mTransparent };
        const bool orderIndependent{ pass.mOrderIndependent };
        const bool afterDepthOfField{ pass.mAfterDepthOfField };
        const bool subsurface{ pass.mSubsurface };
        const bool contour{ pass.mContour };
        const auto layer{ pass.mRefraction };
        const bool refraction{ layer.mFrame.mHandle != 0 };

        // Resources:
        // https://github.khronos.org/Vulkan-Site/tutorial/latest/Building_a_Simple_Engine/Lighting_Materials/04_lighting_implementation.html

        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        auto &info{ graph.GetOrCreate<GeomShadingModuleInfo>() };
        const bool captureReflections{ !refraction && !transparent && !subsurface && !contour && graph.Exists<IndirectLightingModuleInfo>() };

        // The clipped capture needs geometry hidden by the main view and its guard band: it
        // draws its own GPU-culled view of the camera table. Contours and captures use the
        // vertex path; everything else follows the scene ( task + mesh for opaque and mask ).
        const bool useMeshShaders{ scene.mUseMeshShaders && !refraction && !contour };

        // Opaque single-sample radiance: one compute dispatch over the IDs the
        // depth passes kept, instead of rasterizing the scene again.
        if ( !refraction && !contour && !transparent && !subsurface && IsVisibilityShadingEnabled( graph ) ) {
            RegisterVisibilityShadingPass( graph, captureReflections );
            return;
        }

        const eastl::string pipelineName{ refraction ? string::Format( "WaterRefraction_PBR_{}", pass.mRefractionIndex ) : contour ? "Stylized_Contours_Pipeline"
                                                                                                    : subsurface ? "Subsurface_Lighting_Pipeline"
                                                                                                    : orderIndependent ? "PBR_TransparencyOit_Pipeline"
                                                                                                    : afterDepthOfField ? "PBR_AfterDepthOfField_Pipeline"
                                                                                                    : transparent ? "PBR_Transparency_Pipeline"
                                                                                                                  : "PBR_Shading_Pipeline" };
        auto pipelineBuilder{ FGPipelineDescription{}
            .SetName( pipelineName )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetBlendEnable( transparent )

                // Diffusion uses one unambiguous material/instance per pixel. Its
                // result is applied to MSAA geometry before the scene resolve.
            .SetMultisampling( refraction || subsurface || afterDepthOfField ? renderer::rhi::Multisampling::eMsaaX1 : mMultisampling )
            .SetDepthFormat( renderer::rhi::Format::eD32 )
            .AddColorFormat( subsurface || orderIndependent ? renderer::rhi::Format::eRGBA32_FLOAT : renderer::rhi::Format::eRGBA16_FLOAT )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthWrite( refraction || ( !subsurface && !contour && !transparent && mMultisampling != renderer::rhi::Multisampling::eMsaaX1 ) )
            .SetDepthTest( true )
            .PushShader( contour ? "StylizedContour_Frag.slang" : subsurface       ? "SubsurfaceLighting_Frag.slang"
                                                                  : captureReflections ? "PBR_Reflections_Frag.slang"
                                                                  : orderIndependent   ? "PBR_TransparencyOit_Frag.slang"
                                                                                       : "PBR_Shading_Frag.slang",
                    FGStageType::ePixel ) };

        // Order-independent transparency adds weighted colour and extinction ( any draw order ).
        if ( orderIndependent ) {
            const renderer::rhi::BlendState additive{
                .mSrcColorFactor = renderer::rhi::BlendFactor::eOne,
                .mDstColorFactor = renderer::rhi::BlendFactor::eOne,
                .mSrcAlphaFactor = renderer::rhi::BlendFactor::eOne,
                .mDstAlphaFactor = renderer::rhi::BlendFactor::eOne,
            };
            pipelineBuilder.SetAlphaBlendState( additive )
                .AddColorFormat( graph.GetData<TransparencyModuleInfo>().mExtinctionFormat );
        }

        if ( subsurface ) {
            pipelineBuilder.AddColorFormat( renderer::rhi::Format::eRGBA16_FLOAT )
                .AddColorFormat( renderer::rhi::Format::eRGBA16_FLOAT )
                .AddColorFormat( renderer::rhi::Format::eRGBA32_FLOAT );
        }

        if ( captureReflections ) {
            pipelineBuilder.AddColorFormat( rhi::Format::eRGBA16_FLOAT )
                .AddColorFormat( rhi::Format::eRGBA16_FLOAT );
        }

        const auto *vertexShader{ contour ? "StylizedContour_Vert.slang" : "PBR_Shading_Vert.slang" };
        GeometryPipelines pipelines{};

        if ( useMeshShaders ) {
            pipelines = CreateGeometryPipelines( graph, scene, pipelineName.c_str(), pipelineBuilder, vertexShader, "PBR_Shading_TaskMesh.slang" );
        }
        else {
            pipelineBuilder.PushShader( vertexShader, FGStageType::eVertex );
            pipelines.mVertex = graph.Create( pipelineBuilder );
        }

        if ( !refraction && !contour && !transparent && !subsurface ) {
            info.mShadingPipeline = pipelines.mVertex;
        }

        {
            const auto &shadowMapData{ graph.GetData<ShadowMapInfo>() };
            const auto &cameraData{ graph.GetData<CameraModuleInfo>() };
            const auto &prePassData{ graph.GetData<PrepassModuleInfo>() };
            const auto &finalCompData{ graph.GetData<GeomShadingModuleInfo>() };

            auto task{ FGTask::Raster( refraction ? string::Format( "WaterRefraction_Meshes_{}", pass.mRefractionIndex ).c_str() : contour ? "Stylized_Contours" : subsurface ? "Subsurface_Lighting" : orderIndependent ? "PBR_TransparencyOit" : afterDepthOfField ? "PBR_AfterDepthOfField" : transparent ? "PBR_Transparency" : "PBR_Radiance" ) };

            // Fragment shading reads camera position and clustering data as
            // well as the vertex transform; synchronize both consumers.
            task.Reads( FGPipelineStage::eVertexShader, cameraData.mCameraData )
                .Reads( cameraData.mCameraData )
                .Reads( scene.mMaterialBuffer );

            if ( useMeshShaders ) {
                task.Reads( FGPipelineStage::eMeshShader, cameraData.mCameraData );
            }

            if ( refraction ) {
                // The capture's own culled view of the camera table.
                UseGeometryScene( task, scene, FGPipelineStage::eVertexShader );
                task.IndexBuffer( scene.mIndexBuffer );
                graph.GetData<WaterRefractionInfo>().mViews->Use( task, FGPipelineStage::eVertexShader );
            }
            else {
                UseGeometryDraws( task, scene, graph.GetData<GeometryViewInfo>(), GeometryStream::eFinal );
            }

            task.Reads( prePassData.mClusterBuffer )
                .Reads( prePassData.mLightsBuffer );
            ReadDecals( task, graph );
            ReadReflectionProbes( task, graph );

            if ( const auto *clouds{ graph.TryGetData<CloudsModuleInfo>() } ) {
                DeclareCloudShadowReads( task, *clouds );
            }

            if ( const auto *atmosphere{ graph.TryGetData<AtmosphereModuleInfo>() }; atmosphere && !contour ) {
                task.Reads( atmosphere->mParameters )
                    .Reads( atmosphere->mTransmittance );
            }

            if ( refraction ) {
                task.Reads( FGPipelineStage::eVertexShader, layer.mFrame )
                    .Reads( layer.mFrame );
            }

            if ( orderIndependent ) {
                const auto &transparency{ graph.GetData<TransparencyModuleInfo>() };
                task.ColorAttachment( transparency.mAccumulation )
                    .ColorAttachment( transparency.mExtinctionTarget )
                    .Reads( transparency.mFrame )
                    .Reads( transparency.mWarp )
                    .Reads( transparency.mTransmittance )
                    .Reads( transparency.mOpaque );
            }
            else {
                task.ColorAttachment( refraction ? layer.mColor : subsurface ? graph.GetData<SubsurfaceScatteringInfo>().mDiffuse
                                                                     : afterDepthOfField ? graph.GetData<DepthOfFieldModuleInfo>().mColor
                                                                                         : finalCompData.mRasterColorImage );
            }

            if ( subsurface ) {
                const auto &sss{ graph.GetData<SubsurfaceScatteringInfo>() };

                for ( auto target: { sss.mSpecular, sss.mAmbient, sss.mIdentityDepth } ) {
                    task.ColorAttachment( target );
                }
            }

            if ( captureReflections ) {
                const auto &reflections{ graph.GetData<IndirectLightingModuleInfo>() };
                task.ColorAttachment( reflections.mRasterSurfaceResponse )
                    .ColorAttachment( reflections.mRasterEnvironmentSpecular );
            }

            task.Uses( FGPipelineStage::eDepthTarget, refraction ? layer.mDepth : subsurface || afterDepthOfField ? prePassData.mPrepassDepthTarget : finalCompData.mRasterDepthImage, !refraction && ( subsurface || contour || transparent || mMultisampling == renderer::rhi::Multisampling::eMsaaX1 ) ? FGResourceAccess::eRead : FGResourceAccess::eWrite );

            for ( const auto table: graph.GetData<OpenPbrTablesInfo>().mTables ) {
                task.Reads( table );
            }

            task.Reads( finalCompData.mBrdfColorTarget )
                .Reads( finalCompData.mPrefilterCubeRT )
                .Reads( finalCompData.mIrradianceCubeRT )
                .Reads( finalCompData.mAtmospherePrefilter );

            // No AO method publishes no texture: shading then samples none.
            if ( const auto occlusion{ FindScreenSpaceOcclusion( graph.TryGetData<PostProcessModuleInfo>() ).mTarget }; occlusion.mHandle ) {
                task.Reads( occlusion );
            }

            if ( graph.Exists<RayTracingInfo>() ) {
                const auto &ray{ graph.GetData<RayTracingInfo>() };
                task.Reads( ray.mDirect )
                    .Reads( ray.mIndirect )
                    .Reads( ray.mAmbientOcclusion );
            }

            // Shadow mapping stuff here
            if ( const auto *volumes{ graph.TryGetData<VolumeModuleInfo>() } ) {
                task.Reads( volumes->mData );
            }

            // Hair shadows on surfaces.
            if ( const auto *hair{ graph.TryGetData<HairModuleInfo>() } ) {
                task.Reads( hair->Get( HairStorage::eGrooms ) )
                    .Reads( hair->Get( HairStorage::eDensity ) );
            }

            if ( const auto *fog{ graph.TryGetData<FogModuleInfo>() }; fog && transparent ) {
                task.Reads( fog->mFrame )
                    .Reads( fog->mRadiance )
                    .Reads( fog->mTransmittance );
            }

            task.Reads( shadowMapData.mRecordsBuffer );

            for ( const auto &map: shadowMapData.mMaps ) {
                if ( map.mHandle != 0 ) {
                    task.Reads( map );
                }
            }

            for ( const auto receiver: shadowMapData.mGrassReceiverData ) {
                if ( receiver.mHandle ) {
                    task.Reads( receiver );
                }
            }

            for ( const auto visibility: shadowMapData.mDirectionalVisibility ) {
                if ( visibility.mHandle ) {
                    task.Reads( visibility );
                }
            }

            if ( shadowMapData.mVisibilityDepth.mHandle ) {
                task.Reads( shadowMapData.mVisibilityDepth );
            }

            // The transparent pass only adds to what others cleared, so it needs a mesh that blends.
            task.RunsWhen( [&graph, transparent, contour, afterDepthOfField] {
                const auto &scene{ graph.GetData<GeometrySceneInfo>() };

                return ( !contour || scene.mHasStylizedContours ) && ( !afterDepthOfField || scene.mHasAfterDepthOfField ) &&
                       ( !transparent || HasGeometryClass( scene, GeometryClass::eBlend ) );
            } );

            graph.AddTask( task.Executes( [this, pipelines, transparent, orderIndependent, afterDepthOfField, subsurface, contour, captureReflections, refraction, layer]( RasterContext &ctx, core::Blackboard &blackboard ) -> void {
                const auto &scene{ blackboard.Get<GeometrySceneInfo>() };

                // The view of blur amounts stays bare.
                if ( afterDepthOfField && blackboard.Get<DepthOfFieldModuleInfo>().mVisualized ) {
                    return;
                }

                const auto &shadowMapData{ blackboard.Get<ShadowMapInfo>() };
                const auto &cameraData{ blackboard.Get<CameraModuleInfo>() };
                const auto &prePassData{ blackboard.Get<PrepassModuleInfo>() };
                auto &finalCompData{ blackboard.Get<GeomShadingModuleInfo>() };

                finalCompData.mExposure = mExposure;
                finalCompData.mGamma = mGamma;

                // Matches PBR_Shading_Vert / _TaskMesh / _Frag DrawParams.
                const auto occlusion{ FindScreenSpaceOcclusion( blackboard.TryGet<PostProcessModuleInfo>() ) };

                struct DrawParams {
                    SPointer mScene{};
                    SPointer mInstances{};
                    SPointer mCameraBuffer{};

                    SPointer mMaterialsBuffer{};

                    SPointer mClusterBuffer{};
                    SPointer mLightsBuffer{};

                    // Split because push constant use st430
                    // float4 is messed up
                    core::float2 mGridSize1{};
                    core::f32 mGridSizeZ{};
                    core::u32 mRayIndirect{ 0xffffffffu };

                    core::u32 mClusterBufferSize{};
                    core::f32 mSsaoIntensity{};

                    core::u32 mSsaoTextureID{};

                    core::u32 mBrdfColorTargetID{};
                    core::u32 mPrefilterCubeRtID{};
                    core::u32 mIrradianceCubeRtID{};

                    core::u32 mSamplerCubeID{};
                    core::u32 mSamplerBasicID{};

                    core::u32 mActiveLightCount{};

                    // Low 26 bits: mip count; bit 26: after depth of field; bit 27: water capture; bit 28: transparency;
                    // bits 29/30: RT specular/diffuse;
                    // bit 31: environment lighting enabled. Keep 128-byte ABI.
                    core::u32 mPrefilterMipLevelsAndSkybox{};
                    core::f32 mScaleIblAmbient{ 1.0f };

                    core::u32 mRayDirect{ 0xffffffffu };

                    core::u32 mShadowInfoBufferID{};
                    core::u32 mShadowRecordCount{};
                } params{
                    .mCameraBuffer = refraction ? ctx.GetAddress( layer.mFrame ) + sizeof( core::float4 ) : ctx.GetAddress( cameraData.mCameraData ),

                    .mMaterialsBuffer = ctx.GetAddress( scene.mMaterialBuffer ),

                    .mClusterBuffer = ctx.GetAddress( prePassData.mClusterBuffer ),
                    .mLightsBuffer = ctx.GetAddress( prePassData.mLightsBuffer ),

                    .mGridSize1 = { prePassData.mGridSize[0], prePassData.mGridSize[1] },
                    .mGridSizeZ = prePassData.mGridSize[2],

                    .mClusterBufferSize = prePassData.mClusterCount,
                    .mSsaoIntensity = mSsaoIntensity,

                    .mSsaoTextureID = mEnableSsao && occlusion.mTarget.mHandle && !transparent && !refraction ? ctx.GetSRV( occlusion.mTarget ) |
                        ( occlusion.mBentNormals ? kAoBentNormalBit : 0u ) : 0xFFFFFFFFu,

                    .mBrdfColorTargetID = ctx.GetSRV( finalCompData.mBrdfColorTarget ),
                    .mPrefilterCubeRtID = ctx.GetSRV( mAtmosphereEnabled ? finalCompData.mAtmospherePrefilter : finalCompData.mPrefilterCubeRT ),
                    .mIrradianceCubeRtID = ctx.GetSRV( finalCompData.mIrradianceCubeRT ),

                    .mSamplerCubeID = ctx.GetSampler( finalCompData.mSkyboxCubeSampler ),
                    .mSamplerBasicID = ctx.GetSampler( scene.mMaterialSampler ),

                    .mActiveLightCount = prePassData.mActiveLightCount,
                    .mPrefilterMipLevelsAndSkybox = ( mAtmosphereEnabled ? 8u : mPrefilterMipLevels ) |
                                                    ( mEnvironmentLightingEnabled && ( mAtmosphereEnabled || !mSkyboxMaterial.IsEmpty() ) ? 0x80000000u : 0u ),
                    .mScaleIblAmbient = mAbientScale,
                    // Camera clear flags control the visible background only.
                    // An environment still lights/reflects on objects over a solid color.
                    .mShadowInfoBufferID = ctx.GetSRV( shadowMapData.mRecordsBuffer ),
                    .mShadowRecordCount = shadowMapData.mRecordCount
                };

                if ( !refraction && !transparent && blackboard.Contains<RayTracingInfo>() ) {
                    const auto &ray{ blackboard.Get<RayTracingInfo>() };

                    if ( ray.mTraceOutputsReady && ray.mAmbientOcclusionEnabled ) {
                        // PBRT's visibility estimate replaces SSAO for IBL; transport GI stays untouched.
                        params.mSsaoTextureID = ctx.GetSRV( ray.mAmbientOcclusion );
                        params.mSsaoIntensity = 1.0f;
                    }

                    if ( ray.mTraceOutputsReady && ray.mShadowsEnabled ) {
                        params.mRayDirect = ctx.GetSRV( ray.mDirect );
                    }

                    if ( ray.mTraceOutputsReady && ( ray.mReflectionsEnabled || ray.mGlobalIlluminationEnabled ) ) {
                        params.mRayIndirect = ctx.GetSRV( ray.mIndirect );
                        params.mPrefilterMipLevelsAndSkybox |= ( ray.mReflectionsEnabled ? 0x20000000u : 0u ) |
                                                               ( ray.mGlobalIlluminationEnabled ? 0x40000000u : 0u );
                    }
                }

                // Match PBR_TRANSPARENT_SURFACE_PASS in Material_Helpers.
                // Opaque shading also visits BLEND meshes, retaining only
                // alpha-one pixels; the blend pass takes the remainder.
                constexpr core::u32 kTransparentSurfacePass{ 1u << 28 };
                constexpr core::u32 kAfterDepthOfFieldPass{ 1u << 26 };

                if ( transparent ) {
                    params.mPrefilterMipLevelsAndSkybox |= kTransparentSurfacePass | ( afterDepthOfField ? kAfterDepthOfFieldPass : 0u );
                }

                if ( refraction ) {
                    // Bit 27 selects the clipped pass. Its auxiliary descriptor
                    // replaces ray-indirect lighting; all RT lighting is disabled.
                    params.mPrefilterMipLevelsAndSkybox |= 1u << 27;
                    params.mRayIndirect = ctx.GetSRV( layer.mFrame );
                }
                rhi::LoadOp colorLoadOp{ renderer::rhi::LoadOp::eClear };

                if ( !refraction && !subsurface && ( contour || transparent || mBackgroundType != SceneBackgroundType::eClearColor ) ) {
                    colorLoadOp = renderer::rhi::LoadOp::eLoad;
                }

                auto dimensions{ InferDimensions( mResolution ) };
                if ( refraction ) {
                    dimensions.first = core::as<core::f32>( layer.mWidth );
                    dimensions.second = core::as<core::f32>( layer.mHeight );
                }
                auto graphicsState{ RenderBeginDescription{}
                    .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( dimensions.first ), core::as<core::i32>( dimensions.second ) } )
                    .AddDepthTarget( refraction ? layer.mDepth : subsurface || afterDepthOfField ? prePassData.mPrepassDepthTarget : finalCompData.mRasterDepthImage,
                        refraction ? rhi::LoadOp::eClear : rhi::LoadOp::eLoad ) };

                if ( orderIndependent ) {
                    // Cleared by TransparencyModule::RegisterClear; hair and particles add to them too.
                    const auto &transparency{ blackboard.Get<TransparencyModuleInfo>() };
                    graphicsState.AddRenderTarget( transparency.mAccumulation, renderer::rhi::Color{ 0, 0, 0, 0 }, rhi::LoadOp::eLoad )
                        .AddRenderTarget( transparency.mExtinctionTarget, renderer::rhi::Color{ 0, 0, 0, 0 }, rhi::LoadOp::eLoad );
                }
                else {
                    graphicsState.AddRenderTarget( refraction ? layer.mColor : subsurface ? blackboard.Get<SubsurfaceScatteringInfo>().mDiffuse
                                                                         : afterDepthOfField ? blackboard.Get<DepthOfFieldModuleInfo>().mColor
                                                                                             : finalCompData.mRasterColorImage,
                        refraction || subsurface ? renderer::rhi::Color{ 0, 0, 0, 0 } : mClearColor, colorLoadOp );
                }

                if ( subsurface ) {
                    const auto &sss{ blackboard.Get<SubsurfaceScatteringInfo>() };

                    for ( auto target: { sss.mSpecular, sss.mAmbient, sss.mIdentityDepth } ) {
                        graphicsState.AddRenderTarget( target, renderer::rhi::Color{ 0, 0, 0, 0 }, renderer::rhi::LoadOp::eClear );
                    }
                }

                if ( captureReflections ) {
                    const auto &reflections{ blackboard.Get<IndirectLightingModuleInfo>() };
                    graphicsState.AddRenderTarget( reflections.mRasterSurfaceResponse, rhi::Color{ 0, 0, 0, 0 }, rhi::LoadOp::eClear );
                    graphicsState.AddRenderTarget( reflections.mRasterEnvironmentSpecular, rhi::Color{ 0, 0, 0, 0 }, rhi::LoadOp::eClear );
                }

                ctx.BeginRender( graphicsState );

                ctx.SetViewport( renderer::rhi::ViewportState{}
                        .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<core::f32>( dimensions.first ), core::as<core::f32>( dimensions.second ) ) ) );

                // The transparent pass blends BLEND meshes in this view's back-to-front order. Every
                // other pass also visits BLEND meshes: opaque shading keeps their alpha-one pixels.
                const auto classes{ transparent ? eastl::array{ GeometryClass::eBlend, GeometryClass::eBlend, GeometryClass::eBlend } :
                                                  eastl::array{ GeometryClass::eOpaque, GeometryClass::eMask, GeometryClass::eBlend } };
                const auto classCount{ transparent ? 1u : 3u };

                if ( refraction ) {
                    const auto &views{ *blackboard.Get<WaterRefractionInfo>().mViews };
                    params.mScene = ctx.GetAddress( scene.mSceneBuffer );
                    params.mInstances = views.GetInstanceList( ctx, layer.mView );

                    ctx.Bind( pipelines.mVertex );
                    ctx.SetParameters( params );

                    for ( core::u32 index{}; index < classCount; ++index ) {
                        views.Draw( ctx, scene, layer.mView, classes[index] );
                    }
                }
                else {
                    const auto &view{ blackboard.Get<GeometryViewInfo>() };
                    const auto addresses{ GetGeometryAddresses( ctx, scene, view, GeometryStream::eFinal ) };

                    for ( core::u32 index{}; index < classCount; ++index ) {
                        RecordGeometryClass( ctx, scene, view, addresses, GeometryStream::eFinal, classes[index], pipelines, params );
                    }
                }

                ctx.EndRender();
            } ) );
        }
    }

    auto GeometryShadingModule::IsVisibilityShadingEnabled( const FrameGraph &graph ) const -> bool {
        // MSAA keeps the raster pass: it resolves per-sample coverage the IDs do not hold.
        return mMultisampling == renderer::rhi::Multisampling::eMsaaX1 &&
               graph.GetData<PrepassModuleInfo>().mVisibilityBufferEnabled;
    }

    auto GeometryShadingModule::RegisterVisibilityShadingPass( FrameGraph &graph, bool captureReflections ) -> void {
        MKT_BEGIN_PROFILER_NAMED();
        auto &info{ graph.GetOrCreate<GeomShadingModuleInfo>() };

        // Everything in the raster DrawParams that is not a descriptor index.
        // Matches PbrVisibilityFrame in PBR_ShadingVisibility_Comp.slang; the
        // field order keeps std430 and scalar layouts identical.
        struct PbrVisibilityFrame {
            core::u64 mScene{};
            core::u64 mCamera{};
            core::u64 mMaterials{};
            core::u64 mCluster{};
            core::u64 mLights{};
            core::u64 mPadding2{};
            core::float4 mClearColor{};
            core::float2 mGridSize1{};
            core::f32 mGridSizeZ{};
            core::u32 mClusterBufferSize{};
            core::f32 mSsaoIntensity{};
            core::u32 mActiveLightCount{};
            core::u32 mPrefilterMipLevelsAndSkybox{};
            core::f32 mScaleIblAmbient{ 1.0f };
            core::u32 mShadowRecordCount{};
            core::u32 mClearBackground{};
            core::u32 mPadding0{};
            core::u32 mPadding1{};
        };

        info.mVisibilityShadingPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "PBR_ShadingVisibility_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eCompute )
            .PushShader( "PBR_ShadingVisibility_Comp.slang", FGStageType::eCompute ) );

        info.mVisibilityShadingFrame = graph.Create( FGBufferDescription{}
            .SetName( "PBR_VisibilityFrame" )
            .SetSizeBytes( sizeof( PbrVisibilityFrame ) )
            .SetHeapType( renderer::rhi::HeapType::eDeviceLocal )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured | renderer::rhi::BufferUsageFlagsBits::CopyDest ) );

        // Plain draw state goes through a buffer: the 128-byte raster push block
        // cannot also carry the visibility-buffer bindings.
        graph.AddTask( FGTask::Transfer( "PBR_VisibilityFrame" )
            .CopyDestination( graph.GetData<GeomShadingModuleInfo>().mVisibilityShadingFrame )
            .Executes( [this]( TransferContext &ctx, core::Blackboard &blackboard ) -> void {
                const auto &cameraData{ blackboard.Get<CameraModuleInfo>() };
                const auto &prePassData{ blackboard.Get<PrepassModuleInfo>() };
                const auto &scene{ blackboard.Get<GeometrySceneInfo>() };
                const auto &shadowMapData{ blackboard.Get<ShadowMapInfo>() };

                PbrVisibilityFrame frame{
                    .mScene = ctx.GetAddress( scene.mSceneBuffer ),
                    .mCamera = ctx.GetAddress( cameraData.mCameraData ),
                    .mMaterials = ctx.GetAddress( scene.mMaterialBuffer ),
                    .mCluster = ctx.GetAddress( prePassData.mClusterBuffer ),
                    .mLights = ctx.GetAddress( prePassData.mLightsBuffer ),
                    .mClearColor = { mClearColor.mR, mClearColor.mG, mClearColor.mB, mClearColor.mA },
                    .mGridSize1 = { prePassData.mGridSize[0], prePassData.mGridSize[1] },
                    .mGridSizeZ = prePassData.mGridSize[2],
                    .mClusterBufferSize = prePassData.mClusterCount,
                    .mSsaoIntensity = mSsaoIntensity,
                    .mActiveLightCount = prePassData.mActiveLightCount,
                    .mPrefilterMipLevelsAndSkybox = ( mAtmosphereEnabled ? 8u : mPrefilterMipLevels ) |
                                                    ( mEnvironmentLightingEnabled && ( mAtmosphereEnabled || !mSkyboxMaterial.IsEmpty() ) ? 0x80000000u : 0u ),
                    .mScaleIblAmbient = mAbientScale,
                    .mShadowRecordCount = shadowMapData.mRecordCount,
                    .mClearBackground = mBackgroundType == SceneBackgroundType::eClearColor ? 1u : 0u,
                };

                // Same ray-traced lighting selection as the raster pass.
                if ( blackboard.Contains<RayTracingInfo>() ) {
                    const auto &ray{ blackboard.Get<RayTracingInfo>() };

                    if ( ray.mTraceOutputsReady && ray.mAmbientOcclusionEnabled ) {
                        frame.mSsaoIntensity = 1.0f;
                    }

                    if ( ray.mTraceOutputsReady && ( ray.mReflectionsEnabled || ray.mGlobalIlluminationEnabled ) ) {
                        frame.mPrefilterMipLevelsAndSkybox |= ( ray.mReflectionsEnabled ? 0x20000000u : 0u ) |
                                                              ( ray.mGlobalIlluminationEnabled ? 0x40000000u : 0u );
                    }
                }

                ctx.UploadValue( blackboard.Get<GeomShadingModuleInfo>().mVisibilityShadingFrame, 0, frame );
            } ) );

        {
            const auto &shadowMapData{ graph.GetData<ShadowMapInfo>() };
            const auto &cameraData{ graph.GetData<CameraModuleInfo>() };
            const auto &prePassData{ graph.GetData<PrepassModuleInfo>() };
            const auto &scene{ graph.GetData<GeometrySceneInfo>() };
            const auto &finalCompData{ graph.GetData<GeomShadingModuleInfo>() };

            auto task{ FGTask::Compute( "PBR_Radiance" ) };

            task.Reads( finalCompData.mVisibilityShadingFrame )
                .Reads( prePassData.mVisibilityTarget )
                .Reads( prePassData.mPrepassDepthTarget )
                .Writes( finalCompData.mRasterColorImage );

            if ( captureReflections ) {
                const auto &reflections{ graph.GetData<IndirectLightingModuleInfo>() };
                task.Writes( reflections.mRasterSurfaceResponse )
                    .Writes( reflections.mRasterEnvironmentSpecular );
            }

            // The pass re-fetches each pixel's triangle: scene tables plus its indices.
            UseGeometryScene( task, scene, FGPipelineStage::eComputeShader );

            for ( const auto buffer: { cameraData.mCameraData, scene.mIndexBuffer, prePassData.mClusterBuffer,
                      prePassData.mLightsBuffer, shadowMapData.mRecordsBuffer } ) {
                task.Reads( buffer );
            }

            ReadDecals( task, graph );
            ReadReflectionProbes( task, graph );

            if ( const auto *clouds{ graph.TryGetData<CloudsModuleInfo>() } ) {
                DeclareCloudShadowReads( task, *clouds );
            }

            if ( const auto *atmosphere{ graph.TryGetData<AtmosphereModuleInfo>() } ) {
                task.Reads( atmosphere->mParameters )
                    .Reads( atmosphere->mTransmittance );
            }

            for ( const auto table: graph.GetData<OpenPbrTablesInfo>().mTables ) {
                task.Reads( table );
            }

            for ( const auto texture: { finalCompData.mBrdfColorTarget,
                      finalCompData.mPrefilterCubeRT, finalCompData.mIrradianceCubeRT, finalCompData.mAtmospherePrefilter } ) {
                task.Reads( texture );
            }

            if ( const auto occlusion{ FindScreenSpaceOcclusion( graph.TryGetData<PostProcessModuleInfo>() ).mTarget }; occlusion.mHandle ) {
                task.Reads( occlusion );
            }

            if ( graph.Exists<RayTracingInfo>() ) {
                const auto &ray{ graph.GetData<RayTracingInfo>() };
                task.Reads( ray.mDirect )
                    .Reads( ray.mIndirect )
                    .Reads( ray.mAmbientOcclusion );
            }

            if ( const auto *volumes{ graph.TryGetData<VolumeModuleInfo>() } ) {
                task.Reads( volumes->mData );
            }

            // Hair shadows on surfaces.
            if ( const auto *hair{ graph.TryGetData<HairModuleInfo>() } ) {
                task.Reads( hair->Get( HairStorage::eGrooms ) )
                    .Reads( hair->Get( HairStorage::eDensity ) );
            }

            for ( const auto &map: shadowMapData.mMaps ) {
                if ( map.mHandle != 0 ) {
                    task.Reads( map );
                }
            }

            for ( const auto receiver: shadowMapData.mGrassReceiverData ) {
                if ( receiver.mHandle ) {
                    task.Reads( receiver );
                }
            }

            for ( const auto visibility: shadowMapData.mDirectionalVisibility ) {
                if ( visibility.mHandle ) {
                    task.Reads( visibility );
                }
            }

            if ( shadowMapData.mVisibilityDepth.mHandle ) {
                task.Reads( shadowMapData.mVisibilityDepth );
            }

            graph.AddTask( task.Executes( [this, captureReflections]( ComputeContext &ctx, core::Blackboard &blackboard ) -> void {
                const auto &shadowMapData{ blackboard.Get<ShadowMapInfo>() };
                const auto &prePassData{ blackboard.Get<PrepassModuleInfo>() };
                const auto &scene{ blackboard.Get<GeometrySceneInfo>() };
                auto &finalCompData{ blackboard.Get<GeomShadingModuleInfo>() };

                finalCompData.mExposure = mExposure;
                finalCompData.mGamma = mGamma;

                constexpr core::u32 kInvalidIndex{ 0xffffffffu };

                const auto occlusion{ FindScreenSpaceOcclusion( blackboard.TryGet<PostProcessModuleInfo>() ) };

                struct Parameters {
                    core::u64 mFrame{};
                    core::u32 mRayIndirect{ kInvalidIndex };
                    core::u32 mSsaoTextureID{ kInvalidIndex };
                    core::u32 mBrdfColorTargetID{};
                    core::u32 mPrefilterCubeRtID{};
                    core::u32 mIrradianceCubeRtID{};
                    core::u32 mSamplerCubeID{};
                    core::u32 mSamplerBasicID{};
                    core::u32 mRayDirect{ kInvalidIndex };
                    core::u32 mShadowInfoBufferID{};
                    core::u32 mVisibility{};
                    core::u32 mDepth{};
                    core::u32 mColor{};
                    core::u32 mSurfaceResponse{ kInvalidIndex };
                    core::u32 mEnvironmentSpecular{ kInvalidIndex };
                } parameters{
                    .mFrame = ctx.GetAddress( finalCompData.mVisibilityShadingFrame ),
                    // Match raster lighting: CORTAO's yzw channels carry a world-space bent normal.
                    .mSsaoTextureID = mEnableSsao && occlusion.mTarget.mHandle ? ctx.GetSRV( occlusion.mTarget ) |
                        ( occlusion.mBentNormals ? kAoBentNormalBit : 0u ) : kInvalidIndex,
                    .mBrdfColorTargetID = ctx.GetSRV( finalCompData.mBrdfColorTarget ),
                    .mPrefilterCubeRtID = ctx.GetSRV( mAtmosphereEnabled ? finalCompData.mAtmospherePrefilter : finalCompData.mPrefilterCubeRT ),
                    .mIrradianceCubeRtID = ctx.GetSRV( finalCompData.mIrradianceCubeRT ),
                    .mSamplerCubeID = ctx.GetSampler( finalCompData.mSkyboxCubeSampler ),
                    .mSamplerBasicID = ctx.GetSampler( scene.mMaterialSampler ),
                    .mShadowInfoBufferID = ctx.GetSRV( shadowMapData.mRecordsBuffer ),
                    .mVisibility = ctx.GetSRV( prePassData.mVisibilityTarget ),
                    .mDepth = ctx.GetSRV( prePassData.mPrepassDepthTarget ),
                    .mColor = ctx.GetUAV( finalCompData.mRasterColorImage ),
                };

                // Same ray-traced lighting selection as the raster pass.
                if ( blackboard.Contains<RayTracingInfo>() ) {
                    const auto &ray{ blackboard.Get<RayTracingInfo>() };

                    if ( ray.mTraceOutputsReady && ray.mAmbientOcclusionEnabled ) {
                        parameters.mSsaoTextureID = ctx.GetSRV( ray.mAmbientOcclusion );
                    }

                    if ( ray.mTraceOutputsReady && ray.mShadowsEnabled ) {
                        parameters.mRayDirect = ctx.GetSRV( ray.mDirect );
                    }

                    if ( ray.mTraceOutputsReady && ( ray.mReflectionsEnabled || ray.mGlobalIlluminationEnabled ) ) {
                        parameters.mRayIndirect = ctx.GetSRV( ray.mIndirect );
                    }
                }

                if ( captureReflections ) {
                    const auto &reflections{ blackboard.Get<IndirectLightingModuleInfo>() };
                    parameters.mSurfaceResponse = ctx.GetUAV( reflections.mRasterSurfaceResponse );
                    parameters.mEnvironmentSpecular = ctx.GetUAV( reflections.mRasterEnvironmentSpecular );
                }

                const auto dimensions{ InferDimensions( mResolution ) };
                const core::u32 width{ core::as<core::u32>( dimensions.first ) };
                const core::u32 height{ core::as<core::u32>( dimensions.second ) };

                ctx.Bind( finalCompData.mVisibilityShadingPipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( ( width + 7 ) / 8, ( height + 7 ) / 8, 1 );
            } ) );
        }
    }

    auto GeometryShadingModule::RegisterResolve( FrameGraph &graph, bool transparent ) -> void {
        if ( mMultisampling == renderer::rhi::Multisampling::eMsaaX1 ) {
            return;
        }

        {
            auto &info{ graph.GetOrCreate<GeomShadingModuleInfo>() };

            graph.AddTask( FGTask::Transfer( transparent ? "Shading_Transparent_MSAA_Resolve" : "Shading_MSAA_Resolve" )
                .Reads( FGPipelineStage::eResolve, info.mRasterColorImage )
                .Writes( FGPipelineStage::eResolve, info.mColorImage )
                .Executes( []( TransferContext &ctx, core::Blackboard &b ) {
                    const auto &info{ b.Get<GeomShadingModuleInfo>() };
                    ctx.Resolve( info.mRasterColorImage, info.mColorImage );
                } ) );
        }
    }

    auto GeometryShadingModule::RegisterWireframe( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        auto &info{ graph.GetOrCreate<WireframeData>() };

        auto dimensions{ InferDimensions( mResolution ) };

        // Color attachment for debugging
        auto colorImage{ FGTextureDescription{}
            .SetName( "Wireframe_ColorImage01" )
            .SetWidth( core::as<core::i32>( dimensions.first ) )
            .SetHeight( core::as<core::i32>( dimensions.second ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | 
                renderer::rhi::TextureUsageFlagsBits::ShaderResource )
            .SetFormat( renderer::rhi::Format::eRGBA8_UNORM ) };
        info.mColorImage = graph.Create( colorImage );

        auto defaultWireframePipelineBuilder{ FGPipelineDescription{}
            .SetName( "DefaultWireframe_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetPolygonMode( renderer::rhi::PolygonMode::eLines )
            .SetDepthFormat( renderer::rhi::Format::eD32 )
            .SetDepthWrite( false )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .AddColorFormat( renderer::rhi::Format::eRGBA8_UNORM )
            .PushShader( "Wireframe_Vert.slang", FGStageType::eVertex )
            .PushShader( "Wireframe_Frag.slang", FGStageType::ePixel ) };
        info.mDefaultPipeline = graph.Create( defaultWireframePipelineBuilder );

        auto outputMergeWireframePipelineBuilder{ FGPipelineDescription{}
            .SetName( "OutputMergeWireframe_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetPolygonMode( renderer::rhi::PolygonMode::eLines )
            .SetDepthFormat( renderer::rhi::Format::eD32 )
            .SetDepthWrite( false )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .AddColorFormat( renderer::rhi::Format::eRGBA16_FLOAT )
            .PushShader( "Wireframe_Vert.slang", FGStageType::eVertex )
            .PushShader( "Wireframe_Frag.slang", FGStageType::ePixel ) };
        info.mOutputMergePipeline = graph.Create( outputMergeWireframePipelineBuilder );

        // Hardware wireframe
        {
            const auto &wireframeData{ graph.GetData<WireframeData>() };
            const auto &prePassData{ graph.GetData<PrepassModuleInfo>() };
            const auto &cameraPassData{ graph.GetData<CameraModuleInfo>() };
            const auto &finalCompData{ graph.GetData<GeomShadingModuleInfo>() };

            auto task{ FGTask::Raster( "WireframePass" ) };

            task.ColorAttachment( wireframeData.mColorImage );

            task.ColorAttachment( finalCompData.mColorImage );

            task.DepthAttachment( prePassData.mPrepassDepthTarget, FGResourceAccess::eRead );

            task.Reads( FGPipelineStage::eVertexShader, cameraPassData.mCameraData );

            // Vertex path only: the final stream keeps vertex lists for every class.
            UseGeometryDraws( task, graph.GetData<GeometrySceneInfo>(), graph.GetData<GeometryViewInfo>(), GeometryStream::eFinal );

            graph.AddTask( task.Executes( [this]( RasterContext &ctx, core::Blackboard &b ) -> void {
                const auto &wireframeData{ b.Get<WireframeData>() };
                const auto &finalCompData{ b.Get<GeomShadingModuleInfo>() };
                const auto &prePassData{ b.Get<PrepassModuleInfo>() };
                const auto &cameraPassData{ b.Get<CameraModuleInfo>() };
                const auto &scene{ b.Get<GeometrySceneInfo>() };
                const auto &view{ b.Get<GeometryViewInfo>() };

                // Matches Wireframe_Vert DrawParams.
                struct DrawParams {
                    SPointer mScene{};
                    SPointer mInstances{};

                    SPointer mCameraBuffer{};
                    SPointer mPadding{};

                    core::float4 mLineColor{ .0f, .0f, .0f, 1.0f };
                } params{
                    .mCameraBuffer = ctx.GetAddress( cameraPassData.mCameraData )
                };

                const auto addresses{ GetGeometryAddresses( ctx, scene, view, GeometryStream::eFinal ) };

                const auto dimensions{ InferDimensions( mResolution ) };
                const auto drawWireframe{ [&]( FGTextureHandle target, FGPipelineHandle pipeline, renderer::rhi::LoadOp loadOp ) {
                    auto graphicsState{ RenderBeginDescription{}
                        .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( dimensions.first ), core::as<core::i32>( dimensions.second ) } )
                        .AddDepthTarget( prePassData.mPrepassDepthTarget, renderer::rhi::LoadOp::eLoad )
                        .AddRenderTarget( target, renderer::rhi::kColorWhite, loadOp ) };
                    ctx.BeginRender( graphicsState );

                    ctx.SetViewport( renderer::rhi::ViewportState{}
                            .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<core::f32>( dimensions.first ),
                                core::as<core::f32>( dimensions.second ) ) ) );

                    ctx.SetLineWidth( 1.0f );

                    for ( const auto geometryClass: { GeometryClass::eOpaque, GeometryClass::eMask, GeometryClass::eBlend } ) {
                        RecordGeometryClass( ctx, scene, view, addresses, GeometryStream::eFinal, geometryClass,
                            GeometryPipelines{ .mVertex = pipeline }, params );
                    }

                    ctx.EndRender();
                } };

                // Keep the selectable wireframe image current even while the
                // polygon-complexity overlay also draws into the shaded image.
                drawWireframe( wireframeData.mColorImage, wireframeData.mDefaultPipeline, renderer::rhi::LoadOp::eClear );

                if ( mMergeWireframeToFinalImage ) {
                    drawWireframe( finalCompData.mColorImage, wireframeData.mOutputMergePipeline, renderer::rhi::LoadOp::eLoad );
                }
            } ) );
        }
    }
}// namespace mikoto::renderer
