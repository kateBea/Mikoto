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

#include <Core/Profiler.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/AirModule.hh>
#include <Renderer/ForwardRenderer/Passes/AmbientLightModule.hh>
#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>
#include <Renderer/ForwardRenderer/Passes/VolumeModule.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {
    using namespace core;
    using namespace rhi;

    static constexpr u32 kNoAirTexture{ 0xffffffffu };

    // Group sizes of the shaders ( ShaderConstants.slang ).
    static constexpr u32 kGridGroup{ 4 };
    static constexpr u32 kImageGroup{ 8 };

    // Behind the near part this many slices reach to the far plane.
    static constexpr u32 kFarSlices{ 16 };

    static constexpr f32 kHistoryWeight{ 0.9f };
    // While volumes move or their density changes, the old picture must go sooner.
    static constexpr f32 kChangingHistoryWeight{ 0.75f };

    // The shadow boxes ( base/FogShadow.slang ).
    static constexpr u32 kFogShadowWidth{ 64 };
    static constexpr u32 kFogShadowDepth{ 32 };
    static constexpr f32 kFogShadowSmallest{ 64.0f };// metres, half a width
    static constexpr f32 kFogShadowScale{ 4.0f };

    static_assert( sizeof( AirFrame ) == 80 );
    static_assert( sizeof( FogFrame ) == 192 );
    static_assert( sizeof( FogShadowFrame ) == 112 );

    struct FogGrid {
        u32 mCellSize{};  // pixels
        u32 mMostCells{}; // across: larger pictures get larger cells instead of more memory
        u32 mNearSlices{};
        f32 mRange{};     // metres
    };

    static auto GetFogGrid( const FogQuality quality ) -> FogGrid {
        switch ( quality ) {
            case FogQuality::eLow:
                return { .mCellSize = 24, .mMostCells = 120, .mNearSlices = 48, .mRange = 100.0f };
            case FogQuality::eHigh:
                return { .mCellSize = 8, .mMostCells = 240, .mNearSlices = 96, .mRange = 500.0f };
            case FogQuality::eEpic:
                return { .mCellSize = 8, .mMostCells = 320, .mNearSlices = 128, .mRange = 1'000.0f };
            default:
                return { .mCellSize = 16, .mMostCells = 160, .mNearSlices = 64, .mRange = 200.0f };
        }
    }

    struct SmokeSteps {
        f32 mLength{};        // voxels
        u32 mLightInterval{}; // steps between two looks at the lamps
    };

    static auto GetSmokeSteps( const FogQuality quality ) -> SmokeSteps {
        switch ( quality ) {
            case FogQuality::eLow:
                return { .mLength = 3.0f, .mLightInterval = 8 };
            case FogQuality::eHigh:
                return { .mLength = 1.0f, .mLightInterval = 3 };
            case FogQuality::eEpic:
                return { .mLength = 0.75f, .mLightInterval = 2 };
            default:
                return { .mLength = 1.5f, .mLightInterval = 4 };
        }
    }

    static auto GetGroups( const u32 count, const u32 group ) -> u32 {
        return ( count + group - 1 ) / group;
    }

    auto ReadAirLight( FGTask &task, const FrameGraph &graph ) -> FGTask & {
        const auto *air{ graph.TryGetData<AirInfo>() };

        if ( !air ) {
            return task;
        }

        task.Reads( air->mFrame );

        if ( const auto *atmosphere{ graph.TryGetData<AtmosphereModuleInfo>() }; atmosphere && atmosphere->mHazeRadiance.mHandle ) {
            task.Reads( atmosphere->mParameters )
                .Reads( atmosphere->mHazeRadiance )
                .Reads( atmosphere->mHazeTransmittance );
        }

        if ( air->mRadiance.mHandle ) {
            task.Reads( air->mRadiance ).Reads( air->mTransmittance );
        }

        if ( air->mSmoke.mHandle && !air->mIsDrawingSmoke ) {
            task.Reads( air->mSmoke ).Reads( air->mSmokeRange );
        }

        return task;
    }

    auto ReadLightShafts( FGTask &task, const FrameGraph &graph ) -> FGTask & {
        ReadAirLight( task, graph );

        if ( const auto *air{ graph.TryGetData<AirInfo>() }; air && air->mShafts.mHandle ) {
            task.Reads( air->mShafts );
        }

        return task;
    }

    auto ReadAirShadow( FGTask &task, const FrameGraph &graph ) -> FGTask & {
        if ( const auto *clouds{ graph.TryGetData<CloudsModuleInfo>() } ) {
            DeclareCloudShadowReads( task, *clouds );
        }

        ReadVolumes( task, graph );

        if ( const auto *air{ graph.TryGetData<AirInfo>() }; air && air->mShadowDepth.mHandle ) {
            task.Reads( air->mShadowFrame ).Reads( air->mShadowDepth );
        }

        return task;
    }

    AirModule::AirModule( const RenderResolution resolution, const FogQuality quality )
        : mResolution{ resolution },
          mQuality{ quality } {
    }

    auto AirModule::ResetHistory() -> void {
        mIsHistoryValid = false;
    }

    auto AirModule::HasFog() const -> bool {
        return mInputs.mCamera && mInputs.mVolumes && mInputs.mVolumes->GetCount() > mInputs.mVolumes->GetSmokeCount();
    }

    auto AirModule::HasSmoke() const -> bool {
        return mInputs.mCamera && mInputs.mVolumes && mInputs.mVolumes->GetSmokeCount() != 0;
    }

    auto AirModule::HasSharpShafts() const -> bool {
        return mQuality >= FogQuality::eHigh;
    }

    auto AirModule::NeedsShadow() const -> bool {
        return ( HasFog() || HasSmoke() ) && mInputs.mToSun && mInputs.mVolumes->HasSampledShadowCasters();
    }

    auto AirModule::Prepare( const AirInputs &inputs ) -> void {
        const auto set{ inputs.mVolumes ? inputs.mVolumes->GetVolumeSet() : 0 };
        mIsHistoryValid &= mInputs.mWorld == inputs.mWorld && mInputs.mCamera == inputs.mCamera && mVolumeSet == set;
        mFrame.mHistoryWeight = inputs.mVolumesChanged || mInputs.mAmbientScale != inputs.mAmbientScale ? kChangingHistoryWeight : kHistoryWeight;
        mVolumeSet = set;
        mInputs = inputs;
    }

    auto AirModule::RegisterResources( FrameGraph &graph, const bool hasFog, const bool hasSmoke ) -> void {
        MKT_BEGIN_PROFILER();

        mIsHistoryValid = false;
        auto &info{ graph.GetOrCreate<AirInfo>() };
        info = {};

        const auto buffer{ [&graph]( cstr name, const usize bytes ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest )
                .SetHeapType( HeapType::eDeviceLocal ) );
        } };

        info.mFrame = buffer( "Air_Frame", sizeof( FogFrame ) );
        info.mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Air_Sampler" )
            .SetFilter( SamplerFilter::eLinear )
            .SetWrap( SamplerWrapMode::eClampToEdge ) );

        auto task{ FGTask::Transfer( "Air_Upload", kPassGroup ) };
        task.CopyDestination( info.mFrame );

        const auto [width, height]{ InferDimensions( mResolution ) };

        if ( hasFog ) {
            const auto grid{ GetFogGrid( mQuality ) };
            const auto cell{ glm::max( grid.mCellSize, GetGroups( static_cast<u32>( width ), grid.mMostCells ) ) };
            mFrame.mAir.mGrid = { GetGroups( static_cast<u32>( width ), cell ), GetGroups( static_cast<u32>( height ), cell ), grid.mNearSlices + kFarSlices, grid.mNearSlices };

            auto cells{ FGTextureDescription{}
                .SetWidth( mFrame.mAir.mGrid.x )
                .SetHeight( mFrame.mAir.mGrid.y )
                .SetDepth( mFrame.mAir.mGrid.z )
                .SetDimensions( TextureDimension::eTexture3D )
                .SetFormat( Format::eRGBA16_FLOAT )
                .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) };
            auto light{ cells };
            light.SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat );

            info.mLighting = graph.Create( light.SetName( "Fog_Lighting" ) );
            info.mExtinction = graph.Create( cells.SetName( "Fog_Extinction" ) );
            info.mLightingHistory = graph.Create( light.SetName( "Fog_LightingHistory" ) );
            info.mExtinctionHistory = graph.Create( cells.SetName( "Fog_ExtinctionHistory" ) );
            info.mRadiance = graph.Create( light.SetName( "Fog_Radiance" ) );
            info.mTransmittance = graph.Create( cells.SetName( "Fog_Transmittance" ) );

            if ( HasSharpShafts() ) {
                info.mSun = graph.Create( light.SetName( "Fog_Sun" ) );
                info.mSunHistory = graph.Create( light.SetName( "Fog_SunHistory" ) );
                info.mShafts = graph.Create( FGTextureDescription{}
                    .SetName( "Fog_Shafts" )
                    .SetWidth( GetGroups( static_cast<u32>( width ), 2 ) )
                    .SetHeight( GetGroups( static_cast<u32>( height ), 2 ) )
                    .SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
                    .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) );
            }

        }

        if ( hasSmoke ) {
            auto image{ FGTextureDescription{}
                .SetWidth( GetGroups( static_cast<u32>( width ), 2 ) )
                .SetHeight( GetGroups( static_cast<u32>( height ), 2 ) )
                .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) };
            info.mSmoke = graph.Create( image.SetName( "Smoke_Light" ).SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat ) );
            info.mSmokeRange = graph.Create( image.SetName( "Smoke_Range" ).SetFormat( Format::eRG16_FLOAT ) );
        }

        if ( hasFog || hasSmoke ) {
            info.mShadowFrame = buffer( "Fog_ShadowFrame", sizeof( FogShadowFrame ) );
            info.mShadowDepth = graph.Create( FGTextureDescription{}
                .SetName( "Fog_ShadowDepth" )
                .SetWidth( kFogShadowWidth )
                .SetHeight( kFogShadowWidth )
                .SetDepth( kFogShadowDepth * static_cast<u32>( kFogShadowCascades ) )
                .SetDimensions( TextureDimension::eTexture3D )
                .SetFormat( Format::eRGBA16_FLOAT )
                .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) );
            task.CopyDestination( info.mShadowFrame );
        }

        graph.AddTask( task.RunsWhen( [this] { return mInputs.mCamera != nullptr; } )
            .Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
                Upload( context, blackboard );
            } ) );
    }

    auto AirModule::Upload( TransferContext &context, const Blackboard &blackboard ) -> void {
        const auto &info{ blackboard.Get<AirInfo>() };
        const auto &camera{ *mInputs.mCamera };
        auto &air{ mFrame.mAir };

        const auto *atmosphere{ mInputs.mHasHaze ? blackboard.TryGet<AtmosphereModuleInfo>() : nullptr };
        air.mAtmosphere = atmosphere ? context.GetAddress( atmosphere->mParameters ) : 0;
        air.mHazeRadiance = atmosphere ? context.GetSRV( atmosphere->mHazeRadiance ) : kNoAirTexture;
        air.mHazeTransmittance = atmosphere ? context.GetSRV( atmosphere->mHazeTransmittance ) : kNoAirTexture;
        air.mHazeSampler = atmosphere ? context.GetSampler( atmosphere->mSampler ) : 0;

        const bool hasGrid{ info.mRadiance.mHandle != FGResourceManager::kInvalidResourceHandle };
        air.mHasFog = hasGrid && HasFog() ? 1 : 0;
        air.mShafts = kNoAirTexture;
        air.mSampler = context.GetSampler( info.mSampler );

        const bool showsSmoke{ info.mSmoke.mHandle != FGResourceManager::kInvalidResourceHandle && HasSmoke() };
        air.mSmoke = showsSmoke ? context.GetSRV( info.mSmoke ) : kNoAirTexture;
        air.mSmokeRange = showsSmoke ? context.GetSRV( info.mSmokeRange ) : kNoAirTexture;

        if ( hasGrid ) {
            const auto end{ glm::max( camera.GetFarPlane(), 0.001f ) };
            air.mRange = { glm::min( GetFogGrid( mQuality ).mRange, 0.5f * end ), end, 0.0f, 0.0f };
            air.mFogRadiance = context.GetSRV( info.mRadiance );
            air.mFogTransmittance = context.GetSRV( info.mTransmittance );
            air.mShafts = info.mShafts.mHandle ? context.GetSRV( info.mShafts ) : kNoAirTexture;
        }

        if ( !mIsHistoryValid ) {
            mFrame.mHistoryWeight = 0.0f;
        }

        mFrame.mAnimatesNoise = mInputs.mAveragesFrames ? 1 : 0;
        ++mFrame.mFrameIndex;
        context.UploadValue( info.mFrame, 0, mFrame );

        const auto &view{ camera.GetViewMatrix() };
        mFrame.mPreviousViewProjection = camera.GetViewProjection();
        mFrame.mPreviousCamera = float4{ camera.GetPosition(), camera.IsOrthographic() ? 1.0f : 0.0f };
        mFrame.mPreviousForward = float4{ -view[0][2], -view[1][2], -view[2][2], air.mRange.y };
        mIsHistoryValid = air.mHasFog != 0;

        if ( info.mShadowFrame.mHandle != FGResourceManager::kInvalidResourceHandle ) {
            UploadShadow( context, info );
        }
    }

    // Three boxes around the camera, turned along the sunlight, each four times as wide as the one before. They
    // move by whole cells, so that the shadow of a cloud of smoke doesn't swim while the camera moves.
    auto AirModule::UploadShadow( TransferContext &context, const AirInfo &info ) const -> void {
        FogShadowFrame frame{
            .mOpticalDepth = context.GetSRV( info.mShadowDepth ),
            .mOutput = context.GetUAV( info.mShadowDepth ),
            .mSampler = context.GetSampler( info.mSampler ),
            .mIsEnabled = NeedsShadow() ? 1u : 0u,
        };

        if ( frame.mIsEnabled != 0 ) {
            const auto toSun{ *mInputs.mToSun };
            const auto right{ glm::normalize( glm::cross( glm::abs( toSun.y ) < 0.99f ? float3{ 0.0f, 1.0f, 0.0f } : float3{ 1.0f, 0.0f, 0.0f }, toSun ) ) };
            const auto up{ glm::cross( toSun, right ) };
            const auto eye{ mInputs.mCamera->GetPosition() };
            auto halfWidth{ kFogShadowSmallest };

            for ( auto &cascade: frame.mCascades ) {
                const auto across{ 2.0f * halfWidth / static_cast<f32>( kFogShadowWidth ) };
                const auto along{ 2.0f * halfWidth / static_cast<f32>( kFogShadowDepth ) };
                const float3 cell{ glm::round( glm::dot( eye, right ) / across ) * across, glm::round( glm::dot( eye, up ) / across ) * across,
                    glm::round( glm::dot( eye, toSun ) / along ) * along };
                cascade = float4{ right * cell.x + up * cell.y + toSun * cell.z, halfWidth };
                halfWidth *= kFogShadowScale;
            }

            frame.mRight = float4{ right, 0.0f };
            frame.mUp = float4{ up, 0.0f };
            frame.mToSun = float4{ toSun, 0.0f };
        }

        context.UploadValue( info.mShadowFrame, 0, frame );
    }

    auto AirModule::RegisterShadow( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Fog_Shadow" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "FogShadow_Comp.slang", FGStageType::eCompute ) ) };
        const auto &info{ graph.GetData<AirInfo>() };

        graph.AddTask( FGTask::Compute( "Fog_Shadow", kPassGroup )
            .Reads( info.mShadowFrame )
            .Reads( graph.GetData<VolumeModuleInfo>().mData )
            .Writes( info.mShadowDepth )
            .RunsWhen( [this] { return NeedsShadow(); } )
            .Executes( [pipeline]( ComputeContext &context, Blackboard &blackboard ) {
                struct Parameters {
                    u64 mFrame{};
                    u64 mVolumes{};
                    u32 mCascade{};
                } parameters{
                    .mFrame = context.GetAddress( blackboard.Get<AirInfo>().mShadowFrame ),
                    .mVolumes = context.GetAddress( blackboard.Get<VolumeModuleInfo>().mData ),
                };
                context.Bind( pipeline );

                for ( ; parameters.mCascade < kFogShadowCascades; ++parameters.mCascade ) {
                    context.SetParameters( parameters );
                    context.Dispatch( GetGroups( kFogShadowWidth, kImageGroup ), GetGroups( kFogShadowWidth, kImageGroup ), 1 );
                }
            } ) );
    }

    auto AirModule::RegisterGrid( FrameGraph &graph ) -> void {
        RegisterLighting( graph );
        RegisterIntegration( graph );
    }

    auto AirModule::RegisterLighting( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Fog_Lighting" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "FogLighting_Comp.slang", FGStageType::eCompute ) ) };
        const auto &info{ graph.GetData<AirInfo>() };
        const auto &shadows{ graph.GetData<ShadowMapInfo>() };

        auto task{ FGTask::Compute( "Fog_Lighting", kPassGroup ) };
        task.Reads( info.mFrame )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( graph.GetData<GeomShadingModuleInfo>().mIrradianceCubeRT )
            .Reads( info.mLightingHistory )
            .Reads( info.mExtinctionHistory )
            .Writes( info.mLighting )
            .Writes( info.mExtinction );

        if ( HasSharpShafts() ) {
            task.Reads( info.mSunHistory ).Writes( info.mSun );
        }

        if ( const auto *atmosphere{ graph.TryGetData<AtmosphereModuleInfo>() } ) {
            task.Reads( atmosphere->mParameters ).Reads( atmosphere->mTransmittance );
        }

        ReadLights( task, graph );
        ReadAmbientLight( task, graph );
        ReadAirShadow( task, graph );

        ReadShadowMaps( task, shadows );

        graph.AddTask( task.RunsWhen( [this] { return HasFog(); } )
            .Executes( [this, pipeline]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<AirInfo>() };
                const auto &shadows{ blackboard.Get<ShadowMapInfo>() };
                const bool isSharp{ HasSharpShafts() };
                struct Parameters {
                    u64 mFrame{};
                    u64 mCamera{};
                    u64 mShadows{};
                    u32 mShadowCount{};
                    u32 mLighting{};
                    u32 mExtinction{};
                    u32 mSun{ kNoAirTexture };
                    u32 mHistory{};
                    u32 mExtinctionHistory{};
                    u32 mSunHistory{ kNoAirTexture };
                    u32 mIrradiance{};
                    u32 mSampler{};
                    f32 mAmbientScale{};
                } parameters{
                    .mFrame = context.GetAddress( info.mFrame ),
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mShadows = context.GetAddress( shadows.mRecordsBuffer ),
                    .mShadowCount = shadows.mRecordCount,
                    .mLighting = context.GetUAV( info.mLighting ),
                    .mExtinction = context.GetUAV( info.mExtinction ),
                    .mSun = isSharp ? context.GetUAV( info.mSun ) : kNoAirTexture,
                    .mHistory = context.GetSRV( info.mLightingHistory ),
                    .mExtinctionHistory = context.GetSRV( info.mExtinctionHistory ),
                    .mSunHistory = isSharp ? context.GetSRV( info.mSunHistory ) : kNoAirTexture,
                    .mIrradiance = context.GetSRV( blackboard.Get<GeomShadingModuleInfo>().mIrradianceCubeRT ),
                    .mSampler = context.GetSampler( info.mSampler ),
                    .mAmbientScale = mInputs.mAmbientScale,
                };
                const auto &grid{ mFrame.mAir.mGrid };
                context.Bind( pipeline );
                context.SetParameters( parameters );
                context.Dispatch( GetGroups( grid.x, kGridGroup ), GetGroups( grid.y, kGridGroup ), GetGroups( grid.z, kGridGroup ) );
            } ) );
    }

    auto AirModule::RegisterIntegration( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Fog_Integration" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "FogIntegrate_Comp.slang", FGStageType::eCompute ) ) };
        const auto &info{ graph.GetData<AirInfo>() };

        auto task{ FGTask::Compute( "Fog_Integration", kPassGroup ) };
        task.Reads( info.mFrame )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( info.mLighting )
            .Reads( info.mExtinction )
            .Writes( info.mRadiance )
            .Writes( info.mTransmittance );

        if ( const auto *atmosphere{ graph.TryGetData<AtmosphereModuleInfo>() }; atmosphere && atmosphere->mHazeRadiance.mHandle ) {
            task.Reads( atmosphere->mParameters )
                .Reads( atmosphere->mHazeRadiance )
                .Reads( atmosphere->mHazeTransmittance );
        }

        graph.AddTask( task.RunsWhen( [this] { return HasFog(); } )
            .Executes( [this, pipeline]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<AirInfo>() };
                struct Parameters {
                    u64 mFrame{};
                    u64 mCamera{};
                    u32 mLighting{};
                    u32 mExtinction{};
                    u32 mRadiance{};
                    u32 mTransmittance{};
                } parameters{
                    .mFrame = context.GetAddress( info.mFrame ),
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mLighting = context.GetSRV( info.mLighting ),
                    .mExtinction = context.GetSRV( info.mExtinction ),
                    .mRadiance = context.GetUAV( info.mRadiance ),
                    .mTransmittance = context.GetUAV( info.mTransmittance ),
                };
                const auto &grid{ mFrame.mAir.mGrid };
                context.Bind( pipeline );
                context.SetParameters( parameters );
                context.Dispatch( GetGroups( grid.x, kImageGroup ), GetGroups( grid.y, kImageGroup ), 1 );
            } ) );

        // This frame's cells become the next one's history by trading places, not by copies.
        graph.SwapTexturesAfterPass( "Fog_Lighting", info.mLighting, info.mLightingHistory );
        graph.SwapTexturesAfterPass( "Fog_Lighting", info.mExtinction, info.mExtinctionHistory );

        if ( HasSharpShafts() ) {
            graph.SwapTexturesAfterPass( "Fog_Lighting", info.mSun, info.mSunHistory );
        }
    }

    auto AirModule::RegisterSmoke( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Smoke_Render" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "smoke/SmokeRender_Comp.slang", FGStageType::eCompute ) ) };
        auto &info{ graph.GetOrCreate<AirInfo>() };
        const auto &shadows{ graph.GetData<ShadowMapInfo>() };

        auto task{ FGTask::Compute( "Smoke_Render", kPassGroup ) };
        task.Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .Reads( graph.GetData<GeomShadingModuleInfo>().mIrradianceCubeRT )
            .Writes( info.mSmoke )
            .Writes( info.mSmokeRange );

        if ( const auto *atmosphere{ graph.TryGetData<AtmosphereModuleInfo>() } ) {
            task.Reads( atmosphere->mTransmittance );
        }

        // It draws what the others read of the air.
        info.mIsDrawingSmoke = true;
        ReadAirLight( task, graph );
        info.mIsDrawingSmoke = false;

        ReadLights( task, graph );
        ReadAmbientLight( task, graph );
        ReadAirShadow( task, graph );

        ReadShadowMaps( task, shadows );

        graph.AddTask( task.RunsWhen( [this] { return HasSmoke(); } )
            .Executes( [this, pipeline]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<AirInfo>() };
                const auto &shadows{ blackboard.Get<ShadowMapInfo>() };
                const auto steps{ GetSmokeSteps( mQuality ) };
                struct Parameters {
                    u64 mCamera{};
                    u64 mShadows{};
                    u32 mShadowCount{};
                    u32 mDepth{};
                    u32 mOutput{};
                    u32 mRange{};
                    u32 mIrradiance{};
                    u32 mSampler{};
                    f32 mAmbientScale{};
                    f32 mStepScale{};
                    u32 mLightInterval{};
                    u32 mFrameIndex{};
                    u32 mPadding{};
                    u32 mPaddingEnd{};
                } parameters{
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mShadows = context.GetAddress( shadows.mRecordsBuffer ),
                    .mShadowCount = shadows.mRecordCount,
                    .mDepth = context.GetSRV( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                    .mOutput = context.GetUAV( info.mSmoke ),
                    .mRange = context.GetUAV( info.mSmokeRange ),
                    .mIrradiance = context.GetSRV( blackboard.Get<GeomShadingModuleInfo>().mIrradianceCubeRT ),
                    .mSampler = context.GetSampler( info.mSampler ),
                    .mAmbientScale = mInputs.mAmbientScale,
                    .mStepScale = steps.mLength,
                    .mLightInterval = steps.mLightInterval,
                    .mFrameIndex = mInputs.mAveragesFrames ? mFrame.mFrameIndex : 0,
                };
                const auto [width, height]{ InferDimensions( mResolution ) };
                context.Bind( pipeline );
                context.SetParameters( parameters );
                context.Dispatch( GetGroups( static_cast<u32>( width ), 2 * kImageGroup ), GetGroups( static_cast<u32>( height ), 2 * kImageGroup ), 1 );
            } ) );
    }

    auto AirModule::RegisterShafts( FrameGraph &graph ) -> void {
        if ( !HasSharpShafts() ) {
            return;
        }

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Fog_Shafts" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "FogShafts_Comp.slang", FGStageType::eCompute ) ) };
        const auto &info{ graph.GetData<AirInfo>() };
        const auto &shadows{ graph.GetData<ShadowMapInfo>() };

        auto task{ FGTask::Compute( "Fog_Shafts", kPassGroup ) };
        task.Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .Reads( info.mSun )
            .Writes( info.mShafts );
        ReadLights( task, graph );
        ReadAirLight( task, graph );

        ReadShadowMaps( task, shadows );

        graph.AddTask( task.RunsWhen( [this] { return HasFog(); } )
            .Executes( [this, pipeline]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<AirInfo>() };
                const auto &shadows{ blackboard.Get<ShadowMapInfo>() };
                struct Parameters {
                    u64 mFrame{};
                    u64 mCamera{};
                    u64 mShadows{};
                    u32 mShadowCount{};
                    u32 mSun{};
                    u32 mDepth{};
                    u32 mOutput{};
                } parameters{
                    .mFrame = context.GetAddress( info.mFrame ),
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mShadows = context.GetAddress( shadows.mRecordsBuffer ),
                    .mShadowCount = shadows.mRecordCount,
                    .mSun = context.GetSRV( info.mSun ),
                    .mDepth = context.GetSRV( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                    .mOutput = context.GetUAV( info.mShafts ),
                };
                const auto [width, height]{ InferDimensions( mResolution ) };
                context.Bind( pipeline );
                context.SetParameters( parameters );
                context.Dispatch( GetGroups( static_cast<u32>( width ), 2 * kImageGroup ), GetGroups( static_cast<u32>( height ), 2 * kImageGroup ), 1 );
            } ) );
    }

    // Shared by the composite and the copy into every sample.
    struct FogCompositeParameters {
        u64 mCamera{};
        u32 mSource{};
        u32 mDepth{};
        u32 mSampler{};
        u32 mCopies{};
    };

    static auto GetCompositePipeline( const FrameGraph &graph, cstr name ) -> FGPipelineDescription {
        return FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( PipelineType::eGraphics )
            .SetTopology( PrimitiveTopology::eTriangleList )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( graph.GetData<GeomShadingModuleInfo>().mLightFormat )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "FogComposite_Frag.slang", FGStageType::ePixel );
    }

    static auto DrawPicture( RasterContext &context, const FGPipelineHandle pipeline, const FGTextureHandle target, const RenderResolution resolution ) -> void {
        const auto [width, height]{ InferDimensions( resolution ) };

        context.BeginRender( RenderBeginDescription{}
            .SetRenderArea( Rect{ static_cast<i32>( width ), static_cast<i32>( height ) } )
            .AddRenderTarget( target, Color{}, LoadOp::eClear ) );
        context.SetViewport( ViewportState{}.AddViewportAndScissorRect( Viewport{ width, height } ) );
        context.Bind( pipeline );
        context.Draw( 3 );
        context.EndRender();
    }

    auto AirModule::RegisterComposite( FrameGraph &graph ) -> void {
        const auto [width, height]{ InferDimensions( mResolution ) };
        const auto pipeline{ graph.Create( GetCompositePipeline( graph, "Fog_Composite" ) ) };

        auto &info{ graph.GetOrCreate<AirInfo>() };
        info.mSceneCopy = graph.CreateTransient( FGTextureDescription{}
            .SetName( "Fog_SceneCopy" )
            .SetWidth( static_cast<u32>( width ) )
            .SetHeight( static_cast<u32>( height ) )
            .SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::CopyDest ) );

        const auto color{ graph.GetData<GeomShadingModuleInfo>().mColorImage };
        const auto runs{ [this] { return ( HasFog() || HasSmoke() ) && !mInputs.mIsAtmosphere; } };

        graph.AddTask( FGTask::Transfer( "Fog_SceneCopy", kPassGroup )
            .CopySource( color )
            .CopyDestination( info.mSceneCopy )
            .RunsWhen( runs )
            .Executes( [this, color]( TransferContext &context, Blackboard &blackboard ) {
                const auto [width, height]{ InferDimensions( mResolution ) };
                const TextureSlice slice{ .mWidth = static_cast<u32>( width ), .mHeight = static_cast<u32>( height ), .mDepth = 1 };
                context.CopyTexture( color, slice, blackboard.Get<AirInfo>().mSceneCopy, slice );
            } ) );

        auto task{ FGTask::Raster( "Fog_Composite", kPassGroup ) };
        task.Reads( info.mSceneCopy )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .ColorAttachment( color );
        ReadLightShafts( task, graph );

        graph.AddTask( task.RunsWhen( runs )
            .Executes( [this, pipeline, color]( RasterContext &context, Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<AirInfo>() };
                context.SetParameters( FogCompositeParameters{
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mSource = context.GetSRV( info.mSceneCopy ),
                    .mDepth = context.GetSRV( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                    .mSampler = context.GetSampler( info.mSampler ),
                } );
                DrawPicture( context, pipeline, color, mResolution );
            } ) );
    }

    auto AirModule::RegisterMultisample( FrameGraph &graph, const Multisampling samples ) -> void {
        const auto pipeline{ graph.Create( GetCompositePipeline( graph, "Air_Multisample" ).SetMultisampling( samples ) ) };
        const auto &shading{ graph.GetData<GeomShadingModuleInfo>() };

        graph.AddTask( FGTask::Raster( "Air_Multisample", kPassGroup )
            .Reads( shading.mColorImage )
            .ColorAttachment( shading.mRasterColorImage )
            .Executes( [this, pipeline]( RasterContext &context, Blackboard &blackboard ) {
                const auto &shading{ blackboard.Get<GeomShadingModuleInfo>() };
                context.SetParameters( FogCompositeParameters{
                    .mSource = context.GetSRV( shading.mColorImage ),
                    .mSampler = context.GetSampler( blackboard.Get<AirInfo>().mSampler ),
                    .mCopies = 1,
                } );
                DrawPicture( context, pipeline, shading.mRasterColorImage, mResolution );
            } ) );
    }
}// namespace mikoto::renderer
