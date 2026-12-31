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
#include <EASTL/algorithm.h>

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
#include <Renderer/ForwardRenderer/Passes/WaterRefractionModule.hh>
#include <Renderer/Rhi/Utility.hh>

#include <Scene/Components/ScreenContent.hh>
#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    // Threads per group of LightCullingAABBGen_Comp, across and down.
    static constexpr core::u32 kClusterGroupSize{ 8 };

    // Matches ClusterBounds in base/ClusterGrid_Helpers.slang.
    struct ClusterBounds {
        core::float4 mCenter{};
        core::float4 mHalfSize{};
    };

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

        graph.AddTask( FGTask::Raster( name, PrepassModule::kTablePassGroup )
            .ColorAttachment( texture )
            .RunsWhenWoken()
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

        const eastl::string copyName{ name + "_Readback" };
        graph.AddTask( FGTask::Transfer( copyName, PrepassModule::kTablePassGroup )
            .CopySource( texture )
            .CopyDestination( readback )
            .RunsWhenWoken()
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

        // Known at registration, for the passes that index the clusters before the lights are sorted ( decals ).
        info.mClusterGrid = GetClusterGrid( rhi::GetRenderDimensions( mResolution ) );
        info.mClusterBounds = graph.Create( FGBufferDescription{}
            .SetName( "LightCulling_ClusterBounds" )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured )
            .SetElementsSize( info.mClusterGrid.w, sizeof( ClusterBounds ) )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        auto pipelineBuilder{ FGPipelineDescription{}
            .SetName( "AABBCluster_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eCompute )
            .PushShader( "LightCullingAABBGen_Comp.slang", FGStageType::eCompute ) };
        info.mAabbGenPipeline = graph.Create( pipelineBuilder );

        const auto &camera{ graph.GetData<CameraModuleInfo>() };

        graph.AddTask( FGTask::Compute( "ClusterAabbConstruct", kLightPassGroup )
            .Writes( info.mClusterBounds )
            .Reads( camera.mCameraData )
            .Executes( []( ComputeContext &ctx, core::Blackboard &blackboard ) -> void {
                const auto &aabbData{ blackboard.Get<PrepassModuleInfo>() };
                const auto &cameraData{ blackboard.Get<CameraModuleInfo>() };

                struct ComputeParams {
                    core::uint4 mGrid{};
                    core::u64 mBounds{};
                    core::u64 mCameraInfoBuffer{};
                } params{
                    .mGrid = aabbData.mClusterGrid,
                    .mBounds = ctx.GetAddress( aabbData.mClusterBounds ),
                    .mCameraInfoBuffer = ctx.GetAddress( cameraData.mCameraData )
                };

                ctx.SetParameters( params );
                ctx.Bind( aabbData.mAabbGenPipeline );

                ctx.Dispatch( ( params.mGrid.x + kClusterGroupSize - 1 ) / kClusterGroupSize, ( params.mGrid.y + kClusterGroupSize - 1 ) / kClusterGroupSize, params.mGrid.z );
            } ) );
    }

    auto PrepassModule::RegisterLightCulling( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        auto &info{ graph.GetOrCreate<PrepassModuleInfo>() };

        const auto lightBuffer{ [&]( const char *name, const usize bytes ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
                .SetSizeBytes( bytes )
                .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        } };
        info.mLightReaches = lightBuffer( "LightCulling_Reaches", sizeof( LightReach ) );
        info.mLightDetails = lightBuffer( "LightCulling_Details", sizeof( LightDetails ) );

        mLightLists.CreateResources( graph, "LightCulling", kLightPassGroup );
        info.mLightLists = mLightLists.GetLists();
        info.mLightIndices = mLightLists.GetIndices();

        info.mLightGrid = graph.Create( FGBufferDescription{}
            .SetName( "LightCulling_Frame" )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( sizeof( LightGridFrame ) )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        info.mAreaEmissionSampler = graph.Create( FGSamplerDescription{}
            .SetName( "AreaLight_EmissionSampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetMipLevels( 32.0f )
            .SetWrap( rhi::SamplerWrapMode::eRepeat ) );

        info.mLightProfiles = graph.Create( FGTextureDescription{}
            .SetName( "Lights_IesProfiles" )
            .SetWidth( kIesHorizontalSamples )
            .SetHeight( kIesVerticalSamples )
            .SetDepth( kMaxLightProfiles )
            .SetDimensions( rhi::TextureDimension::eTexture3D )
            .SetFormat( rhi::Format::eR32_FLOAT )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopyDest ) );

        // A new graph has a new texture.
        mAreProfilesChanged = true;

        graph.AddTask( FGTask::Transfer( "Lights_IesProfiles", kLightPassGroup )
            .CopyDestination( info.mLightProfiles )
            .RunsWhen( [this] { return mAreProfilesChanged; } )
            .Executes( [this, texture = info.mLightProfiles]( TransferContext &context, core::Blackboard & ) {
                UploadProfiles( context, texture );
            } ) );

        auto prepare{ FGTask::Transfer( "LightCulling_Prepare", kLightPassGroup )
            .CopyDestination( info.mLightReaches )
            .CopyDestination( info.mLightDetails ) };
        mLightLists.DeclareResize( prepare );

        graph.AddTask( prepare.Executes( [this]( TransferContext &ctx, core::Blackboard &blackboard ) -> void {
                auto &data{ blackboard.Get<PrepassModuleInfo>() };
                const auto *atmosphere{ blackboard.TryGet<AtmosphereModuleInfo>() };
                SetupLightList( ctx, data, atmosphere ? atmosphere->mSunLight : eastl::nullopt );

                const auto count{ eastl::max( mActiveLights, 1u ) };
                ( void )ctx.EnsureBufferCapacity( data.mLightReaches, count * sizeof( LightReach ) );
                ( void )ctx.EnsureBufferCapacity( data.mLightDetails, count * sizeof( LightDetails ) );
                mLightLists.Resize( ctx, data.mClusterGrid.w );

                data.mActiveLightCount = mActiveLights;
                data.mCpuLights = mLights.data();
                data.mCpuLightObjects = mLightObjects.data();
                data.mCpuLightBodies = mLightBodies.data();
                data.mShadowRecordCount = 0;

                // Records keep their place from the whole scene's lights, of which only some are here.
                for ( const auto &light: mLights ) {
                    data.mShadowRecordCount = eastl::max( data.mShadowRecordCount, core::as<core::u32>( light.mShadowIndex + 1 ) );
                }
            } ) );

        graph.AddTask( FGTask::Transfer( "LightCulling_Upload", kLightPassGroup )
            .CopyDestination( info.mLightReaches )
            .CopyDestination( info.mLightDetails )
            .CopyDestination( info.mLightGrid )
            .CopySource( info.mLightLists )
            .CopySource( info.mLightIndices )
            .Executes( [this]( TransferContext &context, core::Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<PrepassModuleInfo>() };

                context.UploadValue( info.mLightGrid, 0, LightGridFrame{
                    .mLists = context.GetAddress( info.mLightLists ),
                    .mIndices = context.GetAddress( info.mLightIndices ),
                    .mReaches = context.GetAddress( info.mLightReaches ),
                    .mDetails = context.GetAddress( info.mLightDetails ),
                    .mGrid = info.mClusterGrid,
                    .mSunCount = mSunCount,
                    .mViewCount = mViewLightCount,
                    .mLightCount = mActiveLights,
                    .mCapacity = mLightLists.GetCapacity(),
                } );

                if ( mActiveLights != 0 ) {
                    context.UploadArray( info.mLightReaches, 0, mLightReaches );
                    context.UploadArray( info.mLightDetails, 0, mLightDetails );
                }
            } ) );

        mLightLists.RegisterBinning( graph, ClusterBinningDescription{
            .mShader = "LightCulling_Comp.slang",
            .mReads = [reaches = info.mLightReaches, details = info.mLightDetails]( FGTask &task ) {
                task.Reads( reaches )
                    .Reads( details );
            },
            .mItems = info.mLightGrid,
            .mItemCount = [this] { return mViewLightCount - mSunCount; },
        } );
    }

    // LightParameters.mAreaEmission.z on a point or spot light with an IES profile
    // ( kLightProfileIes in PunctualLighting_Helpers.slang ).
    static constexpr u32 kLightProfileIes{ 2 };

    /**
     * Gives a point or spot light its IES profile, if it has one: the photometric axis ( the profile's nadir )
     * in mAreaAxisY and the zero horizontal angle in mAreaAxisX, the entity's x made perpendicular to it.
     * Each view adds where its own texture has the profile.
     */
    static auto AttachIesProfile( 
        const LightObject &light, const float3 &axis, 
        const float4x4 &world, LightParameters &record, eastl::shared_ptr<const IesProfile> &shared ) -> void 
    {
        const auto &profile{ light.GetIesProfile() };
        const f32 axisLength{ glm::length( axis ) };

        if ( !profile || axisLength <= 0.0f ) {
            return;
        }

        const float3 nadir{ axis / axisLength };
        float3 tangent{ float3{ world[0] } - nadir * glm::dot( float3{ world[0] }, nadir ) };
        tangent = glm::dot( tangent, tangent ) > 0.0f ? glm::normalize( tangent ) : glm::normalize( glm::cross( nadir, glm::abs( nadir.y ) < 0.9f ? float3{ 0, 1, 0 } : float3{ 1, 0, 0 } ) );

        shared = profile;
        record.mAreaEmission = { 0xffffffffu, 0xffffffffu, kLightProfileIes, 0u };
        record.mAreaAxisX = float4{ tangent, 0.0f };
        record.mAreaAxisY = float4{ nadir, 0.0f };
    }

    auto PrepassModule::PrepareLights() -> void {
        if ( mScene ) {
            PrepareWorld();
            AssignProfileSlices();
        }
    }

    auto PrepassModule::PrepareWorld() -> void {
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
        eastl::array<core::u32, 4> shadowSlots{};

        for ( auto &lightEntity: lightsView ) {
            const scene::TagComponent &tag{ registry.get<scene::TagComponent>( lightEntity ) };
            const scene::LightComponent &lightComp{ registry.get<scene::LightComponent>( lightEntity ) };
            const scene::TransformComponent &transformCom{ registry.get<scene::TransformComponent>( lightEntity ) };

            if ( core::as<core::usize>( lightsCount ) == common.mLights.size() ) {
                common.mLights.emplace_back();
                common.mEmissionTextures.emplace_back();
                common.mProfiles.emplace_back();
                common.mActorIDs.emplace_back();
                common.mBodyIDs.emplace_back();
            }

            common.mEmissionTextures[lightsCount] = {};
            common.mProfiles[lightsCount].reset();
            common.mActorIDs[lightsCount] = tag.GetGuid();
            common.mBodyIDs[lightsCount] = tag.GetGuid();
            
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
                    AttachIesProfile( point, -float3{ world[1] }, world, uboLight, common.mProfiles[lightsCount] );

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
                    AttachIesProfile( spot, spot.GetWorldDirection( world ), world, uboLight, common.mProfiles[lightsCount] );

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
                    castsShadows = area.IsShadowCaster();

                    if ( const auto source{ core::as<core::u32>( area.GetEmissionSourceEntityID() ) }; source != 0 ) {
                        common.mBodyIDs[lightsCount] = source;
                    }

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
                            sourceMaterial->RequestTextures();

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

            const bool isSun{ type == core::as<core::i32>( LightType::eDirectional ) };

            if ( castsShadows && ( !isSun || shadowSlots[type] < kMaxShadowSuns ) ) {
                uboLight.mShadowSlot = shadowSlots[type]++;
                uboLight.mShadowIndex = as<core::i32>( isSun ? uboLight.mShadowSlot : kMaxShadowSuns );
            }

            ++lightsCount;
        }

        // Reuse the regular point-light path for ground/character illumination.
        // The flash state is shared with the cloud shader; no helper scene entities.
        for ( const auto [entity, cloud, tag, transform]: registry.view<CloudComponent, TagComponent, TransformComponent>().each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            const auto flash{ cloud.GetLightningState( mScene->GetTime().mSimulationTime, transform.GetWorldTransform() ) };
            if ( flash.mColorIntensity.w <= 0 ) {
                continue;
            }

            if ( core::as<core::usize>( lightsCount ) == common.mLights.size() ) {
                common.mLights.emplace_back();
                common.mEmissionTextures.emplace_back();
                common.mProfiles.emplace_back();
                common.mActorIDs.emplace_back();
                common.mBodyIDs.emplace_back();
            }

            common.mEmissionTextures[lightsCount] = {};
            common.mProfiles[lightsCount].reset();
            common.mActorIDs[lightsCount] = tag.GetGuid();
            common.mBodyIDs[lightsCount] = tag.GetGuid();
            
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
        common.mProfiles.resize( lightsCount );
        common.mActorIDs.resize( lightsCount );
        common.mBodyIDs.resize( lightsCount );
        common.mShadowLights = shadowSlots;
        common.mPreparedWorldRevision = worldRevision;
        common.mPreparedGeometryRevision = geometryRevision;
        common.mPreparedSettingsRevision = state->GetRevision();
    }

    auto GetLightReach( const LightParameters &light ) -> f32 {
        if ( light.mActiveLightType != as<i32>( LightType::eAreaLight ) ) {
            return light.mRadius;
        }

        // The extents of the shapes, as in LightCulling_Comp.slang.
        const auto shape{ static_cast<AreaLightShape>( as<u32>( light.mPosition.w ) ) };
        const f32 extent{ shape == AreaLightShape::eRectangle ? glm::length( float2{ light.mAreaAxisX.w, light.mAreaAxisY.w } ) :
            ( shape == AreaLightShape::eTube ? light.mAreaAxisX.w : 0.0f ) + light.mPadding };
        return light.mRadius + extent;
    }

    auto GetLightScreenShare( const LightParameters &light, const scene::Camera &camera ) -> f32 {
        const auto reach{ GetLightReach( light ) };
        const auto &projection{ camera.GetProjection() };
        const bool isOrthographic{ projection[3][3] != 0.0f };
        const auto distance{ isOrthographic ? 1.0f : glm::distance( camera.GetPosition(), float3{ light.mPosition } ) };
        return glm::min( reach * glm::abs( projection[1][1] ) / glm::max( distance, 1e-3f ), 1.0f );
    }

    // Whether a sphere touches a clip volume. The rows of the matrix are its planes: for a point p
    // inside, w +- x, w +- y, z and w - z of M p are all positive.
    static auto IsSphereInside( const float4x4 &viewProjection, const float3 &center, const f32 radius ) -> bool {
        const auto rows{ glm::transpose( viewProjection ) };
        const eastl::array<float4, 6> planes{ rows[3] + rows[0], rows[3] - rows[0], rows[3] + rows[1], rows[3] - rows[1], rows[2], rows[3] - rows[2] };

        return eastl::all_of( planes.begin(), planes.end(), [&]( const float4 &plane ) {
            return glm::dot( float3{ plane }, center ) + plane.w >= -radius * glm::length( float3{ plane } );
        } );
    }

    auto PrepassModule::SetupLightList(
        TransferContext &ctx, const PrepassModuleInfo &info, eastl::optional<core::u32> sunLight ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        mLights.clear();
        mLightObjects.clear();
        mLightBodies.clear();
        mLightReaches.clear();
        mLightDetails.clear();
        mSunCount = 0;
        mViewLightCount = 0;
        mActiveLights = 0;

        if ( !mScene ) {
            return;
        }

        const auto &common{ mScene->GetRenderState()->GetLights() };

        // Only descriptor-bearing records are view-local. Transform extraction,
        // area-emitter geometry, shadow slot assignment and lightning run once.
        const auto append{ [&]( core::usize index ) {
            auto &light{ mLights.emplace_back( common.mLights[index] ) };
            mLightObjects.push_back( common.mActorIDs[index] );
            mLightBodies.push_back( common.mBodyIDs[index] );

            if ( light.mActiveLightType == as<i32>( LightType::eDirectional ) ) {
                light.mDirection.w = sunLight && common.mActorIDs[index] == *sunLight ? 1.0f : 0.0f;
            }

            if ( const auto &texture{ common.mEmissionTextures[index] } ) {
                light.mAreaEmission.x = ctx.GetExternalSRV( texture );
                light.mAreaEmission.y = ctx.GetSampler( info.mAreaEmissionSampler );
            }

            if ( const auto slice{ FindProfileSlice( common.mProfiles[index] ) } ) {
                light.mAreaEmission.x = ctx.GetSRV( info.mLightProfiles );
                light.mAreaEmission.y = ctx.GetSampler( info.mAreaEmissionSampler );
                light.mAreaEmission.w = *slice;
            }
        } };

        // The order of LightGridFrame: suns, lights in the view, lights only a wider capture sees.
        // Everything else lights nothing this frame.
        mCaptureLights.clear();

        for ( core::usize index{}; index < common.mLights.size(); ++index ) {
            if ( common.mLights[index].mActiveLightType == as<i32>( LightType::eDirectional ) ) {
                append( index );
            }
        }

        mSunCount = as<u32>( mLights.size() );

        const auto view{ mCamera ? mCamera->GetViewProjection() : float4x4{ 1.0f } };
        const auto capture{ glm::scale( float4x4{ 1.0f }, float3{ 1.0f / kWaterRefractionGuardBand, 1.0f / kWaterRefractionGuardBand, 1.0f } ) * view };

        for ( core::usize index{}; index < common.mLights.size() && mLights.size() < kMaxActiveLights; ++index ) {
            const auto &light{ common.mLights[index] };

            if ( light.mActiveLightType == as<i32>( LightType::eDirectional ) ) {
                continue;
            }

            const float3 position{ light.mPosition };
            const f32 reach{ GetLightReach( light ) };

            if ( !mCamera || IsSphereInside( view, position, reach ) ) {
                append( index );
            }
            else if ( IsSphereInside( capture, position, reach ) ) {
                mCaptureLights.push_back( index );
            }
        }

        mViewLightCount = as<u32>( mLights.size() );

        for ( const auto index: mCaptureLights ) {
            append( index );
        }

        mActiveLights = as<u32>( mLights.size() );
        RankShadowLamps();

        for ( const auto &light: mLights ) {
            mLightReaches.push_back( {
                .mPosition = light.mPosition,
                .mDirection = light.mDirection,
                .mCutOff = light.mCutOff,
                .mOuterCutOff = light.mOuterCutOff,
                .mRadius = light.mRadius,
                .mActiveLightType = light.mActiveLightType,
            } );
            mLightDetails.push_back( {
                .mDiffuse = light.mDiffuse,
                .mAreaAxisX = light.mAreaAxisX,
                .mAreaAxisY = light.mAreaAxisY,
                .mAreaEmission = light.mAreaEmission,
                .mAreaEmissionUv = light.mAreaEmissionUv,
                .mIntensity = light.mIntensity,
                .mShadowIndex = light.mShadowIndex,
                .mShadowSlot = light.mShadowSlot,
                .mPadding = light.mPadding,
            } );
        }
    }

    auto PrepassModule::FindProfileSlice( const eastl::shared_ptr<const IesProfile> &profile ) const -> eastl::optional<u32> {
        if ( !profile ) {
            return {};
        }

        const auto *found{ eastl::find( mProfileSlices.begin(), mProfileSlices.end(), profile ) };
        return found != mProfileSlices.end() ? eastl::optional{ as<u32>( found - mProfileSlices.begin() ) } : eastl::nullopt;
    }

    auto PrepassModule::AssignProfileSlices() -> void {
        const auto &profiles{ mScene->GetRenderState()->GetLights().mProfiles };

        for ( auto &slice: mProfileSlices ) {
            if ( slice && eastl::find( profiles.begin(), profiles.end(), slice ) == profiles.end() ) {
                slice.reset();
            }
        }

        bool hasTooMany{};

        for ( const auto &profile: profiles ) {
            if ( !profile || FindProfileSlice( profile ) ) {
                continue;
            }

            auto *free{ eastl::find( mProfileSlices.begin(), mProfileSlices.end(), nullptr ) };

            if ( free == mProfileSlices.end() ) {
                hasTooMany = true;
                break;
            }

            *free = profile;
            mAreProfilesChanged = true;
        }

        if ( hasTooMany && !mHasTooManyProfiles ) {
            MKT_CORE_LOGGER_ERROR( "Lights can have {} different IES profiles at once; the rest shine evenly.", kMaxLightProfiles );
        }

        mHasTooManyProfiles = hasTooMany;
    }

    auto PrepassModule::UploadProfiles( TransferContext &context, const FGTextureHandle texture ) -> void {
        eastl::vector<f32> values( usize{ kIesSampleCount } * kMaxLightProfiles );

        for ( usize slice{}; slice < mProfileSlices.size(); ++slice ) {
            if ( const auto &profile{ mProfileSlices[slice] } ) {
                eastl::copy( profile->mValues.begin(), profile->mValues.end(), values.begin() + slice * kIesSampleCount );
            }
        }

        context.UploadTexture( texture, values.data(), values.size() * sizeof( f32 ) );
        mAreProfilesChanged = false;
    }

    // The lamps that light most of the picture come first in line for shadow maps:
    //
    //   share of the picture's height, squared, x sqrt( brightness half way to the end of its reach )
    //
    // Brightness counts less than size: a dark shadow missing in half the picture is worse than one missing in a corner.
    auto PrepassModule::RankShadowLamps() -> void {
        mShadowLamps.clear();

        for ( u32 index{}; index < mActiveLights; ++index ) {
            auto &light{ mLights[index] };

            if ( light.mShadowIndex < as<i32>( kMaxShadowSuns ) ) {
                continue;
            }

            light.mShadowIndex = -1;

            if ( mCamera && index < mViewLightCount ) {
                const auto share{ GetLightScreenShare( light, *mCamera ) };
                const auto halfWay{ glm::max( light.mRadius * 0.5f, 0.1f ) };
                const auto color{ glm::max( light.mDiffuse.x, glm::max( light.mDiffuse.y, light.mDiffuse.z ) ) };
                mShadowLamps.push_back( { share * share * glm::sqrt( glm::max( color * light.mIntensity, 0.0f ) ) / halfWay, index } );
            }
        }

        const auto count{ eastl::min<usize>( mShadowLamps.size(), kMaxShadowLamps ) };
        eastl::partial_sort( mShadowLamps.begin(), mShadowLamps.begin() + count, mShadowLamps.end(), []( const auto &a, const auto &b ) { return a.first > b.first; } );

        for ( usize rank{}; rank < count; ++rank ) {
            mLights[mShadowLamps[rank].second].mShadowIndex = as<i32>( kMaxShadowSuns + rank );
        }
    }

    auto PrepassModule::GetLightStatistics() const -> const ClusterListStatistics & {
        return mLightLists.GetStatistics();
    }

    auto ReadLights( FGTask &task, const FrameGraph &graph ) -> void {
        const auto &info{ graph.GetData<PrepassModuleInfo>() };

        task.Reads( info.mLightLists )
            .Reads( info.mLightIndices )
            .Reads( info.mLightReaches )
            .Reads( info.mLightDetails )
            .Reads( info.mLightGrid )
            .Reads( info.mLightProfiles );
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

        // Drawn here, or stored by a compute shader from the visibility buffer ( SurfaceModule ).
        auto guideUsage{ renderer::rhi::TextureUsageFlagsBits::RenderTarget | renderer::rhi::TextureUsageFlagsBits::ShaderResource };

        if ( info.mVisibilityBufferEnabled ) {
            guideUsage |= renderer::rhi::TextureUsageFlagsBits::UnorderedAccess;
        }

        auto distanceDesc{ FGTextureDescription{}
            .SetName( "GBuffer_Distance" )
            .SetWidth( core::as<core::i32>( dimensions.first ) )
            .SetHeight( core::as<core::i32>( dimensions.second ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetUsage( guideUsage )
            .SetFormat( renderer::rhi::Format::eR32_FLOAT ) };
        info.mGBufferDistanceTarget = graph.Create( distanceDesc );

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

        if ( info.mVisibilityBufferEnabled ) {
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
            .AddColorFormat( renderer::rhi::Format::eR32_FLOAT )
            .AddColorFormat( renderer::rhi::Format::eRGBA8_UNORM )
            .AddColorFormat( renderer::rhi::Format::eRGBA8_UNORM )
            .AddColorFormat( renderer::rhi::Format::eRGBA16_FLOAT )
            .AddColorFormat( renderer::rhi::Format::eRGBA8_UNORM )
            .PushShader( "GBuffer_Frag.slang", FGStageType::ePixel ) };
        info.mGBufferPipelines = CreateGeometryPipelines( graph, scene, "GBuffer", pipeline, "GBuffer_Vert.slang", "GBuffer_TaskMesh.slang" );

        const auto &view{ graph.GetData<GeometryViewInfo>() };
        const auto &cameraPassData{ graph.GetData<CameraModuleInfo>() };

        auto task{ FGTask::Raster( "GBuffer", kPassGroup ) };

        task.ColorAttachment( info.mGBufferColorTarget )
            .ColorAttachment( info.mGBufferDistanceTarget )
            .ColorAttachment( info.mGBufferNormalTarget )
            .ColorAttachment( info.mGBufferContourTarget )
            .ColorAttachment( info.mGBufferEmissiveTarget );

        task.DepthAttachment( info.mPrepassDepthTarget, FGResourceAccess::eRead );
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
                .AddRenderTarget( prepassData.mGBufferDistanceTarget, renderer::rhi::kColorBlack, renderer::rhi::LoadOp::eClear )
                .AddRenderTarget( prepassData.mGBufferNormalTarget, renderer::rhi::kColorBlack, renderer::rhi::LoadOp::eClear )
                .AddRenderTarget( prepassData.mGBufferColorTarget, renderer::rhi::kColorBlack, renderer::rhi::LoadOp::eClear )
                .AddRenderTarget( prepassData.mGBufferEmissiveTarget, renderer::rhi::kColorBlack, renderer::rhi::LoadOp::eClear )
                .AddRenderTarget( prepassData.mGBufferContourTarget, renderer::rhi::Color{ 0, 0, 0, 0 }, renderer::rhi::LoadOp::eClear ) };
            ctx.BeginRender( graphicsState );

            ctx.SetViewport( renderer::rhi::ViewportState{}
                    .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<core::f32>( dimensions.first ), core::as<core::f32>( dimensions.second ) ) ) );

            // BLEND meshes may contain opaque pixels. The shader keeps
            // exactly the coverage accepted by the depth prepass.
            // Path tracing needs these attachments for debug views, contours and to
            // measure the exposure without unlit surfaces, but ordinary traced frames need not shade all meshes again.
            // Always clear them: particle emission can subsequently load its
            // attachment even when no material-preview geometry is requested.
            if ( mGBufferGeometryEnabled || scene.mHasStylizedContours || scene.mHasAnime || scene.mFollowsExposure ) {
                const auto addresses{ GetGeometryAddresses( ctx, scene, view, GeometryStream::eFinal ) };

                for ( const auto geometryClass: { GeometryClass::eOpaque, GeometryClass::eMask, GeometryClass::eBlend } ) {
                    RecordGeometryClass( ctx, scene, view, addresses, GeometryStream::eFinal, geometryClass, prepassData.mGBufferPipelines, params );
                }
            }

            ctx.EndRender();
        } ) );
    }

    auto PrepassModule::RegisterDepthPrepass( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        PrepassModuleInfo &info{ graph.GetOrCreate<PrepassModuleInfo>() };
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };

        auto dimensions{ InferDimensions( mResolution ) };

        // Both paths now carry ( instance slot, mesh triangle ), so the visibility buffer no
        // longer depends on mesh shaders.
        info.mVisibilityBufferEnabled = mVisibilityBufferRequested;

        // The depth view. Without a visibility buffer the prepass draws into it, so it is there in any case.
        // With one, a compute shader writes it for whoever wants to look at it ( SurfaceModule ).
        if ( !info.mVisibilityBufferEnabled || graph.GetFlags().Has( FrameGraphFlagsBits::EnableDebugResources ) ) {
            auto colorUsage{ renderer::rhi::TextureUsageFlagsBits::RenderTarget | renderer::rhi::TextureUsageFlagsBits::ShaderResource };

            if ( info.mVisibilityBufferEnabled ) {
                colorUsage |= renderer::rhi::TextureUsageFlagsBits::UnorderedAccess;
            }

            info.mDepthPrepassColorTarget = graph.Create( FGTextureDescription{}
                .SetName( "DepthPrepass_ColorImage01" )
                .SetWidth( core::as<core::i32>( dimensions.first ) )
                .SetHeight( core::as<core::i32>( dimensions.second ) )
                .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
                .SetUsage( colorUsage )
                .SetFormat( renderer::rhi::Format::eRGBA8_UNORM ) );
        }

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

    auto PrepassModule::RegisterClusterDepth( FrameGraph &graph, VirtualPhase phase ) -> void {
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        const auto &view{ graph.GetData<GeometryViewInfo>() };
        const auto &camera{ graph.GetData<CameraModuleInfo>().mCameraData };
        auto &info{ graph.GetOrCreate<PrepassModuleInfo>() };

        if ( !view.mClusters || ( phase == VirtualPhase::eSecond && !view.mOcclusion ) ) {
            return;
        }

        MKT_ASSERT( info.mVisibilityBufferEnabled, "Clusters are only drawn into the visibility buffer." );

        if ( phase == VirtualPhase::eFirst ) {
            const auto create{ [&]( const char *name, const char *pixel ) {
                return graph.Create( FGPipelineDescription{}
                    .SetName( name )
                    .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
                    .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
                    .SetDepthFormat( renderer::rhi::Format::eD32 )
                    .SetCullMode( renderer::rhi::CullMode::eNone )
                    .SetDepthWrite( true )
                    .SetDepthTest( true )
                    .AddColorFormat( renderer::rhi::Format::eRG32_UINT )
                    .PushShader( "VirtualVisibility_Mesh.slang", FGStageType::eMesh )
                    .PushShader( pixel, FGStageType::ePixel ) );
            } };
            info.mClusterPipelines = { create( "VisibilityBuffer_Clusters", "VisibilityBuffer_OpaqueFrag.slang" ),
                create( "VisibilityBuffer_CoverageClusters", "VisibilityBuffer_Frag.slang" ) };
        }

        auto task{ FGTask::Raster( phase == VirtualPhase::eFirst ? "DepthPrePass_Clusters" : "DepthPrePass_ClustersRecovery", kPassGroup ) };
        task.ColorAttachment( info.mVisibilityTarget )
            .DepthAttachment( info.mPrepassDepthTarget )
            .Reads( FGPipelineStage::ePixelShader, scene.mMaterialBuffer )
            .Reads( FGPipelineStage::eMeshShader, camera );
        UseGeometryScene( task, scene, FGPipelineStage::eMeshShader );
        view.mClusters->Use( task, FGPipelineStage::eMeshShader );

        graph.AddTask( task.RunsWhen( [clusters = view.mClusters] { return clusters->IsActive(); } )
            .Executes( [this, phase]( RasterContext &context, core::Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<PrepassModuleInfo>() };
                const auto &scene{ blackboard.Get<GeometrySceneInfo>() };
                const auto &clusters{ *blackboard.Get<GeometryViewInfo>().mClusters };

                if ( !scene.mMeshesVisible ) {
                    return;
                }

                // Matches VirtualVisibilityParameters ( VirtualVisibility_Mesh.slang ).
                struct DrawParameters {
                    core::u64 mScene{};
                    core::u64 mInstances{};
                    core::u64 mCamera{};
                    core::u64 mMaterials{};
                    core::u32 mSampler{};
                    core::u32 mCapacity{};
                    core::u64 mHead{};
                } parameters{
                    .mScene = context.GetAddress( scene.mSceneBuffer ),
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mMaterials = context.GetAddress( scene.mMaterialBuffer ),
                    .mSampler = context.GetSampler( scene.mMaterialSampler ),
                    .mCapacity = clusters.GetCapacity(),
                };

                const auto [width, height]{ InferDimensions( mResolution ) };
                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
                    .AddDepthTarget( info.mPrepassDepthTarget, renderer::rhi::LoadOp::eLoad )
                    .AddRenderTarget( info.mVisibilityTarget, renderer::rhi::Color{ 0, 0, 0, 0 }, renderer::rhi::LoadOp::eLoad ) );
                context.SetViewport( renderer::rhi::ViewportState{}
                    .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<core::f32>( width ), core::as<core::f32>( height ) ) ) );

                for ( const auto list: { VirtualList::eOpaque, VirtualList::eMask } ) {
                    parameters.mInstances = clusters.GetClusters( context, phase, 0, list );
                    parameters.mHead = clusters.GetHead( context, phase, 0, list );
                    context.Bind( info.mClusterPipelines[core::as<core::usize>( list )] );
                    context.SetParameters( parameters );
                    clusters.Draw( context, phase, 0, list );
                }

                context.EndRender();
            } ) );

        if ( view.mClusters->ListsSmall() ) {
            RegisterSmallClusters( graph, phase );
        }
    }

    auto PrepassModule::RegisterSmallClusters( FrameGraph &graph, const VirtualPhase phase ) -> void {
        constexpr core::usize kPixelBytes{ sizeof( core::u64 ) };
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        const auto &camera{ graph.GetData<CameraModuleInfo>().mCameraData };
        const auto *clusters{ graph.GetData<GeometryViewInfo>().mClusters };
        auto &info{ graph.GetOrCreate<PrepassModuleInfo>() };
        const auto [width, height]{ InferDimensions( mResolution ) };
        const core::uint2 size{ width, height };

        if ( phase == VirtualPhase::eFirst ) {
            const auto createCompute{ [&]( const char *name, const char *shader ) {
                return graph.Create( FGPipelineDescription{}
                    .SetName( name )
                    .SetPipelineType( renderer::rhi::PipelineType::eCompute )
                    .PushShader( shader, FGStageType::eCompute ) );
            } };

            info.mSmallClusterTarget = graph.Create( FGBufferDescription{}
                .SetName( "SmallClusters_Target" )
                .SetSizeBytes( core::usize{ size.x } * size.y * kPixelBytes )
                .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured )
                .SetHeapType( renderer::rhi::HeapType::eDeviceLocal ) );
            info.mSmallClusterClearPipeline = createCompute( "SmallClusters_ClearPipeline", "VirtualRasterClear_Comp.slang" );
            info.mSmallClusterPipeline = createCompute( "SmallClusters_Pipeline", "VirtualRaster_Comp.slang" );
            info.mSmallClusterMergePipeline = graph.Create( FGPipelineDescription{}
                .SetName( "SmallClusters_MergePipeline" )
                .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
                .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
                .SetDepthFormat( renderer::rhi::Format::eD32 )
                .SetCullMode( renderer::rhi::CullMode::eNone )
                .SetDepthWrite( true )
                .SetDepthTest( true )
                .AddColorFormat( renderer::rhi::Format::eRG32_UINT )
                .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
                .PushShader( "VirtualRasterMerge_Frag.slang", FGStageType::ePixel ) );
        }

        auto draw{ FGTask::Compute( phase == VirtualPhase::eFirst ? "SmallClusters" : "SmallClustersRecovery", kPassGroup ) };
        draw.Reads( camera ).ReadsWrites( info.mSmallClusterTarget );
        UseGeometryScene( draw, scene, FGPipelineStage::eComputeShader );
        clusters->Use( draw, FGPipelineStage::eComputeShader );

        graph.AddTask( draw.RunsWhen( [clusters] { return clusters->IsActive(); } )
            .Executes( [clusters, phase, size]( ComputeContext &context, core::Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<PrepassModuleInfo>() };
                const auto &scene{ blackboard.Get<GeometrySceneInfo>() };
                const auto target{ context.GetAddress( info.mSmallClusterTarget ) };

                // The second phase adds to what the first drew: merging that again changes nothing.
                if ( phase == VirtualPhase::eFirst ) {
                    constexpr core::u32 kClearGroupSize{ 8 };

                    // Matches Parameters of VirtualRasterClear_Comp.slang.
                    struct ClearParameters {
                        core::u64 mTarget{};
                        core::uint2 mSize{};
                    } parameters{ .mTarget = target, .mSize = size };

                    context.Bind( info.mSmallClusterClearPipeline );
                    context.SetParameters( parameters );
                    context.Dispatch( ( size.x + kClearGroupSize - 1 ) / kClearGroupSize, ( size.y + kClearGroupSize - 1 ) / kClearGroupSize, 1 );
                    context.WaitForBufferWrites();
                }

                if ( !scene.mMeshesVisible ) {
                    return;
                }

                // Matches Parameters of VirtualRaster_Comp.slang.
                struct DrawParameters {
                    core::u64 mScene{};
                    core::u64 mClusters{};
                    core::u64 mHead{};
                    core::u64 mCamera{};
                    core::u64 mTarget{};
                    core::u32 mFirstEntry{};
                    core::u32 mCapacity{};
                    core::uint2 mSize{};
                } parameters{
                    .mScene = context.GetAddress( scene.mSceneBuffer ),
                    .mClusters = clusters->GetClusters( context, phase, 0, VirtualList::eSmall ),
                    .mHead = clusters->GetHead( context, phase, 0, VirtualList::eSmall ),
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mTarget = target,
                    .mFirstEntry = clusters->GetFirstEntry( phase, 0, VirtualList::eSmall ),
                    .mCapacity = clusters->GetCapacity(),
                    .mSize = size,
                };

                context.Bind( info.mSmallClusterPipeline );
                context.SetParameters( parameters );
                clusters->Draw( context, phase, 0, VirtualList::eSmall );
            } ) );

        auto merge{ FGTask::Raster( phase == VirtualPhase::eFirst ? "SmallClusters_Merge" : "SmallClusters_MergeRecovery", kPassGroup ) };
        merge.ColorAttachment( info.mVisibilityTarget )
            .DepthAttachment( info.mPrepassDepthTarget )
            .Reads( FGPipelineStage::ePixelShader, info.mSmallClusterTarget )
            .Reads( FGPipelineStage::ePixelShader, clusters->GetAllClusters() );

        graph.AddTask( merge.RunsWhen( [clusters] { return clusters->IsActive(); } )
            .Executes( [clusters, size]( RasterContext &context, core::Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<PrepassModuleInfo>() };

                if ( !blackboard.Get<GeometrySceneInfo>().mMeshesVisible ) {
                    return;
                }

                // Matches Parameters of VirtualRasterMerge_Frag.slang.
                struct MergeParameters {
                    core::u64 mTarget{};
                    core::u64 mClusters{};
                    core::u32 mWidth{};
                    core::u32 mPadding{};
                } parameters{
                    .mTarget = context.GetAddress( info.mSmallClusterTarget ),
                    .mClusters = context.GetAddress( clusters->GetAllClusters() ),
                    .mWidth = size.x,
                };

                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( size.x ), core::as<core::i32>( size.y ) } )
                    .AddDepthTarget( info.mPrepassDepthTarget, renderer::rhi::LoadOp::eLoad )
                    .AddRenderTarget( info.mVisibilityTarget, renderer::rhi::Color{ 0, 0, 0, 0 }, renderer::rhi::LoadOp::eLoad ) );
                context.SetViewport( renderer::rhi::ViewportState{}
                    .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<core::f32>( size.x ), core::as<core::f32>( size.y ) ) ) );
                context.Bind( info.mSmallClusterMergePipeline );
                context.SetParameters( parameters );
                context.Draw( 3 );
                context.EndRender();
            } ) );
    }

    auto PrepassModule::RegisterDepthStream( FrameGraph &graph, const char *name, GeometryStream stream, bool clear ) -> void {
        const auto &prepassData{ graph.GetData<PrepassModuleInfo>() };
        const auto &cameraPassData{ graph.GetData<CameraModuleInfo>() };
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        const auto &view{ graph.GetData<GeometryViewInfo>() };

        auto task{ FGTask::Raster( name, kPassGroup ) };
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
            // The visibility IDs clear to zero; later passes treat far depth as empty.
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
}// namespace mikoto::renderer
