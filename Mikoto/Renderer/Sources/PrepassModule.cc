//    Copyright 2026 ã‚±ã‚¤ãƒˆ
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
#include <filesystem>

#include <glm/glm.hpp>
#include <glm/gtx/compatibility.hpp>

#include <Assets/ImageProcessing.hh>
#include <Assets/Utility.hh>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Filesystem/CacheDirectories.hh>

#include <Logging/Assert.hh>
#include <Logging/Logger.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>
#include <Renderer/Rhi/Utility.hh>

#include <Scene/Components/ScreenContent.hh>
#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::renderer::rhi;

    // Fixed export dimensions, independent of the scene viewport and its MSAA.
    static constexpr core::u32 kNoiseTextureSize{ 1024 };

    // Saves the noise as an image named after its pass, in the user's cache.
    static auto RegisterNoiseTexture( FrameGraph &graph, const char *passName, const char *fragmentShader,
        FractalBrownianMotionParameters parameters ) -> FGTextureHandle {
        const eastl::string name{ passName };
        const auto folder{ filesystem::CacheDirectories::GetUserDirectory( filesystem::CacheDirectories::kImagesFolder ) };
        const auto texture{ graph.Create( FGTextureDescription{}
            .SetName( name + "_Texture" )
            .SetWidth( kNoiseTextureSize )
            .SetHeight( kNoiseTextureSize )
            .SetDimensions( TextureDimension::eTexture2D )
            .SetMultisampling( Multisampling::eMsaaX1 )
            .SetFormat( Format::eRGBA8_UNORM )
            .SetUsage( TextureUsageFlagsBits::RenderTarget | TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::CopySource ) ) };
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( name + "_Pipeline" )
            .SetPipelineType( PipelineType::eGraphics )
            .SetTopology( PrimitiveTopology::eTriangleStrip )
            .SetCullMode( CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( Format::eRGBA8_UNORM )
            .PushShader( "Noise_Vert.slang", FGStageType::eVertex )
            .PushShader( fragmentShader, FGStageType::ePixel ) ) };
        const auto readback{ graph.Create( FGBufferDescription{}
            .SetName( name + "_ReadbackBuffer" )
            .SetUsage( BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( static_cast<core::usize>( kNoiseTextureSize ) * kNoiseTextureSize * 4 )
            .SetHeapType( HeapType::eReadback ) ) };

        graph.AddTask( FGTask::Raster( name )
            .ColorAttachment( texture )
            .Executes( [texture, pipeline, parameters]( RasterContext &ctx, core::Blackboard & ) {
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( Rect{ kNoiseTextureSize, kNoiseTextureSize } )
                    .AddRenderTarget( texture, kColorBlack, LoadOp::eClear ) );
                ctx.SetViewport( ViewportState{}
                        .AddViewportAndScissorRect( Viewport( kNoiseTextureSize, kNoiseTextureSize ) ) );
                ctx.Bind( pipeline );
                ctx.SetParameters( parameters );
                ctx.Draw( 4 );
                ctx.EndRender();
            } ) );
        graph.SetExecutionPolicy( name, FGExecutionPolicy::eOnWake );

        const eastl::string copyName{ name + "_Readback" };
        graph.AddTask( FGTask::Transfer( copyName )
            .CopySource( texture )
            .CopyDestination( readback )
            .Executes( [&graph, texture, readback, path = filesystem::Path{ folder.GetPathTyped<std::filesystem::path>() / ( name + ".png" ).c_str() }]( TransferContext &ctx, core::Blackboard & ) {
                ctx.CopyTextureToBuffer( texture, readback );
                // Register with the submission that contains the copy. The callback
                // runs only once its fence completes, never while the GPU writes.
                graph.RegisterReadback( [readback, path]( core::Blackboard &, const FGResourceManager &manager ) {
                    const void *pixels{ manager.GetBufferMappedAddress( readback ) };

                    if ( !pixels ) {
                        MKT_CORE_LOGGER_ERROR( "Noise texture readback failed: {}", path.GetAbsolute() );
                        return;
                    }

                    const auto destination{ std::filesystem::u8path( path.GetAbsolute().c_str() ) };
                    std::error_code error{};
                    std::filesystem::create_directories( destination.parent_path(), error );

                    if ( error ) {
                        MKT_CORE_LOGGER_ERROR( "Could not save noise texture: {}", path.GetAbsolute() );
                        return;
                    }

                    try {
                        asset::WriteImage( path, pixels, kNoiseTextureSize, kNoiseTextureSize, asset::ImageFormat::eRGBA8_UINT );
                        MKT_CORE_LOGGER_INFO( "Saved noise texture: {}", path.GetAbsolute() );
                    } catch ( const std::exception &exception ) {
                        MKT_CORE_LOGGER_ERROR( "Could not save noise texture: {}", exception.what() );
                    }
                } );
            } ) );

        graph.SetExecutionPolicy( copyName, FGExecutionPolicy::eOnWake );
        return texture;
    }

    auto PrepassModule::RegisterPerlinNoise( FrameGraph &graph ) -> void {
        // Eight cells across the image make the single-octave structure visible.
        graph.GetOrCreate<PrepassModuleInfo>().mPerlinNoiseTarget = RegisterNoiseTexture(
            graph, "PerlinNoise", "PerlinNoise_Frag.slang",
            FractalBrownianMotionParameters{
                .mOctaves = 1,
                .mPersistence = 0.5f,
                .mLacunarity = 2.7f,
                .mBaseFrequency = 8.0f,
            } );
    }

    auto PrepassModule::RegisterFractalBrownianMotion( FrameGraph &graph ) -> void {
        graph.GetOrCreate<PrepassModuleInfo>().mFractalBrownianMotionTarget = RegisterNoiseTexture(
            graph, "FractalBrownianMotion", "FractalBrownianMotion_Frag.slang",
            mFractalBrownianMotionParameters );
    }

    auto PrepassModule::SetFractalBrownianMotionParameters( const FractalBrownianMotionParameters &parameters ) -> void {
        if ( parameters.mOctaves < 1 || parameters.mOctaves > 12 || parameters.mPersistence < 0.0f || parameters.mPersistence > 1.0f ||
             parameters.mLacunarity < 1.0f || parameters.mLacunarity > 4.0f || parameters.mBaseFrequency <= 0.0f ||
             parameters.mBaseFrequency > 64.0f ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid fBm parameters: expected octaves [1,12], persistence [0,1], lacunarity [1,4], base frequency (0,64]." );
        }

        mFractalBrownianMotionParameters = parameters;
    }

    auto PrepassModule::GetFractalBrownianMotionParameters() const -> FractalBrownianMotionParameters {
        return mFractalBrownianMotionParameters;
    }

    PrepassModule::PrepassModule( renderer::rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto PrepassModule::SetScene( const scene::World *scene ) -> void {
        MKT_BEGIN_PROFILER();
        mScene = scene;
    }

    auto PrepassModule::SetCamera( const scene::Camera *camera ) -> void {
        MKT_BEGIN_PROFILER();
        mCamera = camera;
    }

    auto PrepassModule::RegisterAabb( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();
        auto &info{ graph.GetOrCreate<PrepassModuleInfo>() };

        auto gpuBufferDesc{ FGBufferDescription{}
            .SetName( "LightCullingAABBGen_Clusters" )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured )
            .SetElementsSize( mNumClusters, MKT_SIZEOF( ClusterParameters ) )
            .SetHeapType( renderer::rhi::HeapType::eDeviceLocal ) };
        info.mClusterBuffer = graph.Create( gpuBufferDesc );
        info.mClusterCount = mNumClusters;
        // Known at registration, for the passes that index the clusters before light culling runs ( decals ).
        info.mGridSize = core::float4{ mGridSizeX, mGridSizeY, mGridSizeZ, 0.0f };

        auto pipelineBuilder{ FGPipelineDescription{}
            .SetName( "AABBCluster_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eCompute )
            .PushShader( "LightCullingAABBGen_Comp.slang", FGStageType::eCompute ) };
        info.mAabbGenPipeline = graph.Create( pipelineBuilder );

        {
            const auto &aabb{ graph.GetData<PrepassModuleInfo>() };
            const auto &camera{ graph.GetData<CameraModuleInfo>() };

            graph.AddTask( FGTask::Compute( "ClusterAabbConstruct" )
                .Writes( aabb.mClusterBuffer )
                .Reads( camera.mCameraData )
                .Executes( [this]( ComputeContext &ctx, core::Blackboard &blackboard ) -> void {
                    const auto &aabbData{ blackboard.Get<PrepassModuleInfo>() };
                    const auto &cameraData{ blackboard.Get<CameraModuleInfo>() };

                    struct ComputeParams {
                        core::float4 mGridSize{};
                        core::u64 mAabbBuffer{};
                        core::u64 mCameraInfoBuffer{};
                    } params{
                        .mGridSize = glm::vec4{ mGridSizeX, mGridSizeY, mGridSizeZ, 0.0f },
                        .mAabbBuffer = ctx.GetAddress( aabbData.mClusterBuffer ),
                        .mCameraInfoBuffer = ctx.GetAddress( cameraData.mCameraData )
                    };
                    ctx.SetParameters( params );
                    ctx.Bind( aabbData.mAabbGenPipeline );

                    ctx.Dispatch( mGridSizeX, mGridSizeY, mGridSizeZ );
                } ) );
        }
    }

    auto PrepassModule::RegisterLightCulling( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        auto &info{ graph.GetOrCreate<PrepassModuleInfo>() };

        auto gpuBufferDesc{ FGBufferDescription{}
            .SetName( "LightCulling_Clusters" )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured | renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( MKT_SIZEOF( LightParameters ) )
            .SetHeapType( renderer::rhi::HeapType::eDeviceLocal ) };
        info.mLightsBuffer = graph.Create( gpuBufferDesc );
        info.mAreaEmissionSampler = graph.Create( FGSamplerDescription{}
            .SetName( "AreaLight_EmissionSampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetMipLevels( 32.0f )
            .SetWrap( rhi::SamplerWrapMode::eRepeat ) );
        info.mLightsBufferCount = kMaxActiveLights;

        auto pipelineBuilder{ FGPipelineDescription{}
            .SetName( "LightCulling_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eCompute )
            .PushShader( "LightCulling_Comp.slang", FGStageType::eCompute ) };
        info.mLightCullingPipeline = graph.Create( pipelineBuilder );

        {
            const auto &data{ graph.GetData<PrepassModuleInfo>() };

            graph.AddTask( FGTask::Transfer( "LightCulling_Prepare" )
                .CopyDestination( data.mLightsBuffer )
                .Executes( [this]( TransferContext &ctx, core::Blackboard &blackboard ) -> void {
                    auto &data{ blackboard.Get<PrepassModuleInfo>() };
                    const auto *atmosphere{ blackboard.TryGet<AtmosphereModuleInfo>() };
                    SetupLightList( ctx, data.mLightsBuffer, data.mAreaEmissionSampler, atmosphere ? atmosphere->mSunLight : eastl::nullopt );

                    data.mActiveLightCount = mActiveLights;
                    data.mCpuLights = mLights.data();
                    data.mShadowRecordCount = 0;

                    for ( core::u32 i{}; i < mActiveLights; ++i ) {
                        if ( mLights[i].mShadowIndex >= 0 ) {
                            ++data.mShadowRecordCount;
                        }
                    }
                } ) );
        }

        graph.AddTask( FGTask::Transfer( "LightCulling_Upload" )
            .CopyDestination( graph.GetData<PrepassModuleInfo>().mLightsBuffer )
            .Executes( [this]( TransferContext &context, core::Blackboard &blackboard ) {
                if ( mActiveLights != 0 ) {
                    const auto &info{ blackboard.Get<PrepassModuleInfo>() };
                    context.Upload( info.mLightsBuffer, 0, mLights.data(), mActiveLights * MKT_SIZEOF( LightParameters ) );
                }
            } ) );

        {
            const auto &aabbData{ graph.GetData<PrepassModuleInfo>() };
            const auto &cameraData{ graph.GetData<CameraModuleInfo>() };
            const auto &lightCullingData{ graph.GetData<PrepassModuleInfo>() };

            graph.AddTask( FGTask::Compute( "LightCulling_Compute" )
                .Writes( aabbData.mClusterBuffer )
                .Reads( cameraData.mCameraData )
                .Reads( lightCullingData.mLightsBuffer )
                .Executes( [this]( ComputeContext &ctx, core::Blackboard &blackboard ) -> void {
                    const auto &cameraData{ blackboard.Get<CameraModuleInfo>() };
                    auto &lightingData{ blackboard.Get<PrepassModuleInfo>() };

                    lightingData.mGridSize = core::float4{ mGridSizeX, mGridSizeY, mGridSizeZ, 0.0f };

                    struct ComputeParams {
                        core::float4 mGridSize{};

                        SPointer mLightsPtr{};
                        SPointer mClustersPtr{};
                        SPointer mCameraInfoPtr{};

                        core::u32 mClusterCount{};
                        core::u32 mActiveLightCount{};
                    } params{
                        .mGridSize = lightingData.mGridSize,

                        .mLightsPtr = ctx.GetAddress( lightingData.mLightsBuffer ),
                        .mClustersPtr = ctx.GetAddress( lightingData.mClusterBuffer ),
                        .mCameraInfoPtr = ctx.GetAddress( cameraData.mCameraData ),

                        .mClusterCount = lightingData.mClusterCount,
                        .mActiveLightCount = mActiveLights
                    };
                    ctx.SetParameters( params );
                    ctx.Bind( lightingData.mLightCullingPipeline );

                    // Large light sets share each cluster's tests across a group.
                    // Small sets keep one lane per cluster to avoid group overhead.
                    const auto workgroupCount{ mActiveLights <= kLightCullingGroupSize ?
                        ( mNumClusters + kLightCullingGroupSize - 1 ) / kLightCullingGroupSize : mNumClusters };

                    ctx.Dispatch( workgroupCount, 1, 1 );
                } ) );
        }
    }

    // LightParameters.mAreaEmission.z on a point or spot light: an IES profile in the emission slot
    // ( kLightProfileIes in PunctualLighting_Helpers.slang ).
    static constexpr u32 kLightProfileIes{ 2 };

    /**
     * Gives a point or spot light its IES profile, if it has one: the texture through the emission slot
     * ( the view's descriptors fill its index and sampler ), the photometric axis ( the profile's nadir )
     * in mAreaAxisY and the zero horizontal angle in mAreaAxisX, the entity's x made perpendicular to it.
     */
    static auto AttachIesProfile( const LightObject &light, const float3 &axis, const float4x4 &world, LightParameters &record,
        rhi::TextureHandle &texture ) -> void {
        const auto profile{ light.GetIesTexture() };
        const f32 axisLength{ glm::length( axis ) };

        if ( !profile || axisLength <= 0.0f ) {
            return;
        }

        const float3 nadir{ axis / axisLength };
        float3 tangent{ float3{ world[0] } - nadir * glm::dot( float3{ world[0] }, nadir ) };
        tangent = glm::dot( tangent, tangent ) > 0.0f ? glm::normalize( tangent ) : glm::normalize( glm::cross( nadir, glm::abs( nadir.y ) < 0.9f ? float3{ 0, 1, 0 } : float3{ 1, 0, 0 } ) );

        texture = profile;
        record.mAreaEmission = { 0xffffffffu, 0xffffffffu, kLightProfileIes, 1u };
        record.mAreaAxisX = float4{ tangent, 0.0f };
        record.mAreaAxisY = float4{ nadir, 0.0f };
    }

    auto PrepassModule::PrepareWorld() -> void {
        if ( !mScene ) {
            return;
        }
        auto state{ mScene->GetRenderState() };
        auto &common{ state->GetLights() };
        const auto worldRevision{ mScene->GetRevision() };
        const auto geometryRevision{ state->GetGeometry().mPreparationRevision };
        auto &registry{ mScene->GetRegistry() };
        const auto lightsView{ registry.view<scene::TagComponent, scene::TransformComponent, scene::LightComponent>() };
        bool inputsChanged{};
        core::usize sourceIndex{};
        // Light setters carry revisions too: edits after World::Update must be
        // visible immediately, without repacking unchanged light records per view.
        for ( const auto &[entity, tag, transform, component]: lightsView.each() ) {
            const LightObject *light{};
            switch ( component.GetActiveType() ) {
                case LightType::eDirectional:
                    light = &component.Get<DirectionalLight>();
                    break;
                case LightType::ePoint:
                    light = &component.Get<PointLight>();
                    break;
                case LightType::eSpot:
                    light = &component.Get<SpotLight>();
                    break;
                case LightType::eAreaLight:
                    light = &component.Get<AreaLight>();
                    break;
                default:
                    break;
            }
            const WorldLightSourceRevision revision{
                .mActorID = tag.GetGuid(),
                .mLightRevision = light ? light->GetRevision() : 0,
                .mTransformRevision = transform.GetWorldRevision(),
                .mType = core::as<core::u32>( component.GetActiveType() ),
                .mActive = tag.IsActive(),
            };
            if ( sourceIndex == common.mSources.size() ) {
                common.mSources.push_back( revision );
                inputsChanged = true;
            }
            else if ( common.mSources[sourceIndex] != revision ) {
                common.mSources[sourceIndex] = revision;
                inputsChanged = true;
            }
            ++sourceIndex;
        }
        inputsChanged |= sourceIndex != common.mSources.size();
        common.mSources.resize( sourceIndex );
        if ( !inputsChanged && common.mPreparedWorldRevision == worldRevision &&
             common.mPreparedGeometryRevision == geometryRevision && common.mPreparedSettingsRevision == state->GetRevision() ) {
            return;
        }

        core::i32 lightsCount{};
        core::u32 shadowCount{};
        eastl::array<core::u32, 3> shadowSlots{};

        for ( auto &lightEntity: lightsView ) {
            if ( lightsCount >= kMaxActiveLights ) {
                break;
            }

            const scene::TagComponent &tag{ registry.get<scene::TagComponent>( lightEntity ) };
            const scene::LightComponent &lightComp{ registry.get<scene::LightComponent>( lightEntity ) };
            const scene::TransformComponent &transformCom{ registry.get<scene::TransformComponent>( lightEntity ) };

            if ( core::as<core::usize>( lightsCount ) == common.mLights.size() ) {
                common.mLights.emplace_back();
                common.mEmissionTextures.emplace_back();
                common.mActorIDs.emplace_back();
            }
            common.mEmissionTextures[lightsCount] = {};
            common.mActorIDs[lightsCount] = tag.GetGuid();
            auto &uboLight{ common.mLights[lightsCount] };
            uboLight = {};
            const auto world = transformCom.GetWorldTransform();
            const auto position = float3( world[3] );

            bool castsShadows{};
            constexpr core::i32 inactiveLightType{ -1 };

            if ( !tag.IsActive() ) {
                uboLight.mActiveLightType = inactiveLightType;
                continue;
            }

            // mDiffuse is the linear color; mIntensity the photometric amount in shader units
            // ( GetShaderIntensity, LightUnits.hh ). Shaders light with color × intensity.
            switch ( lightComp.GetActiveType() ) {
                case LightType::eDirectional: {
                    auto &dir{ lightComp.Get<DirectionalLight>() };

                    uboLight.mPadding = glm::tan( glm::radians( dir.GetAngularRadius() ) );
                    uboLight.mIntensity = GetShaderIntensity( dir );
                    uboLight.mDirection = core::float4{ dir.GetWorldDirection( world ), 0.0f };
                    uboLight.mPosition = float4( position, 1.0f );
                    uboLight.mDiffuse = float4( dir.GetColor(), 1.0f );
                    uboLight.mActiveLightType = core::as<core::i32>( LightType::eDirectional );
                    castsShadows = dir.IsShadowCaster();

                    break;
                }

                case LightType::ePoint: {
                    auto &point{ lightComp.Get<PointLight>() };

                    uboLight.mPosition = float4( position, 1.0f );
                    uboLight.mDiffuse = float4( point.GetColor(), 0.0f );

                    uboLight.mPadding = point.GetSourceRadius();
                    uboLight.mIntensity = GetShaderIntensity( point );
                    uboLight.mRadius = point.GetRadius();

                    uboLight.mActiveLightType = core::as<core::i32>( LightType::ePoint );
                    castsShadows = point.IsShadowCaster();
                    // A point light's profile hangs from the entity: its nadir is the entity's down.
                    AttachIesProfile( point, -float3{ world[1] }, world, uboLight, common.mEmissionTextures[lightsCount] );

                    break;
                }

                case LightType::eSpot: {
                    auto &spot{ lightComp.Get<SpotLight>() };

                    uboLight.mPosition = float4( position, 1.0f );
                    uboLight.mDirection = core::float4{ spot.GetWorldDirection( world ), 0.0f };
                    uboLight.mDiffuse = float4( spot.GetColor(), 1.0f );

                    uboLight.mCutOff = spot.GetCutOff();
                    uboLight.mOuterCutOff = spot.GetOuterCutOff();

                    uboLight.mIntensity = GetShaderIntensity( spot );
                    uboLight.mRadius = spot.GetRadius();

                    uboLight.mActiveLightType = core::as<core::i32>( LightType::eSpot );
                    castsShadows = spot.IsShadowCaster();
                    AttachIesProfile( spot, spot.GetWorldDirection( world ), world, uboLight, common.mEmissionTextures[lightsCount] );

                    break;
                }
                case LightType::eAreaLight: {
                    const auto &area{ lightComp.Get<AreaLight>() };

                    if ( area.GetShape() == AreaLightShape::eMesh || area.GetRange() <= 0 ) {
                        continue;
                    }

                    const float3 axisX{ world[0] };
                    const float3 axisY{ world[1] };
                    const float lengthX{ glm::length( axisX ) };
                    const float lengthY{ glm::length( axisY ) };
                    const float lengthZ{ glm::length( float3{ world[2] } ) };
                    const float3 cross{ glm::cross( axisX, axisY ) };
                    const float crossLength{ glm::length( cross ) };

                    if ( lengthX <= 1e-6f || crossLength <= 1e-6f ) {
                        continue;
                    }

                    const float3 right{ axisX / lengthX };
                    const float3 up{ glm::cross( cross / crossLength, right ) };

                    // Preserve the authored +Z emission side under reflected entity transforms.
                    const float3 normal{ cross / crossLength * ( glm::determinant( glm::mat3{ world } ) < 0 ? -1.0f : 1.0f ) };
                    uboLight.mPosition = float4{ position, as<float>( area.GetShape() ) };
                    uboLight.mDirection = float4{ normal, area.IsTwoSided() ? 1.0f : 0.0f };
                    uboLight.mDiffuse = float4{ area.GetColor(), 1.0f };
                    uboLight.mIntensity = GetShaderIntensity( area );
                    uboLight.mRadius = area.GetRange();

                    const float sourceScale{ area.GetShape() == AreaLightShape::eTube ? glm::max( lengthY, lengthZ ) : glm::max( lengthX, glm::max( lengthY, lengthZ ) ) };
                    uboLight.mPadding = area.GetRadius() * sourceScale;
                    uboLight.mAreaAxisX = float4{ right, 0.5f * area.GetSize().x * lengthX };
                    uboLight.mAreaAxisY = float4{ up, 0.5f * area.GetSize().y * glm::abs( glm::dot( axisY, up ) ) };

                    if ( area.GetShape() == AreaLightShape::eRectangle && area.IsMaterialEmissionEnabled() ) {
                        const auto *selected{ mScene->FindByID( area.GetEmissionSourceEntityID() ) };
                        const auto sourceEntity{ area.GetEmissionSourceEntityID() ? ( selected ? selected->Get() : entt::null ) : lightEntity };
                        const auto *source{ registry.try_get<scene::MaterialComponent>( sourceEntity ) };
                        auto sourceMaterial{ source ? material::SurfaceMaterialHandle{ dynamic_cast<material::SurfaceMaterial *>( source->GetMaterial().GetPtr() ) } : material::SurfaceMaterialHandle{} };
                        auto map{ material::MapType::eEmission };

                        // A screen lights the scene with its picture, whose mips give the
                        // prefiltered lookup ( a textured rectangle light, as in Frostbite ).
                        const auto screen{ scene::FindScreenContent( registry, sourceEntity ) };

                        if ( screen && screen->mPicture && screen->mPicture->HasPicture() ) {
                            const auto texture{ screen->mPicture->GetTexture() };

                            // The frame holds gamma-encoded colour like any material map, also in float.
                            common.mEmissionTextures[lightsCount] = texture;
                            uboLight.mAreaEmission = { 0xffffffffu, 0xffffffffu, 1u, texture->GetMipLevelCount() };
                            uboLight.mAreaEmissionUv = float4{ 1.0f, 1.0f, 0.0f, 0.0f };
                        }
                        else if ( sourceMaterial ) {
                            if ( !( sourceMaterial->IsTextureUsed( map ) && sourceMaterial->HasTexture( map ) ) ) {
                                map = material::MapType::eBaseColor;
                            }

                            auto texture{ sourceMaterial->IsTextureUsed( map ) ? sourceMaterial->GetTexture( map ) : rhi::TextureHandle{} };
                            if ( texture && texture->GetDimension() == TextureDimension::eTexture2D ) {
                                const auto &format{ rhi::GetFormatInfo( texture->GetFormat() ) };
                                const bool decodeSrgb{ !format.mIsSRGB && format.mKind != rhi::FormatKind::Float };

                                common.mEmissionTextures[lightsCount] = texture;
                                uboLight.mAreaEmission = { 0xffffffffu, 0xffffffffu, decodeSrgb ? 1u : 0u, texture->GetMipLevelCount() };
                                uboLight.mAreaEmissionUv = sourceMaterial->GetUvTransform();

                                // An emission map is tinted by the material's emission in shader units ( 10,000 nits reads 1 ),
                                // a base colour map by the base colour.
                                const auto &parameters{ sourceMaterial->GetOpenPbr() };
                                const float3 tint{ map == material::MapType::eEmission ? parameters.mEmission.mColor * LuminanceToShader( parameters.mEmission.mLuminance ) : parameters.mBase.mColor };

                                uboLight.mDiffuse *= float4{ tint, 1 };
                            }
                        }
                    }

                    uboLight.mActiveLightType = as<core::i32>( LightType::eAreaLight );
                    break;
                }

                default:
                    continue;
            }

            if ( uboLight.mIntensity <= 0 ) {
                continue;
            }

            const auto type = uboLight.mActiveLightType;

            if ( castsShadows && type >= 0 && type < 3 && shadowSlots[type] < kMaxShadowLightsPerType ) {
                uboLight.mShadowIndex = as<core::i32>( shadowCount++ );
                uboLight.mShadowSlot = shadowSlots[type]++;
            }

            ++lightsCount;
        }

        // Reuse the regular point-light path for ground/character illumination.
        // The flash state is shared with the cloud shader; no helper scene entities.
        for ( const auto [entity, cloud, tag, transform]: registry.view<CloudComponent, TagComponent, TransformComponent>().each() ) {
            if ( !tag.IsActive() || lightsCount >= kMaxActiveLights ) {
                continue;
            }

            const auto flash{ cloud.GetLightningState( mScene->GetTime().mSimulationTime, transform.GetWorldTransform() ) };
            if ( flash.mColorIntensity.w <= 0 ) {
                continue;
            }

            if ( core::as<core::usize>( lightsCount ) == common.mLights.size() ) {
                common.mLights.emplace_back();
                common.mEmissionTextures.emplace_back();
                common.mActorIDs.emplace_back();
            }
            common.mEmissionTextures[lightsCount] = {};
            common.mActorIDs[lightsCount] = tag.GetGuid();
            auto &light{ common.mLights[lightsCount++] };
            light = {};
            light.mPosition = { float3{ flash.mPositionRadius }, 1.0f };
            light.mDiffuse = { float3{ flash.mColorIntensity }, 0.0f };
            light.mActiveLightType = as<i32>( LightType::ePoint );
            light.mRadius = flash.mPositionRadius.w;

            // The falloff shader uses inverse-square attenuation; scale the
            // artist's flash brightness to its influence radius in metres.
            light.mIntensity = flash.mColorIntensity.w * flash.mPositionRadius.w * flash.mPositionRadius.w * .01f;
        }

        common.mLights.resize( lightsCount );
        common.mEmissionTextures.resize( lightsCount );
        common.mActorIDs.resize( lightsCount );
        common.mShadowLights = shadowSlots;
        common.mPreparedWorldRevision = worldRevision;
        common.mPreparedGeometryRevision = geometryRevision;
        common.mPreparedSettingsRevision = state->GetRevision();
    }

    auto PrepassModule::SetupLightList(
        TransferContext &ctx, FGBufferHandle lightBuffer,
        FGSamplerHandle emissionSampler, eastl::optional<core::u32> sunLight ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        mActiveLights = 0;

        if ( !mScene ) {
            return;
        }

        auto state{ mScene->GetRenderState() };
        const auto &common{ state->GetLights() };

        // Only descriptor-bearing records are view-local. Transform extraction,
        // area-emitter geometry, shadow slot assignment and lightning run once.
        mLights = common.mLights;
        mActiveLights = core::as<core::u32>( mLights.size() );
        for ( core::u32 index{}; index < mActiveLights; ++index ) {
            auto &light{ mLights[index] };
            if ( light.mActiveLightType == core::as<core::i32>( LightType::eDirectional ) ) {
                light.mDirection.w = sunLight && common.mActorIDs[index] == *sunLight ? 1.0f : 0.0f;
            }
            if ( const auto &texture{ common.mEmissionTextures[index] } ) {
                light.mAreaEmission.x = ctx.GetExternalSRV( texture );
                light.mAreaEmission.y = ctx.GetSampler( emissionSampler );
            }
        }

        if ( mActiveLights != 0 ) {
            ctx.EnsureBufferCapacity( lightBuffer, mActiveLights * MKT_SIZEOF( LightParameters ) );
        }
    }

    auto PrepassModule::SetGBufferGeometryEnabled( bool enabled ) -> void {
        mGBufferGeometryEnabled = enabled;
    }

    auto PrepassModule::SetVisibilityBufferEnabled( bool enabled ) -> void {
        mVisibilityBufferRequested = enabled;
    }

    auto PrepassModule::RegisterGBuffer( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        auto &info{ graph.GetOrCreate<PrepassModuleInfo>() };
        auto dimensions{ InferDimensions( mResolution ) };

        // Raster guides are render targets; the visibility resolve stores them from compute.
        auto guideUsage{ renderer::rhi::TextureUsageFlagsBits::RenderTarget | renderer::rhi::TextureUsageFlagsBits::ShaderResource };

        if ( info.mVisibilityBufferEnabled ) {
            guideUsage |= renderer::rhi::TextureUsageFlagsBits::UnorderedAccess;
        }

        auto positionDesc{ FGTextureDescription{}
            .SetName( "GBuffer_Position" )
            .SetWidth( core::as<core::i32>( dimensions.first ) )
            .SetHeight( core::as<core::i32>( dimensions.second ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetUsage( guideUsage )
            .SetFormat( renderer::rhi::Format::eRGBA32_FLOAT ) };
        info.mGBufferPositionTarget = graph.Create( positionDesc );

        auto normalDesc{ FGTextureDescription{}
            .SetName( "GBuffer_Normal" )
            .SetWidth( core::as<core::i32>( dimensions.first ) )
            .SetHeight( core::as<core::i32>( dimensions.second ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetUsage( guideUsage )
            .SetFormat( renderer::rhi::Format::eRGBA8_UNORM ) };
        info.mGBufferNormalTarget = graph.Create( normalDesc );
        info.mGBufferContourTarget = graph.Create( normalDesc.SetName( "GBuffer_Contour" ) );

        auto colorDesc{ FGTextureDescription{}
            .SetName( "GBuffer_Color" )
            .SetWidth( core::as<core::i32>( dimensions.first ) )
            .SetHeight( core::as<core::i32>( dimensions.second ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetUsage( guideUsage )
            .SetFormat( renderer::rhi::Format::eRGBA8_UNORM ) };
        info.mGBufferColorTarget = graph.Create( colorDesc );

        auto emissiveDesc{ FGTextureDescription{}
            .SetName( "GBuffer_Emissive" )
            .SetWidth( core::as<core::i32>( dimensions.first ) )
            .SetHeight( core::as<core::i32>( dimensions.second ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetUsage( guideUsage )
            .SetFormat( renderer::rhi::Format::eRGBA16_FLOAT ) };
        info.mGBufferEmissiveTarget = graph.Create( emissiveDesc );

        // Same targets and consumers; the guides come from the visibility IDs
        // instead of a third raster of the scene.
        if ( info.mVisibilityBufferEnabled ) {
            RegisterVisibilityResolve( graph );
            return;
        }

        const auto &scene{ graph.GetData<GeometrySceneInfo>() };

        const auto pipeline{ FGPipelineDescription{}
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetBlendEnable( false )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthFormat( renderer::rhi::Format::eD32 )
            .SetDepthWrite( false )
            .SetDepthTest( true )
            .AddColorFormat( renderer::rhi::Format::eRGBA32_FLOAT )
            .AddColorFormat( renderer::rhi::Format::eRGBA8_UNORM )
            .AddColorFormat( renderer::rhi::Format::eRGBA8_UNORM )
            .AddColorFormat( renderer::rhi::Format::eRGBA16_FLOAT )
            .AddColorFormat( renderer::rhi::Format::eRGBA8_UNORM )
            .PushShader( "GBuffer_Frag.slang", FGStageType::ePixel ) };
        info.mGBufferPipelines = CreateGeometryPipelines( graph, scene, "GBuffer", pipeline, "GBuffer_Vert.slang", "GBuffer_TaskMesh.slang" );

        {
            const auto &prepassData{ graph.GetData<PrepassModuleInfo>() };
            const auto &view{ graph.GetData<GeometryViewInfo>() };
            const auto &cameraPassData{ graph.GetData<CameraModuleInfo>() };

            auto task{ FGTask::Raster( "GBuffer" ) };

            task.ColorAttachment( prepassData.mGBufferColorTarget )
                .ColorAttachment( prepassData.mGBufferPositionTarget )
                .ColorAttachment( prepassData.mGBufferNormalTarget )
                .ColorAttachment( prepassData.mGBufferContourTarget )
                .ColorAttachment( prepassData.mGBufferEmissiveTarget );

            task.DepthAttachment( prepassData.mPrepassDepthTarget, FGResourceAccess::eRead );
            task.Reads( FGPipelineStage::eVertexShader, cameraPassData.mCameraData );

            if ( scene.mUseMeshShaders ) {
                task.Reads( FGPipelineStage::eMeshShader, cameraPassData.mCameraData );
            }

            UseGeometryDraws( task, scene, view, GeometryStream::eFinal );

            graph.AddTask( task.Executes( [this]( RasterContext &ctx, core::Blackboard &b ) -> void {
                const auto &prepassData{ b.Get<PrepassModuleInfo>() };
                const auto &scene{ b.Get<GeometrySceneInfo>() };
                const auto &view{ b.Get<GeometryViewInfo>() };
                const auto &cameraPassData{ b.Get<CameraModuleInfo>() };

                // Matches GBuffer_Vert / GBuffer_TaskMesh DrawParams.
                struct DrawParams {
                    core::u64 mScene{};
                    core::u64 mInstances{};

                    core::u64 mMaterials{};
                    core::u64 mCamera{};
                    core::u32 mBasicSamplerID{};
                } params{
                    .mMaterials = ctx.GetAddress( scene.mMaterialBuffer ),
                    .mCamera = ctx.GetAddress( cameraPassData.mCameraData ),
                    .mBasicSamplerID = ctx.GetSampler( scene.mMaterialSampler ),
                };

                const auto dimensions{ InferDimensions( mResolution ) };

                const auto graphicsState{ RenderBeginDescription{}
                    .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( dimensions.first ), core::as<core::i32>( dimensions.second ) } )
                    .AddDepthTarget( prepassData.mPrepassDepthTarget, renderer::rhi::LoadOp::eLoad )
                    .AddRenderTarget( prepassData.mGBufferPositionTarget, renderer::rhi::kColorBlack, renderer::rhi::LoadOp::eClear )
                    .AddRenderTarget( prepassData.mGBufferNormalTarget, renderer::rhi::kColorBlack, renderer::rhi::LoadOp::eClear )
                    .AddRenderTarget( prepassData.mGBufferColorTarget, renderer::rhi::kColorBlack, renderer::rhi::LoadOp::eClear )
                    .AddRenderTarget( prepassData.mGBufferEmissiveTarget, renderer::rhi::kColorBlack, renderer::rhi::LoadOp::eClear )
                    .AddRenderTarget( prepassData.mGBufferContourTarget, renderer::rhi::Color{ 0, 0, 0, 0 }, renderer::rhi::LoadOp::eClear ) };
                ctx.BeginRender( graphicsState );

                ctx.SetViewport( renderer::rhi::ViewportState{}
                        .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<core::f32>( dimensions.first ), core::as<core::f32>( dimensions.second ) ) ) );

                // BLEND meshes may contain opaque pixels. The shader keeps
                // exactly the coverage accepted by the depth prepass.
                // Path tracing needs these attachments for debug views/contours,
                // but ordinary traced frames need not shade all meshes again.
                // Always clear them: particle emission can subsequently load its
                // attachment even when no material-preview geometry is requested.
                if ( mGBufferGeometryEnabled || scene.mHasStylizedContours ) {
                    const auto addresses{ GetGeometryAddresses( ctx, scene, view, GeometryStream::eFinal ) };

                    for ( const auto geometryClass: { GeometryClass::eOpaque, GeometryClass::eMask, GeometryClass::eBlend } ) {
                        RecordGeometryClass( ctx, scene, view, addresses, GeometryStream::eFinal, geometryClass, prepassData.mGBufferPipelines, params );
                    }
                }

                ctx.EndRender();
            } ) );
        }
    }

    auto PrepassModule::RegisterDepthPrepass( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        PrepassModuleInfo &info{ graph.GetOrCreate<PrepassModuleInfo>() };
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };

        auto dimensions{ InferDimensions( mResolution ) };

        // Both paths now carry ( instance slot, mesh triangle ), so the visibility buffer no
        // longer depends on mesh shaders.
        info.mVisibilityBufferEnabled = mVisibilityBufferRequested;

        // Color attachment for debugging. The visibility resolve writes it in compute.
        auto colorUsage{ renderer::rhi::TextureUsageFlagsBits::RenderTarget | renderer::rhi::TextureUsageFlagsBits::ShaderResource };

        if ( info.mVisibilityBufferEnabled ) {
            colorUsage |= renderer::rhi::TextureUsageFlagsBits::UnorderedAccess;
        }

        auto colorImage{ FGTextureDescription{}
            .SetName( "DepthPrepass_ColorImage01" )
            .SetWidth( core::as<core::i32>( dimensions.first ) )
            .SetHeight( core::as<core::i32>( dimensions.second ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetUsage( colorUsage )
            .SetFormat( renderer::rhi::Format::eRGBA8_UNORM ) };
        info.mDepthPrepassColorTarget = graph.Create( colorImage );

        if ( info.mVisibilityBufferEnabled ) {
            info.mVisibilityTarget = graph.Create( FGTextureDescription{}
                .SetName( "VisibilityBuffer_IDs" )
                .SetWidth( core::as<core::i32>( dimensions.first ) )
                .SetHeight( core::as<core::i32>( dimensions.second ) )
                .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
                .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | renderer::rhi::TextureUsageFlagsBits::ShaderResource )
                .SetFormat( renderer::rhi::Format::eRG32_UINT ) );
        }

        auto depthImage{ FGTextureDescription{}
            .SetName( "DepthPrepass_DepthImage01" )
            .SetWidth( core::as<core::i32>( dimensions.first ) )
            .SetHeight( core::as<core::i32>( dimensions.second ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::DepthTarget |
                           renderer::rhi::TextureUsageFlagsBits::ShaderResource | renderer::rhi::TextureUsageFlagsBits::CopySource )
            .SetFormat( renderer::rhi::Format::eD32 ) };
        info.mPrepassDepthTarget = graph.Create( depthImage );

        const auto depthPipeline{ FGPipelineDescription{}
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetDepthFormat( renderer::rhi::Format::eD32 )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthWrite( true )
            .SetDepthTest( true )
            .AddColorFormat( renderer::rhi::Format::eRGBA8_UNORM )
            .PushShader( "ZPass_Frag.slang", FGStageType::ePixel ) };
        info.mDepthPipelines = CreateGeometryPipelines( graph, scene, "DepthPrePass", depthPipeline, "ZPass_Vert.slang", "ZPass_TaskMesh.slang" );

        if ( info.mVisibilityBufferEnabled ) {
            auto visibilityPipeline{ FGPipelineDescription{}
                .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
                .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
                .SetDepthFormat( renderer::rhi::Format::eD32 )
                .SetCullMode( renderer::rhi::CullMode::eNone )
                .SetDepthWrite( true )
                .SetDepthTest( true )
                .AddColorFormat( renderer::rhi::Format::eRG32_UINT )
                .PushShader( "VisibilityBuffer_OpaqueFrag.slang", FGStageType::ePixel ) };

            // Opaque instances: no discard in the fragment shader, so depth is tested early.
            info.mVisibilityPipelines = CreateGeometryPipelines( graph, scene, "VisibilityBuffer", visibilityPipeline,
                "VisibilityBuffer_Vert.slang", "VisibilityBuffer_TaskMesh.slang" );

            // MASK/BLEND instances: the alpha test needs the discarding fragment shader.
            visibilityPipeline.PushShader( "VisibilityBuffer_Frag.slang", FGStageType::ePixel );
            info.mVisibilityCoveragePipelines = CreateGeometryPipelines( graph, scene, "VisibilityBuffer_Coverage", visibilityPipeline,
                "VisibilityBuffer_Vert.slang", "VisibilityBuffer_TaskMesh.slang" );
        }

        // With occlusion culling this draws last frame's visible set; the Hi-Z of its depth
        // then culls the rest, which RegisterOcclusionRecovery adds.
        const auto &view{ graph.GetData<GeometryViewInfo>() };
        RegisterDepthStream( graph, "DepthPrePass", view.mOcclusion ? GeometryStream::eSeed : GeometryStream::eFinal, true );
    }

    auto PrepassModule::RegisterOcclusionRecovery( FrameGraph &graph ) -> void {
        const auto &view{ graph.GetData<GeometryViewInfo>() };

        if ( view.mOcclusion ) {
            RegisterDepthStream( graph, "DepthPrePass_Recovery", GeometryStream::eRecovery, false );
        }
    }

    auto PrepassModule::RegisterDepthStream( FrameGraph &graph, const char *name, GeometryStream stream, bool clear ) -> void {
        const auto &prepassData{ graph.GetData<PrepassModuleInfo>() };
        const auto &cameraPassData{ graph.GetData<CameraModuleInfo>() };
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        const auto &view{ graph.GetData<GeometryViewInfo>() };

        auto task{ FGTask::Raster( name ) };
        task.ColorAttachment( prepassData.mVisibilityBufferEnabled ? prepassData.mVisibilityTarget : prepassData.mDepthPrepassColorTarget )
            .DepthAttachment( prepassData.mPrepassDepthTarget )
            .Reads( FGPipelineStage::ePixelShader, scene.mMaterialBuffer )
            .Reads( FGPipelineStage::eVertexShader, cameraPassData.mCameraData );

        if ( scene.mUseMeshShaders ) {
            task.Reads( FGPipelineStage::eMeshShader, cameraPassData.mCameraData );
        }

        UseGeometryDraws( task, scene, view, stream );

        graph.AddTask( task.Executes( [this, stream, clear]( RasterContext &ctx, core::Blackboard &b ) -> void {
            const auto &prepassData{ b.Get<PrepassModuleInfo>() };
            const auto &cameraPassData{ b.Get<CameraModuleInfo>() };
            const auto &scene{ b.Get<GeometrySceneInfo>() };
            const auto &view{ b.Get<GeometryViewInfo>() };

            // Matches ZPass DrawParams and VisibilityDrawParams.
            struct DrawParams {
                core::u64 mScene{};
                core::u64 mInstances{};

                core::u64 mCamera{};
                core::u64 mMaterials{};
                core::u32 mBasicSamplerID{};
            } params{
                .mCamera = ctx.GetAddress( cameraPassData.mCameraData ),
                .mMaterials = ctx.GetAddress( scene.mMaterialBuffer ),
                .mBasicSamplerID = ctx.GetSampler( scene.mMaterialSampler ),
            };

            const auto dimensions{ InferDimensions( mResolution ) };
            const bool visibilityBuffer{ prepassData.mVisibilityBufferEnabled };
            const auto load{ clear ? renderer::rhi::LoadOp::eClear : renderer::rhi::LoadOp::eLoad };

            // The debug color clears to black; hardware depth uses ordinary Z (far = 1).
            // The visibility IDs clear to zero; the resolve treats far depth as empty.
            ctx.BeginRender( RenderBeginDescription{}
                .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( dimensions.first ), core::as<core::i32>( dimensions.second ) } )
                .AddDepthTarget( prepassData.mPrepassDepthTarget, load )
                .AddRenderTarget( visibilityBuffer ? prepassData.mVisibilityTarget : prepassData.mDepthPrepassColorTarget,
                    visibilityBuffer ? renderer::rhi::Color{ 0, 0, 0, 0 } : renderer::rhi::kColorBlack, load ) );

            ctx.SetViewport( renderer::rhi::ViewportState{}
                .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<core::f32>( dimensions.first ), core::as<core::f32>( dimensions.second ) ) ) );

            const auto addresses{ GetGeometryAddresses( ctx, scene, view, stream ) };

            if ( visibilityBuffer ) {
                // Opaque first, so coverage fragments are mostly rejected by early depth.
                RecordGeometryClass( ctx, scene, view, addresses, stream, GeometryClass::eOpaque, prepassData.mVisibilityPipelines, params );
                RecordGeometryClass( ctx, scene, view, addresses, stream, GeometryClass::eMask, prepassData.mVisibilityCoveragePipelines, params );
                RecordGeometryClass( ctx, scene, view, addresses, stream, GeometryClass::eBlend, prepassData.mVisibilityCoveragePipelines, params );
            }
            else {
                // The shader separates opaque coverage from fractional opacity, rather than
                // discarding whole BLEND meshes here.
                for ( const auto geometryClass: { GeometryClass::eOpaque, GeometryClass::eMask, GeometryClass::eBlend } ) {
                    RecordGeometryClass( ctx, scene, view, addresses, stream, geometryClass, prepassData.mDepthPipelines, params );
                }
            }

            ctx.EndRender();
        } ) );
    }

    auto PrepassModule::RegisterVisibilityResolve( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();
        auto &info{ graph.GetOrCreate<PrepassModuleInfo>() };

        info.mVisibilityResolvePipeline = graph.Create( FGPipelineDescription{}
            .SetName( "VisibilityBuffer_ResolvePipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eCompute )
            .PushShader( "VisibilityBufferResolve_Comp.slang", FGStageType::eCompute ) );

        {
            const auto &prepassData{ graph.GetData<PrepassModuleInfo>() };
            const auto &scene{ graph.GetData<GeometrySceneInfo>() };
            const auto &cameraPassData{ graph.GetData<CameraModuleInfo>() };

            auto task{ FGTask::Compute( "VisibilityBuffer_Resolve" ) };

            for ( const auto target: { prepassData.mGBufferPositionTarget, prepassData.mGBufferNormalTarget,
                      prepassData.mGBufferColorTarget, prepassData.mGBufferEmissiveTarget,
                      prepassData.mGBufferContourTarget, prepassData.mDepthPrepassColorTarget } ) {
                task.Writes( target );
            }

            task.Reads( prepassData.mVisibilityTarget )
                .Reads( prepassData.mPrepassDepthTarget )
                .Reads( cameraPassData.mCameraData );

            // The resolve re-fetches each pixel's triangle: scene tables plus its indices.
            UseGeometryScene( task, scene, FGPipelineStage::eComputeShader );
            task.Reads( scene.mIndexBuffer );

            graph.AddTask( task.Executes( [this]( ComputeContext &ctx, core::Blackboard &b ) -> void {
                const auto &prepassData{ b.Get<PrepassModuleInfo>() };
                const auto &scene{ b.Get<GeometrySceneInfo>() };
                const auto &cameraPassData{ b.Get<CameraModuleInfo>() };

                // Same condition as the forward G-buffer pass: guides are cleared
                // when neither material previews nor contours need geometry.
                const bool geometryEnabled{ mGBufferGeometryEnabled || scene.mHasStylizedContours };

                // Matches VisibilityBufferResolve_Comp VisibilityResolveParameters.
                struct Parameters {
                    core::u64 mScene{};
                    core::u64 mCamera{};
                    core::u64 mMaterials{};
                    core::u32 mVisibility{};
                    core::u32 mDepth{};
                    core::u32 mPosition{};
                    core::u32 mNormal{};
                    core::u32 mColor{};
                    core::u32 mEmissive{};
                    core::u32 mContour{};
                    core::u32 mDepthColor{};
                    core::u32 mSampler{};
                    core::u32 mGeometryEnabled{};
                } parameters{
                    .mScene = ctx.GetAddress( scene.mSceneBuffer ),
                    .mCamera = ctx.GetAddress( cameraPassData.mCameraData ),
                    .mMaterials = ctx.GetAddress( scene.mMaterialBuffer ),
                    .mVisibility = ctx.GetSRV( prepassData.mVisibilityTarget ),
                    .mDepth = ctx.GetSRV( prepassData.mPrepassDepthTarget ),
                    .mPosition = ctx.GetUAV( prepassData.mGBufferPositionTarget ),
                    .mNormal = ctx.GetUAV( prepassData.mGBufferNormalTarget ),
                    .mColor = ctx.GetUAV( prepassData.mGBufferColorTarget ),
                    .mEmissive = ctx.GetUAV( prepassData.mGBufferEmissiveTarget ),
                    .mContour = ctx.GetUAV( prepassData.mGBufferContourTarget ),
                    .mDepthColor = ctx.GetUAV( prepassData.mDepthPrepassColorTarget ),
                    .mSampler = ctx.GetSampler( scene.mMaterialSampler ),
                    .mGeometryEnabled = geometryEnabled ? 1u : 0u,
                };

                const auto dimensions{ InferDimensions( mResolution ) };
                const core::u32 width{ core::as<core::u32>( dimensions.first ) };
                const core::u32 height{ core::as<core::u32>( dimensions.second ) };

                ctx.Bind( prepassData.mVisibilityResolvePipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( ( width + 7 ) / 8, ( height + 7 ) / 8, 1 );
            } ) );
        }
    }
}// namespace mikoto::renderer
