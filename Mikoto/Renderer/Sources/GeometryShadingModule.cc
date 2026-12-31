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
#include <Renderer/ForwardRenderer/Passes/AirModule.hh>
#include <Renderer/ForwardRenderer/Passes/AmbientLightModule.hh>
#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/DecalModule.hh>
#include <Renderer/ForwardRenderer/Passes/WeatherModule.hh>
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
#include <Renderer/ForwardRenderer/Passes/SurfaceModule.hh>
#include <Renderer/ForwardRenderer/Passes/TransparencyModule.hh>
#include <Renderer/ForwardRenderer/Passes/VolumeModule.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    using namespace mikoto::scene;

    // Samplers limit every texture they read. Cubes of very different sizes share the one for the sky, the atmosphere's
    // small one among them, so it leaves them all their mips.
    static constexpr core::f32 kEveryMip{ 32.0f };

    // The atmosphere's reflections: a small cube with its complete mip chain.
    static constexpr core::u32 kAtmospherePrefilterSize{ 128 };
    static constexpr core::u32 kAtmospherePrefilterMips{ 8 };

    // The lists of tiles, as in base/LightingPass.slang.
    static constexpr core::u32 kLightingBase{ 0 };
    static constexpr core::u32 kLightingLayered{ 1 };
    static constexpr core::u32 kLightingStylized{ 2 };
    static constexpr core::u32 kLightingAnime{ 3 };
    static constexpr core::u32 kLightingShared{ 4 };
    static constexpr core::u32 kLightingKindCount{ 5 };

    // The shading rate's flags, as in base/ShadingRate.slang.
    static constexpr core::u32 kRateEnabledBit{ 1u << 0 };
    static constexpr core::u32 kRateHistoryBit{ 1u << 1 };
    static constexpr core::u32 kRateOffsetShift{ 2 };
    static constexpr core::u32 kRatePixels{ 4 };

    // The pass that sorts belongs to no list.
    static constexpr core::u32 kEveryLightingTile{ ~0u };

    // Ray-traced direct light, with kRayDirectWithoutSunsBit of base/PbrShading.slang.
    static auto GetRayDirect( PassContext &context, const RayTracingInfo &rays ) -> core::u32 {
        constexpr core::u32 kWithoutSuns{ 1u << 30 };
        return context.GetSRV( rays.mDirect ) | ( rays.mIsDirectWithoutSuns ? kWithoutSuns : 0u );
    }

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

    // kPbrSoftGlintsBit in base/PbrShading.slang.
    static constexpr core::u32 kSoftGlintsBit{ 1u << 24 };

    auto GeometryShadingModule::SetColorStorageRequired( bool required ) -> void {
        mColorStorageRequired = required;
    }

    auto GeometryShadingModule::SetGlintsSoftened( const bool enabled ) -> void {
        mAreGlintsSoftened = enabled;
    }

    auto GeometryShadingModule::SetSharesLight( const bool enabled, const bool isAveraged ) -> void {
        mSharesLight = enabled;
        mIsRateAveraged = isAveraged;
    }

    auto GeometryShadingModule::SetOutlinesEnabled( const bool enabled ) -> void {
        mHasOutlines = enabled;
    }

    auto GeometryShadingModule::ResetHistory() -> void {
        mHasLastRates = false;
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

        graph.AddTask( FGTask::Raster( "IrradiancePass", kSkyPassGroup )
            .ColorAttachment( info.mIrradianceCubeRT )
            .Reads( info.mSkyboxCubeRT )
            .Reads( info.mAtmosphereCube )
            .Reads( FGPipelineStage::eVertexShader, info.mBoxVertexBuffer )
            .Reads( FGPipelineStage::eVertexShader, info.mBoxIndexBuffer )
            .RunsWhenWoken()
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

    auto GeometryShadingModule::RegisterSkyboxGeometryUpload( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();
        auto &info{ graph.GetOrCreate<GeomShadingModuleInfo>() };

        mBoxModel = asset::AssetRegistryService::Get()->LoadNow<asset::Model>( "Resources/Shapes/box/Box.gltf" ).Get();

        const auto &box{ mBoxModel->GetMeshNode( 0 ).GetRenderData() };
        info.mBoxVerticesCount = box->GetVertexCount();
        info.mBoxIndicesCount = box->GetIndices().size();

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

        graph.AddTask( FGTask::Transfer( "GeometryShadingBox_Upload", kSkyPassGroup )
            .CopyDestination( info.mBoxVertexBuffer )
            .CopyDestination( info.mBoxIndexBuffer )
            .RunsOnce()
            .Executes( [box]( TransferContext &ctx, core::Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<GeomShadingModuleInfo>() };
                const auto vertices{ box->GetVertices() };
                const auto indices{ box->GetIndices() };

                ctx.Upload( data.mBoxVertexBuffer, 0, vertices.data(), vertices.size() * sizeof( vertices.front() ) );
                ctx.Upload( data.mBoxIndexBuffer, 0, indices.data(), indices.size_bytes() );
            } ) );
    }

    auto GeometryShadingModule::RegisterPrefilter( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        auto &info{ graph.GetOrCreate<GeomShadingModuleInfo>() };

        auto iblSampler{ FGSamplerDescription{}
            .SetName( "IBLCubeSampler_Sampler01" )
            .SetMipLevels( kEveryMip )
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
            .SetFormat( info.mLightFormat ) };// For HDR values
        info.mPrefilterCubeRT = graph.Create( colorImage );

        // A smooth, disk-free atmosphere does not need the panorama's 1024
        // resolution or 1024 samples. Keep a smaller complete mip chain for
        // interactive sun edits without changing imported-environment quality.
        colorImage
            .SetName( "Atmosphere_PrefilterCube" )
            .SetWidth( kAtmospherePrefilterSize )
            .SetHeight( kAtmospherePrefilterSize )
            .SetMipCount( kAtmospherePrefilterMips );
        info.mAtmospherePrefilter = graph.Create( colorImage );

        auto pipelineBuilder{ FGPipelineDescription{}
            .SetName( "Prefilter_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .AddColorFormat( info.mLightFormat )
            .PushShader( "Prefilter_Vert.slang", FGStageType::eVertex )
            .PushShader( "Prefilter_Frag.slang", FGStageType::ePixel ) };
        info.mPrefilterPipeline = graph.Create( pipelineBuilder );

        graph.AddTask( FGTask::Raster( "PrefilterPass", kSkyPassGroup )
            .ColorAttachment( info.mPrefilterCubeRT )
            .ColorAttachment( info.mAtmospherePrefilter )
            .Reads( info.mSkyboxCubeRT )
            .Reads( info.mAtmosphereCube )
            .Reads( FGPipelineStage::eVertexShader, info.mBoxVertexBuffer )
            .Reads( FGPipelineStage::eVertexShader, info.mBoxIndexBuffer )
            .RunsWhenWoken()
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

                const core::u32 mipCount{ mAtmosphereEnabled ? kAtmospherePrefilterMips : mPrefilterMipLevels };
                const core::u32 dimension{ mAtmosphereEnabled ? kAtmospherePrefilterSize : mPrefilterDimensions };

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

        graph.AddTask( FGTask::Raster( "BRDFLut", kTablePassGroup )
            .ColorAttachment( info.mBrdfColorTarget )
            .RunsOnce()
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

    auto GeometryShadingModule::SetAmbientScale( core::f32 ambient ) -> void {
        MKT_BEGIN_PROFILER();
        mAbientScale = ambient;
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
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | renderer::rhi::TextureUsageFlagsBits::ShaderResource | 
                renderer::rhi::TextureUsageFlagsBits::CopyDest )
            .SetFormat( renderer::rhi::Format::eRGBA32_FLOAT ) };// For HDR values
        info.mSkyboxCubeRT = graph.Create( skyboxCube );
        info.mAtmosphereCube = graph.GetOrCreate<AtmosphereModuleInfo>().mEnvironmentCube;

        info.mSkyboxGraph = graph.Create( FGBufferDescription{}
            .SetName( "Skybox_MaterialGraph" )
            .SetSizeBytes( sizeof( material::MaterialGraphBinding ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );

        graph.AddTask( FGTask::Transfer( "Skybox_MaterialGraphUpload", kSkyPassGroup )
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

        graph.AddTask( FGTask::Raster( "SkyboxProjection", kSkyPassGroup )
            .Reads( info.mSkyboxGraph )
            .ColorAttachment( info.mSkyboxCubeRT )
            .Reads( FGPipelineStage::eVertexShader, info.mBoxVertexBuffer )
            .Reads( FGPipelineStage::eVertexShader, info.mBoxIndexBuffer )
            .RunsWhenWoken()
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

        graph.AddTask( FGTask::Raster( "SkyboxProjection_Graphics", kSkyPassGroup )
            .Reads( info.mSkyboxGraph )
            .ColorAttachment( info.mSkyboxCubeRT )
            .RunsWhenWoken()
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
        MKT_BEGIN_PROFILER();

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
            graph.AddTask( FGTask::Raster( renderName, kSkyPassGroup )
                .Reads( cube )
                .ColorAttachment( scratch )
                .RunsWhenWoken()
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

            const auto copyName{ string::Format( "SkyboxMipmaps_Mip{}_Copy", mip ) };
            graph.AddTask( FGTask::Transfer( copyName, kSkyPassGroup )
                .CopySource( scratch )
                .CopyDestination( cube )
                .RunsWhenWoken()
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
                renderer::rhi::TextureUsageFlagsBits::ShaderResource | 
                renderer::rhi::TextureUsageFlagsBits::CopyDest | renderer::rhi::TextureUsageFlagsBits::CopySource )
            .SetFormat( info.mLightFormat ) };// Will support HDR values

        // Deferred lighting, the resolve of multisampling and temporal anti-aliasing write it from a compute shader.
        if ( IsDeferred( graph ) || mMultisampling != rhi::Multisampling::eMsaaX1 || mColorStorageRequired ) {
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
                .SetFormat( info.mLightFormat )
                .SetMultisampling( mMultisampling )
                .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | renderer::rhi::TextureUsageFlagsBits::ShaderResource |
                               renderer::rhi::TextureUsageFlagsBits::CopySource ) );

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
            .AddColorFormat( info.mLightFormat )
            .PushShader( "Skybox_Vert.slang", FGStageType::eVertex )
            .PushShader( "Skybox_Frag.slang", FGStageType::ePixel ) };
        info.mSkyboxRenderPipeline = graph.Create( pipelineBuilder );

        auto task{ FGTask::Raster( "SkyboxRender", kSkyPassGroup ) };

        const CameraModuleInfo &cameraData{ graph.GetData<CameraModuleInfo>() };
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
        const auto specular{ texture( "Subsurface_Specular", graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat ) };
        const auto ambient{ texture( "Subsurface_Ambient", graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat ) };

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
            .AddColorFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .PushShader( "StylizedContour_Vert.slang", FGStageType::eVertex )
            .PushShader( "StylizedContour_Frag.slang", FGStageType::ePixel ) ) };

        auto task{ FGTask::Raster( "Stylized_Contours", kPassGroup ) };
        UseGeometryDraws( task, scene, graph.GetData<GeometryViewInfo>(), GeometryStream::eFinal );

        task.Reads( scene.mMaterialBuffer )
            .Reads( FGPipelineStage::eVertexShader, graph.GetData<CameraModuleInfo>().mCameraData );

        const auto &lighting{ graph.GetData<GeomShadingModuleInfo>() };
        task.DepthAttachment( lighting.mRasterDepthImage, FGResourceAccess::eRead )
            .ColorAttachment( lighting.mRasterColorImage );

        graph.AddTask( task.RunsWhen( [this, &graph] { return mHasOutlines && graph.GetData<GeometrySceneInfo>().mHasStylizedContours; } )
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

    auto GeometryShadingModule::RegisterContours( FrameGraph &graph, bool rasterLighting ) -> void {
        if ( rasterLighting ) {
            RegisterShading( graph, false, false, true );
        }
        else {
            RegisterContourShell( graph );
        }

        RegisterCreases( graph );
        RegisterAnimeEdges( graph );
    }

    auto GeometryShadingModule::RegisterCreases( FrameGraph &graph ) -> void {
        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };
        const auto mask{ prepass.mGBufferContourTarget };
        const auto normal{ prepass.mGBufferNormalTarget };
        const auto distance{ prepass.mGBufferDistanceTarget };
        const auto color{ prepass.mGBufferColorTarget };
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
            .AddColorFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .PushShader( "ThumbnailFullscreen_Vert.slang", FGStageType::eVertex )
            .PushShader( "StylizedCrease_Frag.slang", FGStageType::ePixel ) ) };

        auto task{ FGTask::Raster( "Stylized_Creases", kPassGroup ) };

        for ( auto texture: { mask, normal, distance, color } ) {
            task.Reads( texture );
        }

        task.Reads( camera )
            .ColorAttachment( target );

        graph.AddTask( task.RunsWhen( [this, &graph] { return mHasOutlines && graph.GetData<GeometrySceneInfo>().mHasStylizedContours; } )
            .Executes( [=, this]( RasterContext &ctx, core::Blackboard &blackboard ) {
            struct Parameters {
                SPointer mCamera{};
                core::u32 mMask{};
                core::u32 mNormal{};
                core::u32 mDistance{};
                core::u32 mWidth{};
                core::u32 mHeight{};
                core::u32 mColor{};
            } params{
                .mCamera = ctx.GetAddress( camera ),
                .mMask = ctx.GetSRV( mask ),
                .mNormal = ctx.GetSRV( normal ),
                .mDistance = ctx.GetSRV( distance ),
                .mWidth = width,
                .mHeight = height,
                .mColor = ctx.GetSRV( color ),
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

    // The outline and the edge light of drawn characters, multiplied with the picture.
    auto GeometryShadingModule::RegisterAnimeEdges( FrameGraph &graph ) -> void {
        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };
        const auto outline{ prepass.mGBufferContourTarget };
        const auto color{ prepass.mGBufferColorTarget };
        const auto normal{ prepass.mGBufferNormalTarget };
        const auto distance{ prepass.mGBufferDistanceTarget };
        const auto target{ graph.GetData<GeomShadingModuleInfo>().mRasterColorImage };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };

        const rhi::BlendState multiplied{
            .mSrcColorFactor = rhi::BlendFactor::eZero,
            .mDstColorFactor = rhi::BlendFactor::eSrcColor,
            .mSrcAlphaFactor = rhi::BlendFactor::eZero,
            .mDstAlphaFactor = rhi::BlendFactor::eOne,
        };

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Anime_Edges_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( true )
            .SetAlphaBlendState( multiplied )
            .SetMultisampling( mMultisampling )
            .AddColorFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .PushShader( "ThumbnailFullscreen_Vert.slang", FGStageType::eVertex )
            .PushShader( "AnimeEdges_Frag.slang", FGStageType::ePixel ) ) };

        auto task{ FGTask::Raster( "Anime_Edges", kPassGroup ) };

        for ( const auto texture: { outline, color, normal, distance } ) {
            task.Reads( texture );
        }

        task.Reads( camera )
            .ColorAttachment( target );

        graph.AddTask( task.RunsWhen( [&graph] { return graph.GetData<GeometrySceneInfo>().mHasAnime; } )
            .Executes( [=, this]( RasterContext &context, core::Blackboard & ) {
            // Matches Parameters in AnimeEdges_Frag.slang.
            struct Parameters {
                SPointer mCamera{};
                core::u32 mOutline{};
                core::u32 mColor{};
                core::u32 mNormal{};
                core::u32 mDistance{};
                core::u32 mHasOutlines{};
                core::u32 mPadding{};
            };

            const auto [width, height]{ InferDimensions( mResolution ) };
            context.BeginRender( RenderBeginDescription{}
                .SetRenderArea( rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
                .AddRenderTarget( target, rhi::Color{}, rhi::LoadOp::eLoad ) );
            context.SetViewport( rhi::ViewportState{}
                .AddViewportAndScissorRect( rhi::Viewport{ core::as<core::f32>( width ), core::as<core::f32>( height ) } ) );
            context.Bind( pipeline );
            context.SetParameters( Parameters{
                .mCamera = context.GetAddress( camera ),
                .mOutline = context.GetSRV( outline ),
                .mColor = context.GetSRV( color ),
                .mNormal = context.GetSRV( normal ),
                .mDistance = context.GetSRV( distance ),
                .mHasOutlines = mHasOutlines ? 1u : 0u,
            } );
            context.Draw( 3 );
            context.EndRender();
        } ) );
    }

    auto GeometryShadingModule::RegisterBehindHair( FrameGraph &graph ) -> void {
        const auto [width, height]{ InferDimensions( mResolution ) };
        auto &info{ graph.GetOrCreate<GeomShadingModuleInfo>() };

        const auto create{ [&, width, height]( const core::cstr name, const rhi::Format format, const rhi::TextureUsageFlags usage ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( core::as<core::i32>( width ) )
                .SetHeight( core::as<core::i32>( height ) )
                .SetDimensions( rhi::TextureDimension::eTexture2D )
                .SetFormat( format )
                .SetUsage( usage ) );
        } };

        info.mBehindHairColor = create( "Anime_BehindHair_Color", rhi::Format::eRGBA16_FLOAT, rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource );
        info.mBehindHairDepth = create( "Anime_BehindHair_Depth", rhi::Format::eD32, rhi::TextureUsageFlagsBits::DepthTarget );
        RegisterShadingPass( graph, ShadingPass{ .mBehindHair = true } );

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Anime_BehindHairBlend_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( true )
            .SetMultisampling( mMultisampling )
            .AddColorFormat( info.mLightFormat )
            .PushShader( "ThumbnailFullscreen_Vert.slang", FGStageType::eVertex )
            .PushShader( "AnimeBehindHairBlend_Frag.slang", FGStageType::ePixel ) ) };

        const auto layer{ info.mBehindHairColor };
        const auto target{ info.mRasterColorImage };

        graph.AddTask( FGTask::Raster( "Anime_BehindHairBlend", kPassGroup )
            .Reads( layer )
            .ColorAttachment( target )
            .RunsWhen( [&graph] {
                const auto *draws{ graph.GetData<GeometrySceneInfo>().mBehindHairDraws };
                return draws && !draws->empty();
            } )
            .Executes( [=]( RasterContext &context, core::Blackboard & ) {
            // Matches Parameters in AnimeBehindHairBlend_Frag.slang.
            struct Parameters {
                core::u32 mLayer{};
            };

            context.BeginRender( RenderBeginDescription{}
                .SetRenderArea( rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
                .AddRenderTarget( target, rhi::Color{}, rhi::LoadOp::eLoad ) );
            context.SetViewport( rhi::ViewportState{}
                .AddViewportAndScissorRect( rhi::Viewport{ core::as<core::f32>( width ), core::as<core::f32>( height ) } ) );
            context.Bind( pipeline );
            context.SetParameters( Parameters{ .mLayer = context.GetSRV( layer ) } );
            context.Draw( 3 );
            context.EndRender();
        } ) );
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
        const bool behindHair{ pass.mBehindHair };
        const auto layer{ pass.mRefraction };
        const bool refraction{ layer.mFrame.mHandle != 0 };

        // Resources:
        // https://github.khronos.org/Vulkan-Site/tutorial/latest/Building_a_Simple_Engine/Lighting_Materials/04_lighting_implementation.html

        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        auto &info{ graph.GetOrCreate<GeomShadingModuleInfo>() };
        const bool captureReflections{ !refraction && !transparent && !subsurface && !contour && !behindHair && graph.Exists<IndirectLightingModuleInfo>() };

        // The clipped capture needs geometry hidden by the main view and its guard band: it
        // draws its own GPU-culled view of the camera table. Contours and captures use the
        // vertex path; everything else follows the scene ( task + mesh for opaque and mask ).
        const bool useMeshShaders{ scene.mUseMeshShaders && !refraction && !contour && !behindHair };

        // The materials are worked out already: light them, instead of drawing the scene again.
        if ( !refraction && !contour && !behindHair && !transparent && !subsurface && IsDeferred( graph ) ) {
            RegisterDeferredLighting( graph, captureReflections );
            return;
        }

        // Cut-out materials cover part of a pixel's samples at their edges.
        const bool alphaToCoverage{ mMultisampling != rhi::Multisampling::eMsaaX1 && !refraction && !contour && !behindHair && !transparent && !subsurface };

        const eastl::string pipelineName{ refraction ? string::Format( "WaterRefraction_PBR_{}", pass.mRefractionIndex ) : contour ? "Stylized_Contours_Pipeline"
                                                                                                    : behindHair ? "Anime_BehindHair_Pipeline"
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
            .SetMultisampling( refraction || subsurface || behindHair || afterDepthOfField ? renderer::rhi::Multisampling::eMsaaX1 : mMultisampling )
            .SetAlphaToCoverage( alphaToCoverage )
            .SetDepthFormat( renderer::rhi::Format::eD32 )
            .AddColorFormat( subsurface || orderIndependent ? renderer::rhi::Format::eRGBA32_FLOAT : behindHair ? renderer::rhi::Format::eRGBA16_FLOAT : info.mLightFormat )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthWrite( refraction || behindHair || ( !subsurface && !contour && !transparent && mMultisampling != renderer::rhi::Multisampling::eMsaaX1 ) )
            .SetDepthTest( true )
            .PushShader( contour ? "StylizedContour_Frag.slang" : behindHair ? "AnimeBehindHair_Frag.slang" : subsurface       ? "SubsurfaceLighting_Frag.slang"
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
            pipelineBuilder.AddColorFormat( info.mLightFormat )
                .AddColorFormat( info.mLightFormat )
                .AddColorFormat( renderer::rhi::Format::eRGBA32_FLOAT );
        }

        if ( captureReflections ) {
            pipelineBuilder.AddColorFormat( rhi::Format::eRGBA16_FLOAT )
                .AddColorFormat( info.mLightFormat );
        }

        const auto *vertexShader{ contour ? "StylizedContour_Vert.slang" : behindHair ? "AnimeBehindHair_Vert.slang" : "PBR_Shading_Vert.slang" };
        GeometryPipelines pipelines{};

        if ( useMeshShaders ) {
            pipelines = CreateGeometryPipelines( graph, scene, pipelineName.c_str(), pipelineBuilder, vertexShader, "PBR_Shading_TaskMesh.slang" );
        }
        else {
            pipelineBuilder.PushShader( vertexShader, FGStageType::eVertex );
            pipelines.mVertex = graph.Create( pipelineBuilder );
        }

        if ( !refraction && !contour && !behindHair && !transparent && !subsurface ) {
            info.mShadingPipeline = pipelines.mVertex;
        }

        const auto &shadowMapData{ graph.GetData<ShadowMapInfo>() };
        const auto &cameraData{ graph.GetData<CameraModuleInfo>() };
        const auto &prePassData{ graph.GetData<PrepassModuleInfo>() };

        auto task{ FGTask::Raster( refraction ? string::Format( "WaterRefraction_Meshes_{}", pass.mRefractionIndex ).c_str() : contour ? "Stylized_Contours" : behindHair ? "Anime_BehindHair" : subsurface ? "Subsurface_Lighting" : orderIndependent ? "PBR_TransparencyOit" : afterDepthOfField ? "PBR_AfterDepthOfField" : transparent ? "PBR_Transparency" : "PBR_Radiance", refraction ? kRefractionPassGroup : transparent ? kTransparentPassGroup : kPassGroup ) };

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

        if ( behindHair ) {
            task.Reads( prePassData.mGBufferColorTarget )
                .Reads( prePassData.mGBufferDistanceTarget );
        }

        ReadLights( task, graph );
        ReadDecals( task, graph );
        ReadWeather( task, graph );
        ReadReflectionProbes( task, graph );
        ReadAmbientLight( task, graph );

        ReadAirShadow( task, graph );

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
            task.ColorAttachment( refraction ? layer.mColor : behindHair ? info.mBehindHairColor : subsurface ? graph.GetData<SubsurfaceScatteringInfo>().mDiffuse
                                                                 : afterDepthOfField ? graph.GetData<DepthOfFieldModuleInfo>().mColor
                                                                                     : info.mRasterColorImage );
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

        task.Uses( FGPipelineStage::eDepthTarget, refraction ? layer.mDepth : behindHair ? info.mBehindHairDepth : subsurface || afterDepthOfField ? prePassData.mPrepassDepthTarget : info.mRasterDepthImage, !refraction && !behindHair && ( subsurface || contour || transparent || mMultisampling == renderer::rhi::Multisampling::eMsaaX1 ) ? FGResourceAccess::eRead : FGResourceAccess::eWrite );

        for ( const auto table: graph.GetData<OpenPbrTablesInfo>().mTables ) {
            task.Reads( table );
        }

        task.Reads( info.mBrdfColorTarget )
            .Reads( info.mPrefilterCubeRT )
            .Reads( info.mIrradianceCubeRT )
            .Reads( info.mAtmospherePrefilter );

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

        // Hair shadows on surfaces.
        if ( const auto *hair{ graph.TryGetData<HairModuleInfo>() } ) {
            task.Reads( hair->Get( HairStorage::eGrooms ) )
                .Reads( hair->Get( HairStorage::eDensity ) );
        }

        if ( transparent ) {
            ReadAirLight( task, graph );
        }

        ReadShadowMaps( task, shadowMapData );

        ReadSunLayers( task, shadowMapData );

        if ( const auto *hair{ graph.TryGetData<HairOpacityInfo>() } ) {
            hair->DeclareReads( task );
        }

        // The transparent pass only adds to what others cleared, so it needs a mesh that blends.
        task.RunsWhen( [this, &graph, transparent, contour, behindHair, afterDepthOfField] {
            const auto &scene{ graph.GetData<GeometrySceneInfo>() };

            if ( behindHair && ( !scene.mBehindHairDraws || scene.mBehindHairDraws->empty() ) ) {
                return false;
            }

            return ( !contour || ( mHasOutlines && scene.mHasStylizedContours ) ) && ( !afterDepthOfField || scene.mHasAfterDepthOfField ) &&
                   ( !transparent || HasGeometryClass( scene, GeometryClass::eBlend ) );
        } );

        graph.AddTask( task.Executes( [this, pipelines, alphaToCoverage, transparent, orderIndependent, afterDepthOfField, subsurface, contour, behindHair, captureReflections, refraction, layer]( RasterContext &ctx, core::Blackboard &blackboard ) -> void {
            const auto &scene{ blackboard.Get<GeometrySceneInfo>() };

            // The view of blur amounts stays bare.
            if ( afterDepthOfField && blackboard.Get<DepthOfFieldModuleInfo>().mVisualized ) {
                return;
            }

            const auto &shadowMapData{ blackboard.Get<ShadowMapInfo>() };
            const auto &cameraData{ blackboard.Get<CameraModuleInfo>() };
            const auto &prePassData{ blackboard.Get<PrepassModuleInfo>() };
            auto &finalCompData{ blackboard.Get<GeomShadingModuleInfo>() };

            // Matches PBR_Shading_Vert / _TaskMesh / _Frag DrawParams.
            const auto occlusion{ FindScreenSpaceOcclusion( blackboard.TryGet<PostProcessModuleInfo>() ) };

            struct DrawParams {
                SPointer mScene{};
                SPointer mInstances{};
                SPointer mCameraBuffer{};

                SPointer mMaterialsBuffer{};

                core::u32 mRayIndirect{ 0xffffffffu };
                core::f32 mSsaoIntensity{};

                core::u32 mSsaoTextureID{};

                core::u32 mBrdfColorTargetID{};
                core::u32 mPrefilterCubeRtID{};
                core::u32 mIrradianceCubeRtID{};

                core::u32 mSamplerCubeID{};
                core::u32 mSamplerBasicID{};

                // Low 25 bits: mip count; bit 25: alpha to coverage; bit 26: after depth of field; bit 27: water capture; bit 28: transparency;
                // bits 29/30: RT specular/diffuse;
                // bit 31: environment lighting enabled. Keep 128-byte ABI.
                core::u32 mPrefilterMipLevelsAndSkybox{};
                core::f32 mScaleIblAmbient{ 1.0f };

                core::u32 mRayDirect{ 0xffffffffu };

                core::u32 mShadowInfoBufferID{};
                core::u32 mShadowRecordCount{};
                core::u32 mDrawSlot{};
            } params{
                .mCameraBuffer = refraction ? ctx.GetAddress( layer.mFrame ) + sizeof( core::float4 ) : ctx.GetAddress( cameraData.mCameraData ),

                .mMaterialsBuffer = ctx.GetAddress( scene.mMaterialBuffer ),

                .mSsaoIntensity = mSsaoIntensity,

                .mSsaoTextureID = mEnableSsao && occlusion.mTarget.mHandle && !transparent && !refraction ? ctx.GetSRV( occlusion.mTarget ) |
                    ( occlusion.mBentNormals ? kAoBentNormalBit : 0u ) : 0xFFFFFFFFu,

                .mBrdfColorTargetID = ctx.GetSRV( finalCompData.mBrdfColorTarget ),
                .mPrefilterCubeRtID = ctx.GetSRV( mAtmosphereEnabled ? finalCompData.mAtmospherePrefilter : finalCompData.mPrefilterCubeRT ),
                .mIrradianceCubeRtID = ctx.GetSRV( finalCompData.mIrradianceCubeRT ),

                .mSamplerCubeID = ctx.GetSampler( finalCompData.mSkyboxCubeSampler ),
                .mSamplerBasicID = ctx.GetSampler( scene.mMaterialSampler ),

                .mPrefilterMipLevelsAndSkybox = ( mAtmosphereEnabled ? kAtmospherePrefilterMips : mPrefilterMipLevels ) |
                                                ( mAreGlintsSoftened ? kSoftGlintsBit : 0u ) |
                                                ( mAtmosphereEnabled || !mSkyboxMaterial.IsEmpty() ? 0x80000000u : 0u ),
                .mScaleIblAmbient = mAbientScale,
                // Camera clear flags control the visible background only.
                // An environment still lights/reflects on objects over a solid color.
                .mShadowInfoBufferID = ctx.GetSRV( shadowMapData.mRecordsBuffer ),
                .mShadowRecordCount = shadowMapData.mRecordCount
            };

            // In the place of ray-traced light, which has no part in it.
            if ( behindHair ) {
                params.mRayIndirect = ctx.GetSRV( prePassData.mGBufferColorTarget );
                params.mRayDirect = ctx.GetSRV( prePassData.mGBufferDistanceTarget );
            }

            if ( !refraction && !behindHair && !transparent && blackboard.Contains<RayTracingInfo>() ) {
                const auto &ray{ blackboard.Get<RayTracingInfo>() };

                if ( ray.mTraceOutputsReady && ray.mAmbientOcclusionEnabled ) {
                    // PBRT's visibility estimate replaces SSAO for IBL; transport GI stays untouched.
                    params.mSsaoTextureID = ctx.GetSRV( ray.mAmbientOcclusion );
                    params.mSsaoIntensity = 1.0f;
                }

                if ( ray.mTraceOutputsReady && ray.mShadowsEnabled ) {
                    params.mRayDirect = GetRayDirect( ctx, ray );
                }

                if ( ray.mTraceOutputsReady && ( ray.mReflectionsEnabled || ray.mGlobalIlluminationEnabled || ray.mAreLampsSampled ) ) {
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
            constexpr core::u32 kAlphaToCoverage{ 1u << 25 };

            if ( alphaToCoverage ) {
                params.mPrefilterMipLevelsAndSkybox |= kAlphaToCoverage;
            }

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

            if ( !refraction && !behindHair && !subsurface && ( contour || transparent || mBackgroundType != SceneBackgroundType::eClearColor ) ) {
                colorLoadOp = renderer::rhi::LoadOp::eLoad;
            }

            auto dimensions{ InferDimensions( mResolution ) };
            if ( refraction ) {
                dimensions.first = core::as<core::f32>( layer.mWidth );
                dimensions.second = core::as<core::f32>( layer.mHeight );
            }
            auto graphicsState{ RenderBeginDescription{}
                .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( dimensions.first ), core::as<core::i32>( dimensions.second ) } )
                .AddDepthTarget( refraction ? layer.mDepth : behindHair ? finalCompData.mBehindHairDepth : subsurface || afterDepthOfField ? prePassData.mPrepassDepthTarget : finalCompData.mRasterDepthImage,
                    refraction || behindHair ? rhi::LoadOp::eClear : rhi::LoadOp::eLoad ) };

            if ( orderIndependent ) {
                // Cleared by TransparencyModule::RegisterClear; hair and particles add to them too.
                const auto &transparency{ blackboard.Get<TransparencyModuleInfo>() };
                graphicsState.AddRenderTarget( transparency.mAccumulation, renderer::rhi::Color{ 0, 0, 0, 0 }, rhi::LoadOp::eLoad )
                    .AddRenderTarget( transparency.mExtinctionTarget, renderer::rhi::Color{ 0, 0, 0, 0 }, rhi::LoadOp::eLoad );
            }
            else {
                graphicsState.AddRenderTarget( refraction ? layer.mColor : behindHair ? finalCompData.mBehindHairColor : subsurface ? blackboard.Get<SubsurfaceScatteringInfo>().mDiffuse
                                                                     : afterDepthOfField ? blackboard.Get<DepthOfFieldModuleInfo>().mColor
                                                                                         : finalCompData.mRasterColorImage,
                    refraction || behindHair || subsurface ? renderer::rhi::Color{ 0, 0, 0, 0 } : mClearColor, colorLoadOp );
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
            else if ( behindHair ) {
                params.mScene = ctx.GetAddress( scene.mSceneBuffer );
                ctx.Bind( pipelines.mVertex );
                ctx.BindIndexBuffer( scene.mIndexBuffer );

                for ( const auto &draw: *scene.mBehindHairDraws ) {
                    params.mDrawSlot = draw.mSlot;
                    ctx.SetParameters( params );
                    ctx.DrawIndexed( draw.mIndexCount, 1, draw.mFirstIndex );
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

    auto GeometryShadingModule::RegisterDeferredLighting( FrameGraph &graph, const bool captureReflections ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        const auto size{ rhi::GetRenderDimensions( mResolution ) };
        const auto tiles{ ( size + SurfaceTiles::kTileSize - 1u ) / SurfaceTiles::kTileSize };
        const auto createTileImage{ [&]( const core::cstr name, const rhi::Format format ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( tiles.x )
                .SetHeight( tiles.y )
                .SetDimensions( rhi::TextureDimension::eTexture2D )
                .SetFormat( format )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) );
        } };

        mHasLastRates = false;
        mRateChange = createTileImage( "ShadingRate_Change", rhi::Format::eR8_UNORM );
        graph.GetOrCreate<GeomShadingModuleInfo>().mShadingRates = createTileImage( "ShadingRate_Rates", rhi::Format::eRG8_UNORM );

        mLightingTiles.CreateResources( graph, "Lighting", kLightingKindCount, size );
        RegisterLightingFrame( graph );

        RegisterLightingStage( graph, "Lighting_Sort", "LightingSort_Comp.slang", kEveryLightingTile, captureReflections );
        RegisterLightingStage( graph, "Lighting_Base", "LightingBase_Comp.slang", kLightingBase, captureReflections );
        RegisterLightingStage( graph, "Lighting_Layered", "LightingLayered_Comp.slang", kLightingLayered, captureReflections );
        RegisterLightingStage( graph, "Lighting_Stylized", "LightingStylized_Comp.slang", kLightingStylized, captureReflections );
        RegisterLightingStage( graph, "Lighting_Anime", "LightingAnime_Comp.slang", kLightingAnime, captureReflections );
        RegisterLightingStage( graph, "Lighting_Shared", "LightingShared_Comp.slang", kLightingShared, captureReflections );
        RegisterRateMeasure( graph );
    }

    // How much the light differed in each tile, for the next frame.
    auto GeometryShadingModule::RegisterRateMeasure( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "ShadingRate_Measure" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "ShadingRate_Comp.slang", FGStageType::eCompute ) ) };

        graph.AddTask( FGTask::Compute( "ShadingRate_Measure", kPassGroup )
            .Reads( graph.GetData<GeomShadingModuleInfo>().mRasterColorImage )
            .Reads( graph.GetData<SurfaceModuleInfo>().mSurface )
            .Writes( mRateChange )
            .RunsWhen( [this] { return mSharesLight; } )
            .Executes( [this, pipeline]( ComputeContext &context, core::Blackboard &blackboard ) {
                // Matches Parameters in ShadingRate_Comp.slang.
                struct Parameters {
                    core::u32 mColor{};
                    core::u32 mSurface{};
                    core::u32 mChange{};
                };

                context.Bind( pipeline );
                context.SetParameters( Parameters{
                    .mColor = context.GetSRV( blackboard.Get<GeomShadingModuleInfo>().mRasterColorImage ),
                    .mSurface = context.GetSRV( blackboard.Get<SurfaceModuleInfo>().mSurface ),
                    .mChange = context.GetUAV( mRateChange ),
                } );
                mLightingTiles.DispatchSort( context );

                if ( mCamera ) {
                    mLastViewProjection = mCamera->GetViewProjection();
                    mHasLastRates = true;
                }
            } ) );
    }

    auto GeometryShadingModule::RegisterLightingFrame( FrameGraph &graph ) -> void {
        // What lighting needs besides descriptors. Matches LightingFrame in base/LightingPass.slang.
        struct LightingFrame {
            core::float4 mClearColor{};
            core::u64 mScene{};
            core::u64 mCamera{};
            core::f32 mSsaoIntensity{};
            core::u32 mPrefilterMipLevelsAndSkybox{};
            core::f32 mScaleIblAmbient{ 1.0f };
            core::u32 mShadowRecordCount{};
            core::u32 mClearBackground{};
            core::u32 mRateFlags{};
            core::u32 mPadding[2]{};
            core::float4x4 mPreviousViewProjection{ 1.0f };
        };

        mLightingFrame = graph.Create( FGBufferDescription{}
            .SetName( "Lighting_Frame" )
            .SetSizeBytes( sizeof( LightingFrame ) )
            .SetHeapType( renderer::rhi::HeapType::eDeviceLocal )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured | renderer::rhi::BufferUsageFlagsBits::CopyDest ) );

        auto task{ FGTask::Transfer( "Lighting_Frame", kPassGroup )
            .CopyDestination( mLightingFrame ) };
        mLightingTiles.DeclareReset( task );

        graph.AddTask( task.Executes( [this]( TransferContext &ctx, core::Blackboard &blackboard ) -> void {
            LightingFrame frame{
                .mClearColor = { mClearColor.mR, mClearColor.mG, mClearColor.mB, mClearColor.mA },
                .mScene = ctx.GetAddress( blackboard.Get<GeometrySceneInfo>().mSceneBuffer ),
                .mCamera = ctx.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                .mSsaoIntensity = mSsaoIntensity,
                .mPrefilterMipLevelsAndSkybox = ( mAtmosphereEnabled ? kAtmospherePrefilterMips : mPrefilterMipLevels ) |
                                                ( mAreGlintsSoftened ? kSoftGlintsBit : 0u ) |
                                                ( mAtmosphereEnabled || !mSkyboxMaterial.IsEmpty() ? 0x80000000u : 0u ),
                .mScaleIblAmbient = mAbientScale,
                .mShadowRecordCount = blackboard.Get<ShadowMapInfo>().mRecordCount,
                .mClearBackground = mBackgroundType == SceneBackgroundType::eClearColor ? 1u : 0u,
                .mPreviousViewProjection = mLastViewProjection,
            };

            if ( mSharesLight ) {
                // Another pixel of the four each time, if something averages them; else a still one, which doesn't flicker.
                mRateOffset = mIsRateAveraged ? ( mRateOffset + 1 ) % kRatePixels : 0;
                frame.mRateFlags = kRateEnabledBit | ( mHasLastRates ? kRateHistoryBit : 0u ) | mRateOffset << kRateOffsetShift;
            }

            mHasLastRates &= mSharesLight;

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

            ctx.UploadValue( mLightingFrame, 0, frame );
            mLightingTiles.Reset( ctx );
        } ) );
    }

    // What decides how a point is lit, besides its own surface.
    static auto DeclareLightReads( FGTask &task, const FrameGraph &graph ) -> void {
        const auto &info{ graph.GetData<GeomShadingModuleInfo>() };
        const auto &shadowMapData{ graph.GetData<ShadowMapInfo>() };
        ReadShadowMaps( task, shadowMapData );
        ReadLights( task, graph );

        ReadReflectionProbes( task, graph );
        ReadAmbientLight( task, graph );

        ReadAirShadow( task, graph );

        if ( const auto *atmosphere{ graph.TryGetData<AtmosphereModuleInfo>() } ) {
            task.Reads( atmosphere->mParameters )
                .Reads( atmosphere->mTransmittance );
        }

        for ( const auto table: graph.GetData<OpenPbrTablesInfo>().mTables ) {
            task.Reads( table );
        }

        for ( const auto texture: { info.mBrdfColorTarget,
                  info.mPrefilterCubeRT, info.mIrradianceCubeRT, info.mAtmospherePrefilter } ) {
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

        ReadVolumes( task, graph );

        // Hair shadows on surfaces.
        if ( const auto *hair{ graph.TryGetData<HairModuleInfo>() } ) {
            task.Reads( hair->Get( HairStorage::eGrooms ) )
                .Reads( hair->Get( HairStorage::eDensity ) );
        }

        ReadSunLayers( task, shadowMapData );

        if ( const auto *hair{ graph.TryGetData<HairOpacityInfo>() } ) {
            hair->DeclareReads( task );
        }
    }

    auto GeometryShadingModule::RegisterLightingStage( FrameGraph &graph, const core::cstr name, const core::cstr shader, const core::u32 list, const bool captureReflections ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( renderer::rhi::PipelineType::eCompute )
            .PushShader( shader, FGStageType::eCompute ) ) };

        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };
        const auto &surface{ graph.GetData<SurfaceModuleInfo>() };
        const bool isSorting{ list == kEveryLightingTile };

        auto task{ FGTask::Compute( name, kPassGroup ) };
        task.Reads( mLightingFrame )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( surface.mSurface )
            .Writes( graph.GetData<GeomShadingModuleInfo>().mRasterColorImage );

        if ( captureReflections ) {
            const auto &reflections{ graph.GetData<IndirectLightingModuleInfo>() };
            task.Writes( reflections.mRasterSurfaceResponse )
                .Writes( reflections.mRasterEnvironmentSpecular );
        }

        if ( isSorting ) {
            mLightingTiles.DeclareSort( task );
            task.Reads( prepass.mGBufferDistanceTarget )
                .Reads( prepass.mGBufferNormalTarget )
                .Reads( mRateChange )
                .Writes( graph.GetData<GeomShadingModuleInfo>().mShadingRates );
        }
        else {
            mLightingTiles.DeclareDispatch( task );
            task.Reads( surface.mLayers )
                .Reads( prepass.mGBufferDistanceTarget )
                .Reads( prepass.mGBufferNormalTarget )
                .Reads( prepass.mPrepassDepthTarget );
            DeclareLightReads( task, graph );
        }

        graph.AddTask( task.Executes( [this, pipeline, list, isSorting, captureReflections]( ComputeContext &ctx, core::Blackboard &blackboard ) -> void {
            const auto &info{ blackboard.Get<GeomShadingModuleInfo>() };
            const auto &surface{ blackboard.Get<SurfaceModuleInfo>() };

            constexpr core::u32 kInvalidIndex{ 0xffffffffu };

            // Matches LightingParameters in base/LightingPass.slang. Sorting uses only the first few.
            struct Parameters {
                core::u64 mFrame{};
                core::u64 mLayers{};
                SurfaceTiles::Lists mLists{};
                core::u32 mSurface{};
                core::u32 mDistance{};
                core::u32 mNormal{};
                core::u32 mDepth{};
                core::u32 mColor{};
                core::u32 mSurfaceResponse{ kInvalidIndex };
                core::u32 mEnvironmentSpecular{ kInvalidIndex };
                core::u32 mRayIndirect{ kInvalidIndex };
                core::u32 mRayDirect{ kInvalidIndex };
                core::u32 mSsaoTextureID{ kInvalidIndex };
                core::u32 mBrdfColorTargetID{};
                core::u32 mPrefilterCubeRtID{};
                core::u32 mIrradianceCubeRtID{};
                core::u32 mSamplerCubeID{};
                core::u32 mSamplerBasicID{};
                core::u32 mShadowInfoBufferID{};
                core::u32 mRateChange{};
                core::u32 mRates{};
            } parameters{
                .mFrame = ctx.GetAddress( mLightingFrame ),
                .mLists = isSorting ? mLightingTiles.GetSortLists( ctx ) : mLightingTiles.GetLists( ctx ),
                .mSurface = ctx.GetSRV( surface.mSurface ),
                .mColor = ctx.GetUAV( info.mRasterColorImage ),
            };

            if ( captureReflections ) {
                const auto &reflections{ blackboard.Get<IndirectLightingModuleInfo>() };
                parameters.mSurfaceResponse = ctx.GetUAV( reflections.mRasterSurfaceResponse );
                parameters.mEnvironmentSpecular = ctx.GetUAV( reflections.mRasterEnvironmentSpecular );
            }

            if ( isSorting ) {
                parameters.mDistance = ctx.GetSRV( blackboard.Get<PrepassModuleInfo>().mGBufferDistanceTarget );
                parameters.mNormal = ctx.GetSRV( blackboard.Get<PrepassModuleInfo>().mGBufferNormalTarget );
                parameters.mRateChange = ctx.GetSRV( mRateChange );
                parameters.mRates = ctx.GetUAV( info.mShadingRates );
                ctx.Bind( pipeline );
                ctx.SetParameters( parameters );
                mLightingTiles.DispatchSort( ctx );
                return;
            }

            const auto &prepass{ blackboard.Get<PrepassModuleInfo>() };
            parameters.mLayers = ctx.GetAddress( surface.mLayers );
            parameters.mDistance = ctx.GetSRV( prepass.mGBufferDistanceTarget );
            parameters.mNormal = ctx.GetSRV( prepass.mGBufferNormalTarget );
            parameters.mDepth = ctx.GetSRV( prepass.mPrepassDepthTarget );
            parameters.mBrdfColorTargetID = ctx.GetSRV( info.mBrdfColorTarget );
            parameters.mPrefilterCubeRtID = ctx.GetSRV( mAtmosphereEnabled ? info.mAtmospherePrefilter : info.mPrefilterCubeRT );
            parameters.mIrradianceCubeRtID = ctx.GetSRV( info.mIrradianceCubeRT );
            parameters.mSamplerCubeID = ctx.GetSampler( info.mSkyboxCubeSampler );
            parameters.mSamplerBasicID = ctx.GetSampler( blackboard.Get<GeometrySceneInfo>().mMaterialSampler );
            parameters.mShadowInfoBufferID = ctx.GetSRV( blackboard.Get<ShadowMapInfo>().mRecordsBuffer );

            // Match raster lighting: CORTAO's yzw channels carry a world-space bent normal.
            if ( const auto occlusion{ FindScreenSpaceOcclusion( blackboard.TryGet<PostProcessModuleInfo>() ) }; mEnableSsao && occlusion.mTarget.mHandle ) {
                parameters.mSsaoTextureID = ctx.GetSRV( occlusion.mTarget ) | ( occlusion.mBentNormals ? kAoBentNormalBit : 0u );
            }

            // Same ray-traced lighting selection as the raster pass.
            if ( blackboard.Contains<RayTracingInfo>() ) {
                const auto &ray{ blackboard.Get<RayTracingInfo>() };

                if ( ray.mTraceOutputsReady && ray.mAmbientOcclusionEnabled ) {
                    parameters.mSsaoTextureID = ctx.GetSRV( ray.mAmbientOcclusion );
                }

                if ( ray.mTraceOutputsReady && ray.mShadowsEnabled ) {
                    parameters.mRayDirect = GetRayDirect( ctx, ray );
                }

                if ( ray.mTraceOutputsReady && ( ray.mReflectionsEnabled || ray.mGlobalIlluminationEnabled || ray.mAreLampsSampled ) ) {
                    parameters.mRayIndirect = ctx.GetSRV( ray.mIndirect );
                }
            }

            ctx.Bind( pipeline );
            ctx.SetParameters( parameters );
            mLightingTiles.Dispatch( ctx, list );
        } ) );
    }

    auto GeometryShadingModule::RegisterResolve( FrameGraph &graph, bool transparent ) -> void {
        if ( mMultisampling == renderer::rhi::Multisampling::eMsaaX1 ) {
            return;
        }

        auto &info{ graph.GetOrCreate<GeomShadingModuleInfo>() };

        const auto &post{ graph.GetData<PostProcessModuleInfo>() };
        const auto &camera{ graph.GetData<CameraModuleInfo>() };

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( transparent ? "Shading_Transparent_MSAA_ResolvePipeline" : "Shading_MSAA_ResolvePipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "SceneResolve_Comp.slang", FGStageType::eCompute ) ) };

        graph.AddTask( FGTask::Compute( transparent ? "Shading_Transparent_MSAA_Resolve" : "Shading_MSAA_Resolve", transparent ? kTransparentPassGroup : kPassGroup )
            .Reads( info.mRasterColorImage )
            .Reads( camera.mCameraData )
            .Reads( post.mExposureHistory )
            .Writes( info.mColorImage )
            .Executes( [this, pipeline]( ComputeContext &ctx, core::Blackboard &b ) {
                static constexpr core::u32 kGroupSize{ 8 };

                const auto &info{ b.Get<GeomShadingModuleInfo>() };
                const auto &post{ b.Get<PostProcessModuleInfo>() };

                // Matches SceneResolve_Comp.slang.
                struct Parameters {
                    core::u64 mCamera{};
                    core::u64 mExposureHistory{};
                    core::u32 mSource{};
                    core::u32 mTarget{};
                } const parameters{
                    .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                    .mExposureHistory = post.mExposureSettings.mMode == scene::ExposureMode::eAutomatic ? ctx.GetAddress( post.mExposureHistory ) : 0u,
                    .mSource = ctx.GetSRV( info.mRasterColorImage ),
                    .mTarget = ctx.GetUAV( info.mColorImage ),
                };

                const auto [width, height]{ InferDimensions( mResolution ) };
                ctx.Bind( pipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( core::as<core::u32>( width + kGroupSize - 1 ) / kGroupSize, core::as<core::u32>( height + kGroupSize - 1 ) / kGroupSize, 1 );
            } ) );
    }

    auto GeometryShadingModule::RegisterWireframe( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( !graph.GetFlags().Has( FrameGraphFlagsBits::EnableDebugResources ) ) {
            return;
        }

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
            .AddColorFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .PushShader( "Wireframe_Vert.slang", FGStageType::eVertex )
            .PushShader( "Wireframe_Frag.slang", FGStageType::ePixel ) };
        info.mOutputMergePipeline = graph.Create( outputMergeWireframePipelineBuilder );

        // Hardware wireframe
        const auto &prePassData{ graph.GetData<PrepassModuleInfo>() };
        const auto &cameraPassData{ graph.GetData<CameraModuleInfo>() };
        const auto &finalCompData{ graph.GetData<GeomShadingModuleInfo>() };

        auto task{ FGTask::Raster( "WireframePass", kDebugPassGroup ) };

        task.ColorAttachment( info.mColorImage );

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
}// namespace mikoto::renderer
