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
#include <EASTL/vector.h>

#include <Core/Profiler.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/AirModule.hh>
#include <Renderer/ForwardRenderer/Passes/AmbientLightModule.hh>
#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/DepthOfFieldModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>
#include <Renderer/ForwardRenderer/Passes/WeatherModule.hh>

#include <Scene/Camera.hh>
#include <Scene/Systems/WeatherSystem.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {
    using namespace core;
    using namespace rhi;

    static constexpr u32 kNoTexture{ 0xffffffffu };
    static constexpr u32 kLinearGroup{ 64 };
    static constexpr u32 kImageGroup{ 8 };
    static constexpr f64 kTimeWraps{ 3'600.0 };// seconds: shaders have 24 bits for it

    // The shelter maps: half their width, and how far up and down they look, in metres.
    static constexpr u32 kShelterSize{ 1'024 };
    static constexpr eastl::array<f32, kShelterCascades> kShelterHalfWidths{ 24.0f, 160.0f };
    static constexpr f32 kShelterUp{ 300.0f };
    static constexpr f32 kShelterDown{ 200.0f };

    // The map of tracks in snow.
    static constexpr u32 kTracksSize{ 1'024 };
    static constexpr f32 kTracksHalfWidth{ 32.0f };
    static constexpr u32 kMaxPresses{ 64 };
    static constexpr f32 kPressReach{ 3.0f };        // metres above or below the camera's own height that matter
    static constexpr f32 kTrackFill{ 0.0002f };      // metres a second that tracks lose by themselves

    // Drops and flakes.
    static constexpr u32 kMostDrops{ 24'576 };
    static constexpr u32 kMostSplashes{ 2'048 };
    static constexpr usize kDropBytes{ 48 };
    static constexpr usize kSplashBytes{ 32 };
    static constexpr f32 kDropBox{ 26.0f };          // metres
    static constexpr f32 kSmallestExposure{ 1.0f / 250.0f };
    static constexpr f32 kLargestExposure{ 1.0f / 60.0f };
    static constexpr u32 kQuadVertices{ 6 };

    // The lens.
    static constexpr f32 kLensWetting{ 0.6f };       // of the drops that arrive, per second
    static constexpr f32 kLensDrying{ 0.12f };
    static constexpr f32 kLeastLensRain{ 0.005f };

    static_assert( sizeof( WeatherZoneRecord ) == 112 );
    static_assert( sizeof( WeatherFrame ) == 8 * 112 + 2 * 64 + 5 * 16 );

    static auto GetGroups( const u32 count, const u32 group ) -> u32 {
        return ( count + group - 1 ) / group;
    }

    auto ReadWeather( FGTask &task, const FrameGraph &graph, const FGPipelineStage stage ) -> FGTask & {
        if ( const auto *weather{ graph.TryGetData<WeatherInfo>() } ) {
            task.Reads( stage, weather->mFrame ).Reads( stage, weather->mTracks );

            for ( const auto map: weather->mShelter ) {
                task.Reads( stage, map );
            }
        }

        return task;
    }

    auto ReadWeather( FGTask &task, const FrameGraph &graph ) -> FGTask & {
        if ( const auto *weather{ graph.TryGetData<WeatherInfo>() } ) {
            task.Reads( weather->mFrame ).Reads( weather->mTracks );

            for ( const auto map: weather->mShelter ) {
                task.Reads( map );
            }
        }

        return task;
    }

    WeatherModule::WeatherModule( const RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto WeatherModule::IsVisible() const -> bool {
        return mWorld && mCamera && mWorld->GetWeather().IsVisible();
    }

    auto WeatherModule::HasFalling() const -> bool {
        return IsVisible() && eastl::any_of( mWorld->GetWeather().GetZones().begin(), mWorld->GetWeather().GetZones().end(), []( const scene::WeatherZone &zone ) {
            return zone.mState.mPrecipitation > 0.0f;
        } );
    }

    auto WeatherModule::HasSnow() const -> bool {
        return IsVisible() && eastl::any_of( mWorld->GetWeather().GetZones().begin(), mWorld->GetWeather().GetZones().end(), []( const scene::WeatherZone &zone ) {
            return zone.mGround.mSnowDepth > 0.0f;
        } );
    }

    auto WeatherModule::Prepare( const scene::World *world, const scene::Camera *camera, const f32 ambientScale ) -> void {
        static const eastl::vector<scene::WeatherZone> kNoZones{};
        const auto &zones{ world ? world->GetWeather().GetZones() : kNoZones };
        mHasChanged = zones != mZones;
        mZones = zones;
        mAreTracksNew |= world != mWorld;
        mWorld = world;
        mCamera = camera;
        mAmbientScale = ambientScale;

        const auto frame{ world ? world->GetTime().mFrame : 0 };
        mDelta = world && frame != mWorldFrame ? world->GetTime().mDelta : 0.0f;
        mWorldFrame = frame;
        ++mFrameIndex;
    }

    auto WeatherModule::RegisterResources( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        auto &info{ graph.GetOrCreate<WeatherInfo>() };
        info = {};
        info.mModule = this;
        mAreTracksNew = true;

        const auto buffer{ [&graph]( cstr name, const usize bytes, const BufferUsageFlags usage = {} ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( usage | BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest )
                .SetHeapType( HeapType::eDeviceLocal ) );
        } };

        info.mFrame = buffer( "Weather_Frame", sizeof( WeatherFrame ) );
        info.mShelterRecords = buffer( "Weather_ShelterRecords", kShelterCascades * sizeof( CloudMeshShadow ) );
        info.mPresses = buffer( "Weather_Presses", kMaxPresses * ( sizeof( float4x4 ) + sizeof( float4 ) ) );
        info.mDrops = buffer( "Weather_DropList", kMostDrops * kDropBytes );
        info.mDropArguments = buffer( "Weather_DropArguments", 4 * sizeof( u32 ), BufferUsageFlagsBits::IndirectDraw );
        info.mSplashes = buffer( "Weather_Splashes", kMostSplashes * kSplashBytes );
        info.mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Weather_Sampler" )
            .SetFilter( SamplerFilter::eLinear )
            .SetWrap( SamplerWrapMode::eRepeat ) );

        for ( u32 cascade{}; cascade < kShelterCascades; ++cascade ) {
            info.mShelter[cascade] = graph.Create( FGTextureDescription{}
                .SetName( cascade == 0 ? "Weather_ShelterNear" : "Weather_ShelterFar" )
                .SetWidth( kShelterSize )
                .SetHeight( kShelterSize )
                .SetFormat( Format::eD32 )
                .SetUsage( TextureUsageFlagsBits::DepthTarget | TextureUsageFlagsBits::ShaderResource ) );
        }

        info.mTracks = graph.Create( FGTextureDescription{}
            .SetName( "Weather_SnowTracks" )
            .SetWidth( kTracksSize )
            .SetHeight( kTracksSize )
            .SetFormat( Format::eR32_FLOAT )
            .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) );

        graph.AddTask( FGTask::Transfer( "Weather_Upload", kPassGroup )
            .CopyDestination( info.mFrame )
            .CopyDestination( info.mShelterRecords )
            .CopyDestination( info.mPresses )
            .CopyDestination( info.mDropArguments )
            .Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
                Upload( context, blackboard );
            } ) );
    }

    // Two boxes along the falling drops around the camera. They move by whole texels, or dry edges would swim.
    auto WeatherModule::UpdateShelter() -> void {
        const auto fall{ mWorld->GetWeather().GetFallVelocity() };
        const auto speed{ glm::length( fall ) };
        const auto direction{ speed > 0.0f ? fall / speed : float3{ 0.0f, -1.0f, 0.0f } };
        const auto right{ glm::normalize( glm::cross( direction, glm::abs( direction.z ) < 0.9f ? float3{ 0.0f, 0.0f, 1.0f } : float3{ 1.0f, 0.0f, 0.0f } ) ) };
        const auto up{ glm::cross( right, direction ) };
        const auto eye{ mCamera->GetPosition() };
        mFrame.mFall = { direction, speed };

        for ( u32 cascade{}; cascade < kShelterCascades; ++cascade ) {
            const auto halfWidth{ kShelterHalfWidths[cascade] };
            const auto texel{ 2.0f * halfWidth / static_cast<f32>( kShelterSize ) };
            const float2 centre{ glm::round( float2{ glm::dot( eye, right ), glm::dot( eye, up ) } / texel ) * texel };
            const auto middle{ right * centre.x + up * centre.y + direction * glm::dot( eye, direction ) };
            const auto view{ glm::lookAtRH( middle - direction * kShelterUp, middle, up ) };
            const auto depth{ kShelterUp + kShelterDown };
            mFrame.mShelter[cascade] = glm::orthoRH_ZO( -halfWidth, halfWidth, -halfWidth, halfWidth, 0.0f, depth ) * view;
            mFrame.mShelterDepth[static_cast<glm::length_t>( cascade )] = depth;
            mFrame.mShelterDepth[static_cast<glm::length_t>( 2 + cascade )] = texel;
        }
    }

    auto WeatherModule::UpdateTracks( TransferContext &context, const WeatherInfo &info ) -> void {
        const auto eye{ mCamera->GetPosition() };
        const auto texel{ 2.0f * kTracksHalfWidth / static_cast<f32>( kTracksSize ) };
        const float2 middle{ glm::round( float2{ eye.x, eye.z } / texel ) * texel };
        mPreviousMiddle = mAreTracksNew ? middle : float2{ mFrame.mTracks };
        mFrame.mTracks = { middle, kTracksHalfWidth, static_cast<f32>( kTracksSize ) };
        mPressCount = 0;

        if ( !HasSnow() ) {
            mObstacles.Clear();
            mAreTracksNew = true;
            return;
        }

        struct SnowPress {
            float4x4 mToShape{ 1.0f };
            float4 mShape{};
        };

        eastl::vector<SnowPress> presses{};
        mObstacles.Update( *mWorld, mDelta );

        // What stands still pressed the snow when it came: only the shape of a house is left out, by its size.
        for ( const auto &obstacle: mObstacles.GetObstacles() ) {
            const float3 place{ obstacle.mPose[3] };
            const auto size{ glm::length( obstacle.mHalfSize ) + obstacle.mRounding };

            if ( presses.size() < kMaxPresses && size < kPressReach && glm::distance( float2{ place.x, place.z }, middle ) < kTracksHalfWidth + size ) {
                presses.push_back( { .mToShape = glm::inverse( obstacle.mPose ), .mShape = { obstacle.mHalfSize, obstacle.mRounding } } );
            }
        }

        mPressCount = static_cast<u32>( presses.size() );

        if ( !presses.empty() ) {
            context.UploadArray( info.mPresses, 0, presses );
        }

        // Fresh snow fills tracks as fast as it piles up beside them.
        const auto state{ mWorld->GetWeather().GetStateAt( eye ) };
        mRise = mDelta * ( kTrackFill + state.mPrecipitation * state.GetSnowShare() * 0.01f / 60.0f );
    }

    // Drops arrive while the lens looks towards where they come from and nothing is above it.
    auto WeatherModule::UpdateLens() -> void {
        const auto eye{ mCamera->GetPosition() };
        const auto state{ mWorld->GetWeather().GetStateAt( eye ) };
        const auto rain{ state.mPrecipitation * ( 1.0f - state.GetSnowShare() ) };
        const auto &view{ mCamera->GetViewMatrix() };
        const float3 forward{ -view[0][2], -view[1][2], -view[2][2] };
        const auto facing{ glm::clamp( 0.25f - glm::dot( forward, float3{ mFrame.mFall } ), 0.0f, 1.0f ) };
        const bool isOutside{ rain > 0.0f && !scene::IsSheltered( *mWorld, eye ) };
        const auto arriving{ isOutside ? facing * ( 1.0f - std::exp( -0.08f * rain ) ) : 0.0f };
        const auto target{ arriving > mLensRain ? kLensWetting : kLensDrying };
        mLensRain += ( arriving - mLensRain ) * ( 1.0f - std::exp( -target * mDelta ) );
    }

    auto WeatherModule::Upload( TransferContext &context, const Blackboard &blackboard ) -> void {
        const auto &info{ blackboard.Get<WeatherInfo>() };
        mFrame.mZoneCount = 0;
        mFrame.mIsSheltering = 0;

        if ( !IsVisible() ) {
            mLensRain = 0.0f;
            context.UploadValue( info.mFrame, 0, mFrame );
            return;
        }

        for ( const auto &zone: mWorld->GetWeather().GetZones() ) {
            const auto snow{ zone.mState.mPrecipitation * zone.mState.GetSnowShare() };
            mFrame.mZones[mFrame.mZoneCount++] = WeatherZoneRecord{
                .mWorldToBox = zone.mWorldToBox,
                .mHalfSize = { zone.mHalfSize, zone.mIsEverywhere ? -1.0f : zone.mBlendDistance },
                .mFalling = { zone.mState.mPrecipitation - snow, snow, 0.0f, 0.0f },
                .mGround = { zone.mGround.mWetness, zone.mGround.mPuddles, zone.mGround.mSnowDepth, 0.0f },
            };
        }

        UpdateShelter();
        UpdateTracks( context, info );
        UpdateLens();

        eastl::array<CloudMeshShadow, kShelterCascades> records{};

        for ( u32 cascade{}; cascade < kShelterCascades; ++cascade ) {
            mShelterViews[cascade] = mFrame.mShelter[cascade];
            records[cascade].mViewProjection[0] = mFrame.mShelter[cascade];
            records[cascade].mFaceCount = 1;
            mFrame.mTextures[static_cast<glm::length_t>( cascade )] = context.GetSRV( info.mShelter[cascade] );
        }

        mFrame.mTextures.z = HasSnow() ? context.GetSRV( info.mTracks ) : kNoTexture;
        mFrame.mSampler = context.GetSampler( info.mSampler );
        mFrame.mTime = static_cast<f32>( std::fmod( mWorld->GetTime().mPreviewTime, kTimeWraps ) );
        mFrame.mIsSheltering = 1;

        context.UploadValue( info.mFrame, 0, mFrame );
        context.UploadArray( info.mShelterRecords, 0, records );
        context.UploadValue( info.mDropArguments, 0, eastl::array<u32, 4>{ kQuadVertices, 0, 0, 0 } );
    }

    auto WeatherModule::RegisterMaps( FrameGraph &graph ) -> void {
        RegisterShelter( graph );
        RegisterTracks( graph );
    }

    auto WeatherModule::RegisterShelter( FrameGraph &graph ) -> void {
        const auto &info{ graph.GetData<WeatherInfo>() };
        const auto runs{ [this] { return IsVisible(); } };

        mCasters.SetCondition( runs );
        mCasters.Register( graph, "Weather_Casters", kPassGroup, kShelterCascades, GeometryDrawSet::eLight, info.mShelterRecords );
        mCasters.SetViewSource( [this]( eastl::vector<GeometryCullView> &views ) {
            for ( const auto &view: mShelterViews ) {
                views.push_back( MakeGeometryCullView( view ) );
            }
        } );

        const auto pipelines{ CreateShadowCasterPipelines( graph, "Weather_Shelter" ) };
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        auto task{ FGTask::Raster( "Weather_Shelter", kPassGroup ) };

        for ( const auto map: info.mShelter ) {
            task.DepthAttachment( map );
        }

        task.Reads( FGPipelineStage::eVertexShader, info.mShelterRecords )
            .IndexBuffer( scene.mIndexBuffer )
            .Reads( FGPipelineStage::ePixelShader, scene.mMaterialBuffer );
        UseGeometryScene( task, scene, FGPipelineStage::eVertexShader );
        mCasters.Use( task, FGPipelineStage::eVertexShader );

        graph.AddTask( task.RunsWhen( runs )
            .Executes( [this, pipelines]( RasterContext &context, Blackboard &blackboard ) {
                const auto &scene{ blackboard.Get<GeometrySceneInfo>() };
                const auto &info{ blackboard.Get<WeatherInfo>() };
                ShadowDrawParameters parameters{
                    .mRecords = context.GetAddress( info.mShelterRecords ),
                    .mMaterials = context.GetAddress( scene.mMaterialBuffer ),
                    .mSampler = context.GetSampler( scene.mMaterialSampler ),
                };

                for ( u32 cascade{}; cascade < kShelterCascades; ++cascade ) {
                    parameters.mRecord = cascade;
                    parameters.mFace = 0;
                    context.BeginRender( RenderBeginDescription{}
                        .SetRenderArea( Rect{ 0, static_cast<i32>( kShelterSize ), 0, static_cast<i32>( kShelterSize ) } )
                        .AddDepthTarget( info.mShelter[cascade], LoadOp::eClear ) );
                    context.SetViewport( ViewportState{}.AddViewportAndScissorRect( Viewport{ 0, f32( kShelterSize ), 0, f32( kShelterSize ), 0, 1 } ) );
                    (void)DrawShadowCasters( context, scene, mCasters, cascade, pipelines.mDirectional, parameters );
                    context.EndRender();
                }
            } ) );
    }

    auto WeatherModule::RegisterTracks( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Weather_Tracks" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "weather/WeatherTracks_Comp.slang", FGStageType::eCompute ) ) };
        const auto &info{ graph.GetData<WeatherInfo>() };

        graph.AddTask( FGTask::Compute( "Weather_Tracks", kPassGroup )
            .Reads( info.mPresses )
            .Writes( info.mTracks )
            .RunsWhen( [this] { return HasSnow(); } )
            .Executes( [this, pipeline]( ComputeContext &context, Blackboard &blackboard ) {
                struct Parameters {
                    u64 mPresses{};
                    u32 mPressCount{};
                    u32 mOutput{};
                    float2 mMiddle{};
                    float2 mPreviousMiddle{};
                    f32 mHalfWidth{};
                    f32 mRise{};
                    u32 mIsReset{};
                    u32 mPadding{};
                };
                const auto &info{ blackboard.Get<WeatherInfo>() };
                context.Bind( pipeline );
                context.SetParameters( Parameters{
                    .mPresses = context.GetAddress( info.mPresses ),
                    .mPressCount = mPressCount,
                    .mOutput = context.GetUAV( info.mTracks ),
                    .mMiddle = float2{ mFrame.mTracks },
                    .mPreviousMiddle = mPreviousMiddle,
                    .mHalfWidth = kTracksHalfWidth,
                    .mRise = mRise,
                    .mIsReset = mAreTracksNew ? 1u : 0u,
                } );
                context.Dispatch( GetGroups( kTracksSize, kImageGroup ), GetGroups( kTracksSize, kImageGroup ), 1 );
                mAreTracksNew = false;
            } ) );
    }

    auto WeatherModule::RegisterPrecipitation( FrameGraph &graph ) -> void {
        const auto place{ graph.Create( FGPipelineDescription{}
            .SetName( "Weather_Drops" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "weather/WeatherDrops_Comp.slang", FGStageType::eCompute ) ) };
        const BlendState over{
            .mSrcColorFactor = BlendFactor::eOne,
            .mDstColorFactor = BlendFactor::eOneMinusSrcAlpha,
            .mSrcAlphaFactor = BlendFactor::eZero,
            .mDstAlphaFactor = BlendFactor::eOne,
        };
        const auto draw{ graph.Create( FGPipelineDescription{}
            .SetName( "Weather_Render" )
            .SetPipelineType( PipelineType::eGraphics )
            .SetTopology( PrimitiveTopology::eTriangleList )
            .SetCullMode( CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( false )
            .SetDepthFormat( Format::eD32 )
            .SetAlphaBlendState( over )
            .AddColorFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .PushShader( "weather/WeatherDrops_Vert.slang", FGStageType::eVertex )
            .PushShader( "weather/WeatherDrops_Frag.slang", FGStageType::ePixel ) ) };

        const auto &info{ graph.GetData<WeatherInfo>() };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };
        const auto depth{ graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget };
        const auto color{ graph.GetData<GeomShadingModuleInfo>().mColorImage };
        const auto runs{ [this] { return HasFalling(); } };

        auto task{ FGTask::Compute( "Weather_Drops", kPassGroup ) };
        task.Reads( camera )
            .Reads( depth )
            .Reads( graph.GetData<GeomShadingModuleInfo>().mIrradianceCubeRT )
            .Writes( info.mDrops )
            .Writes( info.mDropArguments )
            .Writes( info.mSplashes );

        if ( const auto *atmosphere{ graph.TryGetData<AtmosphereModuleInfo>() } ) {
            task.Reads( atmosphere->mParameters ).Reads( atmosphere->mTransmittance );
        }

        if ( const auto *clouds{ graph.TryGetData<CloudsModuleInfo>() } ) {
            DeclareCloudShadowReads( task, *clouds );
        }

        ReadWeather( task, graph );
        ReadLights( task, graph );
        ReadAmbientLight( task, graph );
        ReadAirLight( task, graph );

        graph.AddTask( task.RunsWhen( runs )
            .Executes( [this, place, depth]( ComputeContext &context, Blackboard &blackboard ) {
                struct Parameters {
                    u64 mCamera{};
                    u64 mWeather{};
                    u64 mDrops{};
                    u64 mArguments{};
                    u64 mSplashes{};
                    u32 mCapacity{};
                    u32 mSplashCount{};
                    u32 mDepth{};
                    u32 mIrradiance{};
                    u32 mSampler{};
                    f32 mAmbientScale{};
                    f32 mExposureTime{};
                    f32 mBox{};
                    u32 mStage{};
                    u32 mFrameIndex{};
                };
                const auto &info{ blackboard.Get<WeatherInfo>() };
                Parameters parameters{
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mWeather = context.GetAddress( info.mFrame ),
                    .mDrops = context.GetAddress( info.mDrops ),
                    .mArguments = context.GetAddress( info.mDropArguments ),
                    .mSplashes = context.GetAddress( info.mSplashes ),
                    .mCapacity = kMostDrops,
                    .mSplashCount = kMostSplashes,
                    .mDepth = context.GetSRV( depth ),
                    .mIrradiance = context.GetSRV( blackboard.Get<GeomShadingModuleInfo>().mIrradianceCubeRT ),
                    .mSampler = context.GetSampler( info.mSampler ),
                    .mAmbientScale = mAmbientScale,
                    .mExposureTime = glm::clamp( 0.5f * mDelta, kSmallestExposure, kLargestExposure ),
                    .mBox = kDropBox,
                    .mFrameIndex = mFrameIndex,
                };
                context.Bind( place );

                for ( const auto count: { kMostDrops, kMostSplashes } ) {
                    context.SetParameters( parameters );
                    context.Dispatch( GetGroups( count, kLinearGroup ), 1, 1 );
                    ++parameters.mStage;
                }
            } ) );

        graph.AddTask( FGTask::Raster( "Weather_Render", kPassGroup )
            .IndirectArguments( info.mDropArguments )
            .Reads( FGPipelineStage::eVertexShader, info.mDrops )
            .Reads( FGPipelineStage::eVertexShader, camera )
            .DepthAttachment( depth, FGResourceAccess::eRead )
            .ColorAttachment( color )
            .RunsWhen( runs )
            .Executes( [this, draw, depth, color]( RasterContext &context, Blackboard &blackboard ) {
                struct Parameters {
                    u64 mDrops{};
                    u64 mCamera{};
                };
                const auto &info{ blackboard.Get<WeatherInfo>() };
                const auto [width, height]{ InferDimensions( mResolution ) };
                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( Rect{ static_cast<i32>( width ), static_cast<i32>( height ) } )
                    .AddDepthTarget( depth, LoadOp::eLoad )
                    .AddRenderTarget( color, Color{}, LoadOp::eLoad ) );
                context.SetViewport( ViewportState{}.AddViewportAndScissorRect( Viewport{ width, height } ) );
                context.Bind( draw );
                context.SetParameters( Parameters{
                    .mDrops = context.GetAddress( info.mDrops ),
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                } );
                context.DrawIndirect( DrawIndirectState{}.SetBuffer( info.mDropArguments ).SetDrawCount( 1 ) );
                context.EndRender();
            } ) );
    }

    auto WeatherModule::RegisterLens( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Weather_Lens" )
            .SetPipelineType( PipelineType::eGraphics )
            .SetTopology( PrimitiveTopology::eTriangleList )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "weather/LensDrops_Frag.slang", FGStageType::ePixel ) ) };
        const auto color{ graph.GetData<DepthOfFieldModuleInfo>().mColor };
        const auto [width, height]{ InferDimensions( mResolution ) };
        const auto copy{ graph.CreateTransient( FGTextureDescription{}
            .SetName( "Weather_LensCopy" )
            .SetWidth( static_cast<u32>( width ) )
            .SetHeight( static_cast<u32>( height ) )
            .SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::CopyDest ) ) };
        const auto runs{ [this] { return IsVisible() && mLensRain > kLeastLensRain; } };

        graph.AddTask( FGTask::Transfer( "Weather_LensCopy", kPassGroup )
            .CopySource( color )
            .CopyDestination( copy )
            .RunsWhen( runs )
            .Executes( [this, color, copy]( TransferContext &context, Blackboard & ) {
                const auto [width, height]{ InferDimensions( mResolution ) };
                const TextureSlice slice{ .mWidth = static_cast<u32>( width ), .mHeight = static_cast<u32>( height ), .mDepth = 1 };
                context.CopyTexture( color, slice, copy, slice );
            } ) );

        graph.AddTask( FGTask::Raster( "Weather_Lens", kPassGroup )
            .Reads( copy )
            .ColorAttachment( color )
            .RunsWhen( runs )
            .Executes( [this, pipeline, color, copy]( RasterContext &context, Blackboard &blackboard ) {
                struct Parameters {
                    u32 mSource{};
                    u32 mSampler{};
                    f32 mAmount{};
                    f32 mTime{};
                    f32 mAspect{};
                    f32 mPadding{};
                };
                const auto [width, height]{ InferDimensions( mResolution ) };
                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( Rect{ static_cast<i32>( width ), static_cast<i32>( height ) } )
                    .AddRenderTarget( color, Color{}, LoadOp::eClear ) );
                context.SetViewport( ViewportState{}.AddViewportAndScissorRect( Viewport{ width, height } ) );
                context.Bind( pipeline );
                context.SetParameters( Parameters{
                    .mSource = context.GetSRV( copy ),
                    .mSampler = context.GetSampler( blackboard.Get<WeatherInfo>().mSampler ),
                    .mAmount = mLensRain,
                    .mTime = mFrame.mTime,
                    .mAspect = width / height,
                } );
                context.Draw( 3 );
                context.EndRender();
            } ) );
    }
}// namespace mikoto::renderer
