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

#include <Core/String.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/TerrainModule.hh>
#include <Renderer/ForwardRenderer/Passes/VolumeModule.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    // Matches CloudsParameters in Clouds_Common.slang.
    struct CloudsParameters {
        SPointer mFrame{};
        SPointer mCamera{};
        u32 mOutput{};
        u32 mMetadata{};
        u32 mInput{};
        u32 mInputMetadata{};
        u32 mHistory{};
        u32 mHistoryMetadata{};
        u32 mDepth{};
        u32 mVolume{};
        u32 mNear{};
        u32 mNearMetadata{};
        u32 mLayer{};
    };

    // CloudsParameters::mLayer, as kCloudLayer* in Clouds_Common.slang.
    enum class CloudLayer : u32 {
        eAll,
        eNear,
        eFar
    };

    // Group sizes of the cloud shaders ( ShaderConstants.slang ).
    static constexpr u32 kVolumeGroupSide{ 4 };
    static constexpr u32 kImageGroupSide{ 8 };
    static constexpr u32 kMipGroupSide{ 4 };
    static constexpr u32 kDistanceLineCapacity{ 256 };
    static constexpr u32 kDistancePackedVoxels{ 4 };
    static constexpr u32 kDistanceLineDispatchWidth{ 16384 };
    static constexpr u32 kDistanceAxes{ 3 };
    static constexpr u32 kDistancePackAxis{ 3 };

    static auto Groups( u32 count, u32 groupSide ) -> u32 {
        return ( count + groupSide - 1 ) / groupSide;
    }

    static auto Pipeline( FrameGraph &graph, cstr name, cstr shader ) -> FGPipelineHandle {
        return graph.Create( FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( shader, FGStageType::eCompute ) );
    }

    static auto FrameParameters( ComputeContext &ctx, Blackboard &b ) -> CloudsParameters {
        return { .mFrame = ctx.GetAddress( b.Get<CloudsModuleInfo>().mFrame ) };
    }

    static auto ViewParameters( ComputeContext &ctx, Blackboard &b ) -> CloudsParameters {
        auto parameters{ FrameParameters( ctx, b ) };
        parameters.mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData );

        return parameters;
    }

    // Every pass that evaluates density reads the frame, the records and grids, the interaction
    // shapes and the noise; the fields and skip distances of every cloud too.
    static auto ReadsDensity( FGTask &task, const CloudsModuleInfo &clouds ) -> FGTask & {
        ForEachCloudDensityResource( clouds, [&task]( const auto handle ) { task.Reads( handle ); } );

        return task;
    }

    // Passes that light a sample read the light caches, the ambient, the mesh shadows and the atmosphere.
    static auto ReadsLighting( FGTask &task, FrameGraph &graph ) -> FGTask & {
        const auto &clouds{ graph.GetData<CloudsModuleInfo>() };
        const auto &atmosphere{ graph.GetData<AtmosphereModuleInfo>() };

        ReadsDensity( task, clouds )
            .Reads( clouds.mMeshShadows )
            .Reads( clouds.mLocalLights )
            .Reads( clouds.mAmbient )
            .Reads( atmosphere.mParameters )
            .Reads( atmosphere.mTransmittance );

        for ( const auto &volume: clouds.mVolumes ) {
            task.Reads( volume.mLighting )
                .Reads( volume.mLocalLighting );
        }

        // Sun maps exist for the registered clouds only; the rest of the array is unset.
        for ( usize index{}; index < clouds.mVolumes.size(); ++index ) {
            task.Reads( clouds.mSunMaps[index] );
        }

        return task;
    }

    auto CloudsModule::RegisterModelPasses( FrameGraph &graph ) -> void {
        RegisterNoise( graph );
        RegisterFields( graph );
        RegisterDistances( graph );
    }

    // The detail noise, base-shape noise and weather map are baked once, then the detail noise's
    // mips are built one level at a time through the scratch volume.
    auto CloudsModule::RegisterNoise( FrameGraph &graph ) -> void {
        const auto &clouds{ graph.GetData<CloudsModuleInfo>() };
        const auto detail{ Pipeline( graph, "Clouds_NoisePipeline", "CloudsNoise_Comp.slang" ) };
        const auto shape{ Pipeline( graph, "Clouds_ShapeNoisePipeline", "CloudsShapeNoise_Comp.slang" ) };
        const auto weather{ Pipeline( graph, "Clouds_WeatherPipeline", "CloudsWeather_Comp.slang" ) };

        graph.AddTask( FGTask::Compute( "Pass_Clouds_Noise" )
            .Reads( clouds.mFrame )
            .Writes( clouds.mDetailNoise )
            .Writes( clouds.mShapeNoise )
            .Writes( clouds.mWeatherMap )
            .Executes( [this, detail, shape, weather]( ComputeContext &ctx, Blackboard &b ) {
                if ( !mNoiseDirty ) {
                    return;
                }

                const auto &clouds{ b.Get<CloudsModuleInfo>() };
                auto parameters{ FrameParameters( ctx, b ) };

                parameters.mOutput = ctx.GetUAV( clouds.mDetailNoise );
                ctx.Bind( detail );
                ctx.SetParameters( parameters );
                ctx.Dispatch( Groups( kCloudDetailNoiseSide, kVolumeGroupSide ), Groups( kCloudDetailNoiseSide, kVolumeGroupSide ), Groups( kCloudDetailNoiseSide, kVolumeGroupSide ) );

                parameters.mOutput = ctx.GetUAV( clouds.mShapeNoise );
                ctx.Bind( shape );
                ctx.SetParameters( parameters );
                ctx.Dispatch( Groups( kCloudShapeNoiseSide, kVolumeGroupSide ), Groups( kCloudShapeNoiseSide, kVolumeGroupSide ), Groups( kCloudShapeNoiseSide, kVolumeGroupSide ) );

                parameters.mOutput = ctx.GetUAV( clouds.mWeatherMap );
                ctx.Bind( weather );
                ctx.SetParameters( parameters );
                ctx.Dispatch( Groups( kCloudWeatherSide, kImageGroupSide ), Groups( kCloudWeatherSide, kImageGroupSide ), 1 );
            } ) );

        struct NoiseMipParameters {
            u32 mInput{};
            u32 mOutput{};
            u32 mMip{};
        };

        const auto mips{ Pipeline( graph, "Clouds_NoiseMipPipeline", "CloudsNoiseMip_Comp.slang" ) };

        for ( u32 mip{ 1 }; mip < kCloudDetailNoiseMipCount; ++mip ) {
            const u32 side{ kCloudDetailNoiseSide >> mip };

            graph.AddTask( FGTask::Compute( string::Format( "Pass_Clouds_NoiseMip_{}", mip ) )
                .Reads( clouds.mDetailNoise )
                .Writes( clouds.mNoiseMipScratch )
                .Executes( [this, mips, mip, side]( ComputeContext &ctx, Blackboard &b ) {
                    if ( !mNoiseDirty ) {
                        return;
                    }

                    const auto &clouds{ b.Get<CloudsModuleInfo>() };
                    const NoiseMipParameters parameters{ .mInput = ctx.GetSRV( clouds.mDetailNoise ), .mOutput = ctx.GetUAV( clouds.mNoiseMipScratch ), .mMip = mip };

                    ctx.Bind( mips );
                    ctx.SetParameters( parameters );
                    ctx.Dispatch( Groups( side, kMipGroupSide ), Groups( side, kMipGroupSide ), Groups( side, kMipGroupSide ) );
                } ) );

            graph.AddTask( FGTask::Transfer( string::Format( "Pass_Clouds_NoiseMipCopy_{}", mip ) )
                .CopySource( clouds.mNoiseMipScratch )
                .CopyDestination( clouds.mDetailNoise )
                .Executes( [this, mip, side]( TransferContext &ctx, Blackboard &b ) {
                    if ( !mNoiseDirty ) {
                        return;
                    }

                    const auto &clouds{ b.Get<CloudsModuleInfo>() };
                    const TextureSlice source{ .mWidth = side, .mHeight = side, .mDepth = side };
                    auto destination{ source };
                    destination.mMipLevel = mip;

                    ctx.CopyTexture( clouds.mNoiseMipScratch, source, clouds.mDetailNoise, destination );

                    if ( mip + 1 == kCloudDetailNoiseMipCount ) {
                        mNoiseDirty = false;
                    }
                } ) );
        }
    }

    // Voxel fields of dirty clouds with fields; cloudscapes have none.
    auto CloudsModule::RegisterFields( FrameGraph &graph ) -> void {
        const auto pipeline{ Pipeline( graph, "Clouds_ModelPipeline", "CloudsModel_Comp.slang" ) };

        for ( u32 index{}; index < mCapacity; ++index ) {
            const auto &clouds{ graph.GetData<CloudsModuleInfo>() };

            graph.AddTask( FGTask::Compute( string::Format( "Pass_Clouds_Model_{}", index ) )
                .Reads( clouds.mFrame )
                .Reads( clouds.mModels )
                .Reads( clouds.mPaths )
                .Reads( clouds.mDetailNoise )
                .Reads( clouds.mShapeNoise )
                .Reads( clouds.mWeatherMap )
                .Writes( clouds.mVolumes[index].mField )
                .Executes( [this, pipeline, index]( ComputeContext &ctx, Blackboard &b ) {
                    if ( !HasField( index ) || !mFieldDirty[index] ) {
                        return;
                    }

                    auto parameters{ FrameParameters( ctx, b ) };
                    parameters.mVolume = index;
                    parameters.mOutput = ctx.GetUAV( b.Get<CloudsModuleInfo>().mVolumes[index].mField );

                    ctx.Bind( pipeline );
                    ctx.SetParameters( parameters );
                    ctx.Dispatch( Groups( mFrame.mFieldSize.x, kVolumeGroupSide ), Groups( mFrame.mFieldSize.y, kVolumeGroupSide ), Groups( mFrame.mFieldSize.z, kVolumeGroupSide ) );
                    mFieldDirty[index] = false;
                } ) );
        }
    }

    // Distances after every field change, even with skipping off: the pack pass also writes the
    // signed distance and the scalar grids' profile into the field. Two float2 scratch grids are
    // shared by every cloud ( 128 MiB at 256 x 128 x 256 ); the graph orders their bakes.
    auto CloudsModule::RegisterDistances( FrameGraph &graph ) -> void {
        struct DistanceParameters {
            SPointer mFrame{};
            SPointer mInput{};
            SPointer mOutput{};
            u32 mVolume{};
            u32 mAxis{};
            u32 mModelOutput{};
        };

        const auto pipeline{ Pipeline( graph, "Clouds_DistancePipeline", "CloudsDistance_Comp.slang" ) };

        for ( u32 index{}; index < mCapacity; ++index ) {
            for ( u32 axis{}; axis <= kDistancePackAxis; ++axis ) {
                const auto &clouds{ graph.GetData<CloudsModuleInfo>() };

                // x: field to A; y: A to B; z: B to A; pack: A to the packed buffer and the field.
                const auto input{ axis == 2 ? clouds.mDistanceScratchB : clouds.mDistanceScratchA };
                const auto output{ axis == kDistancePackAxis ? clouds.mDistanceFields : axis == 1 ? clouds.mDistanceScratchB : clouds.mDistanceScratchA };
                const auto field{ clouds.mVolumes[index].mField };

                auto task{ FGTask::Compute( string::Format( "Pass_Clouds_Distance_{}_{}", index, axis ) ) };
                task.Reads( clouds.mFrame )
                    .Reads( clouds.mModels );

                if ( axis == 0 ) {
                    task.Reads( field );
                }
                else {
                    task.Reads( input );
                }

                // The pack pass rewrites the field in place; it also keeps earlier clouds' bytes.
                if ( axis == kDistancePackAxis ) {
                    task.Writes( field );
                }

                task.Writes( output );

                graph.AddTask( task.Executes( [this, pipeline, input, output, field, index, axis]( ComputeContext &ctx, Blackboard &b ) {
                    if ( !HasField( index ) || !mDistanceDirty[index] ) {
                        return;
                    }

                    const auto size{ mFrame.mFieldSize };
                    const u32 count{ size.x * size.y * size.z };
                    const DistanceParameters parameters{
                        .mFrame = ctx.GetAddress( b.Get<CloudsModuleInfo>().mFrame ),
                        .mInput = axis == 0 ? 0 : ctx.GetAddress( input ),
                        .mOutput = ctx.GetAddress( output ),
                        .mVolume = index,
                        .mAxis = axis,
                        .mModelOutput = axis == kDistancePackAxis ? ctx.GetUAV( field ) : 0,
                    };

                    // One group per line along the axis; the pack pass runs one thread per four voxels.
                    const u32 groups{ axis == kDistancePackAxis ? Groups( Groups( count, kDistancePackedVoxels ), kDistanceLineCapacity ) : count / size[axis] };

                    ctx.Bind( pipeline );
                    ctx.SetParameters( parameters );
                    ctx.Dispatch( glm::min( groups, kDistanceLineDispatchWidth ), Groups( groups, kDistanceLineDispatchWidth ), 1 );

                    if ( axis == kDistancePackAxis ) {
                        mDistanceDirty[index] = false;
                    }
                } ) );
            }
        }
    }

    // The shadow map runs here, before surface shading reads it.
    auto CloudsModule::RegisterLightingPasses( FrameGraph &graph ) -> void {
        mLightingRegistered = true;
        RegisterLightCaches( graph );
        RegisterShadowMap( graph );
    }

    // Sky and ground light from the atmosphere's environment, when the ambient uses it.
    // Registered with the view passes: the environment cube is registered after cloud lighting.
    auto CloudsModule::RegisterAmbient( FrameGraph &graph ) -> void {
        struct AmbientParameters {
            SPointer mAtmosphere{};
            SPointer mOutput{};
            u32 mEnvironment{};
            u32 mTransmittance{};
            u32 mSampler{};
            u32 mPadding{};
        };

        const auto &clouds{ graph.GetData<CloudsModuleInfo>() };
        const auto *atmosphere{ graph.TryGetData<AtmosphereModuleInfo>() };

        if ( !atmosphere ) {
            return;
        }

        const auto pipeline{ Pipeline( graph, "Clouds_AmbientPipeline", "CloudsAmbient_Comp.slang" ) };

        graph.AddTask( FGTask::Compute( "Pass_Clouds_Ambient" )
            .Reads( atmosphere->mParameters )
            .Reads( atmosphere->mEnvironmentCube )
            .Reads( atmosphere->mTransmittance )
            .Writes( clouds.mAmbient )
            .Executes( [this, pipeline]( ComputeContext &ctx, Blackboard &b ) {
                if ( mClouds.empty() || mFrame.mAmbientModel != as<u32>( CloudAmbientModel::eAtmosphere ) ) {
                    return;
                }

                const auto &atmosphere{ b.Get<AtmosphereModuleInfo>() };
                const AmbientParameters parameters{
                    .mAtmosphere = ctx.GetAddress( atmosphere.mParameters ),
                    .mOutput = ctx.GetAddress( b.Get<CloudsModuleInfo>().mAmbient ),
                    .mEnvironment = ctx.GetSRV( atmosphere.mEnvironmentCube ),
                    .mTransmittance = ctx.GetSRV( atmosphere.mTransmittance ),
                    .mSampler = ctx.GetSampler( atmosphere.mSampler ),
                };

                ctx.Bind( pipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( 1, 1, 1 );
            } ) );
    }

    // Light caches of the voxel clouds; a quarter of their slices per frame unless reset.
    auto CloudsModule::RegisterLightCaches( FrameGraph &graph ) -> void {
        const auto pipeline{ Pipeline( graph, "Clouds_LightingPipeline", "CloudsLighting_Comp.slang" ) };

        for ( u32 index{}; index < mCapacity; ++index ) {
            const auto &clouds{ graph.GetData<CloudsModuleInfo>() };
            const auto &terrain{ graph.GetData<TerrainModuleInfo>() };
            auto task{ FGTask::Compute( string::Format( "Pass_Clouds_Lighting_{}", index ) ) };

            ReadsDensity( task, clouds );

            for ( const auto handle: { terrain.mVertices, terrain.mSamplingRecords, terrain.mHeightBounds } ) {
                task.Reads( handle );
            }

            graph.AddTask( task.Writes( clouds.mVolumes[index].mLighting )
                .Executes( [this, pipeline, index]( ComputeContext &ctx, Blackboard &b ) {
                    if ( !HasField( index ) ) {
                        return;
                    }

                    const auto size{ mFrame.mFieldSize / 2u };
                    auto parameters{ FrameParameters( ctx, b ) };
                    parameters.mVolume = index;
                    parameters.mOutput = ctx.GetUAV( b.Get<CloudsModuleInfo>().mVolumes[index].mLighting );

                    ctx.Bind( pipeline );
                    ctx.SetParameters( parameters );
                    ctx.Dispatch( Groups( size.x, kVolumeGroupSide ), Groups( size.y, kVolumeGroupSide ), Groups( size.z, kVolumeGroupSide ) );
                    mResetLighting = false;
                } ) );
        }
    }

    auto CloudsModule::RegisterViewPasses( FrameGraph &graph ) -> void {
        RegisterAmbient( graph );

        if ( HasNearLayer() ) {
            RegisterNearTrace( graph );
        }

        RegisterTrace( graph );
        RegisterTemporal( graph );

        if ( HasNearLayer() ) {
            RegisterUpscale( graph );
        }

        RegisterComposite( graph );
        RegisterBolts( graph );
    }

    // What every march reads: the clouds, their light, the scene's depth and the air in between.
    static auto TraceTask( FrameGraph &graph, cstr name ) -> FGTask {
        const auto &clouds{ graph.GetData<CloudsModuleInfo>() };
        const auto &atmosphere{ graph.GetData<AtmosphereModuleInfo>() };
        auto task{ FGTask::Compute( name ) };

        ReadsLighting( task, graph )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .Reads( atmosphere.mAerialRadiance )
            .Reads( atmosphere.mAerialTransmittance );

        if ( clouds.mHasBlueNoise ) {
            task.Reads( clouds.mBlueNoise );
        }

        return task;
    }

    auto CloudsModule::RegisterTrace( FrameGraph &graph ) -> void {
        const auto pipeline{ Pipeline( graph, "Clouds_TracePipeline", "CloudsTrace_Comp.slang" ) };
        const auto &clouds{ graph.GetData<CloudsModuleInfo>() };
        auto task{ TraceTask( graph, "Pass_Clouds_Trace" ) };

        // Behind the near layer, the march skips what that one already hides.
        if ( HasNearLayer() ) {
            task.Reads( clouds.mNearRawTransmittance );
        }

        graph.AddTask( task.Writes( clouds.mRawRadiance )
            .Writes( clouds.mRawTransmittance )
            .Executes( [this, pipeline]( ComputeContext &ctx, Blackboard &b ) {
                const auto &clouds{ b.Get<CloudsModuleInfo>() };
                auto parameters{ ViewParameters( ctx, b ) };
                parameters.mDepth = ctx.GetSRV( b.Get<PrepassModuleInfo>().mPrepassDepthTarget );
                parameters.mOutput = ctx.GetUAV( clouds.mRawRadiance );
                parameters.mMetadata = ctx.GetUAV( clouds.mRawTransmittance );

                if ( HasNearLayer() ) {
                    parameters.mNearMetadata = ctx.GetSRV( clouds.mNearRawTransmittance );
                    parameters.mLayer = as<u32>( CloudLayer::eFar );
                }

                ctx.Bind( pipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( Groups( as<u32>( mFrame.mTraceSize.x ), kImageGroupSide ), Groups( as<u32>( mFrame.mTraceSize.y ), kImageGroupSide ), 1 );
            } ) );
    }

    auto CloudsModule::RegisterNearTrace( FrameGraph &graph ) -> void {
        const auto pipeline{ Pipeline( graph, "Clouds_NearTracePipeline", "CloudsTrace_Comp.slang" ) };
        const auto &clouds{ graph.GetData<CloudsModuleInfo>() };
        auto task{ TraceTask( graph, "Pass_Clouds_NearTrace" ) };

        graph.AddTask( task.Writes( clouds.mNearRawRadiance )
            .Writes( clouds.mNearRawTransmittance )
            .Executes( [this, pipeline]( ComputeContext &ctx, Blackboard &b ) {
                const auto &clouds{ b.Get<CloudsModuleInfo>() };
                auto parameters{ ViewParameters( ctx, b ) };
                parameters.mDepth = ctx.GetSRV( b.Get<PrepassModuleInfo>().mPrepassDepthTarget );
                parameters.mOutput = ctx.GetUAV( clouds.mNearRawRadiance );
                parameters.mMetadata = ctx.GetUAV( clouds.mNearRawTransmittance );
                parameters.mLayer = as<u32>( CloudLayer::eNear );

                ctx.Bind( pipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( Groups( as<u32>( mFrame.mNearTraceSize.x ), kImageGroupSide ), Groups( as<u32>( mFrame.mNearTraceSize.y ), kImageGroupSide ), 1 );
            } ) );
    }

    // The filtered result swaps storage with its history after this pass, instead of copying both
    // images every frame.
    auto CloudsModule::RegisterTemporal( FrameGraph &graph ) -> void {
        const auto pipeline{ Pipeline( graph, "Clouds_TemporalPipeline", "CloudsTemporal_Comp.slang" ) };
        const auto &clouds{ graph.GetData<CloudsModuleInfo>() };
        auto task{ FGTask::Compute( "Pass_Clouds_Temporal" ) };

        task.Reads( clouds.mFrame )
            .Reads( clouds.mModels )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData );

        for ( const auto input: { clouds.mRawRadiance, clouds.mRawTransmittance, clouds.mRadianceHistory, clouds.mTransmittanceHistory } ) {
            task.Reads( input );
        }

        graph.AddTask( task.Writes( clouds.mRadiance )
            .Writes( clouds.mTransmittance )
            .Executes( [this, pipeline]( ComputeContext &ctx, Blackboard &b ) {
                const auto &clouds{ b.Get<CloudsModuleInfo>() };
                auto parameters{ ViewParameters( ctx, b ) };
                parameters.mInput = ctx.GetSRV( clouds.mRawRadiance );
                parameters.mInputMetadata = ctx.GetSRV( clouds.mRawTransmittance );
                parameters.mHistory = ctx.GetSRV( clouds.mRadianceHistory );
                parameters.mHistoryMetadata = ctx.GetSRV( clouds.mTransmittanceHistory );
                parameters.mOutput = ctx.GetUAV( clouds.mRadiance );
                parameters.mMetadata = ctx.GetUAV( clouds.mTransmittance );

                ctx.Bind( pipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( Groups( as<u32>( mFrame.mTraceSize.x ), kImageGroupSide ), Groups( as<u32>( mFrame.mTraceSize.y ), kImageGroupSide ), 1 );
            } ) );

        graph.SwapTexturesAfterPass( "Pass_Clouds_Temporal", clouds.mRadiance, clouds.mRadianceHistory );
        graph.SwapTexturesAfterPass( "Pass_Clouds_Temporal", clouds.mTransmittance, clouds.mTransmittanceHistory );
    }

    // The near layer's samples spread over the screen and into its own history ( CloudsUpscale_Comp ).
    auto CloudsModule::RegisterUpscale( FrameGraph &graph ) -> void {
        const auto pipeline{ Pipeline( graph, "Clouds_UpscalePipeline", "CloudsUpscale_Comp.slang" ) };
        const auto &clouds{ graph.GetData<CloudsModuleInfo>() };
        auto task{ FGTask::Compute( "Pass_Clouds_Upscale" ) };

        task.Reads( clouds.mFrame )
            .Reads( clouds.mModels )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData );

        for ( const auto input: { clouds.mNearRawRadiance, clouds.mNearRawTransmittance, clouds.mNearRadianceHistory, clouds.mNearTransmittanceHistory,
                  graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget } ) {
            task.Reads( input );
        }

        graph.AddTask( task.Writes( clouds.mNearRadiance )
            .Writes( clouds.mNearTransmittance )
            .Executes( [this, pipeline]( ComputeContext &ctx, Blackboard &b ) {
                const auto &clouds{ b.Get<CloudsModuleInfo>() };
                auto parameters{ ViewParameters( ctx, b ) };
                parameters.mInput = ctx.GetSRV( clouds.mNearRawRadiance );
                parameters.mInputMetadata = ctx.GetSRV( clouds.mNearRawTransmittance );
                parameters.mHistory = ctx.GetSRV( clouds.mNearRadianceHistory );
                parameters.mHistoryMetadata = ctx.GetSRV( clouds.mNearTransmittanceHistory );
                parameters.mDepth = ctx.GetSRV( b.Get<PrepassModuleInfo>().mPrepassDepthTarget );
                parameters.mOutput = ctx.GetUAV( clouds.mNearRadiance );
                parameters.mMetadata = ctx.GetUAV( clouds.mNearTransmittance );

                ctx.Bind( pipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( Groups( as<u32>( mFrame.mScreenSize.x ), kImageGroupSide ), Groups( as<u32>( mFrame.mScreenSize.y ), kImageGroupSide ), 1 );
            } ) );

        graph.SwapTexturesAfterPass( "Pass_Clouds_Upscale", clouds.mNearRadiance, clouds.mNearRadianceHistory );
        graph.SwapTexturesAfterPass( "Pass_Clouds_Upscale", clouds.mNearTransmittance, clouds.mNearTransmittanceHistory );
    }

    // Copy the scene out, composite the clouds over it, and copy the result back.
    auto CloudsModule::RegisterComposite( FrameGraph &graph ) -> void {
        const auto &clouds{ graph.GetData<CloudsModuleInfo>() };
        const auto color{ graph.GetData<GeomShadingModuleInfo>().mColorImage };

        graph.AddTask( FGTask::Transfer( "Pass_Clouds_SceneCopy" )
            .CopySource( color )
            .CopyDestination( clouds.mSceneCopy )
            .Executes( [this]( TransferContext &ctx, Blackboard &b ) {
                const TextureSlice slice{ .mWidth = as<u32>( mFrame.mScreenSize.x ), .mHeight = as<u32>( mFrame.mScreenSize.y ) };
                ctx.CopyTexture( b.Get<GeomShadingModuleInfo>().mColorImage, slice, b.Get<CloudsModuleInfo>().mSceneCopy, slice );
            } ) );

        const auto pipeline{ Pipeline( graph, "Clouds_CompositePipeline", "CloudsComposite_Comp.slang" ) };
        const auto &atmosphere{ graph.GetData<AtmosphereModuleInfo>() };
        auto task{ FGTask::Compute( "Pass_Clouds_Composite" ) };

        task.Reads( clouds.mFrame )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData );

        for ( const auto input: { clouds.mSceneCopy, clouds.mRadiance, clouds.mTransmittance, graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget,
                  atmosphere.mAerialRadiance, atmosphere.mAerialTransmittance } ) {
            task.Reads( input );
        }

        task.Reads( atmosphere.mParameters );

        if ( HasNearLayer() ) {
            task.Reads( clouds.mNearRadiance )
                .Reads( clouds.mNearTransmittance );
        }

        if ( const auto *fog{ graph.TryGetData<FogModuleInfo>() } ) {
            task.Reads( fog->mFrame )
                .Reads( fog->mRadiance )
                .Reads( fog->mTransmittance );
        }

        graph.AddTask( task.Writes( clouds.mComposite )
            .Executes( [this, pipeline]( ComputeContext &ctx, Blackboard &b ) {
                const auto &clouds{ b.Get<CloudsModuleInfo>() };
                auto parameters{ ViewParameters( ctx, b ) };
                parameters.mInput = ctx.GetSRV( clouds.mSceneCopy );
                parameters.mHistory = ctx.GetSRV( clouds.mRadiance );
                parameters.mHistoryMetadata = ctx.GetSRV( clouds.mTransmittance );
                parameters.mDepth = ctx.GetSRV( b.Get<PrepassModuleInfo>().mPrepassDepthTarget );
                parameters.mOutput = ctx.GetUAV( clouds.mComposite );

                if ( HasNearLayer() ) {
                    parameters.mNear = ctx.GetSRV( clouds.mNearRadiance );
                    parameters.mNearMetadata = ctx.GetSRV( clouds.mNearTransmittance );
                }

                ctx.Bind( pipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( Groups( as<u32>( mFrame.mScreenSize.x ), kImageGroupSide ), Groups( as<u32>( mFrame.mScreenSize.y ), kImageGroupSide ), 1 );
            } ) );

        graph.AddTask( FGTask::Transfer( "Pass_Clouds_Publish" )
            .CopySource( clouds.mComposite )
            .CopyDestination( color )
            .Executes( [this]( TransferContext &ctx, Blackboard &b ) {
                const TextureSlice slice{ .mWidth = as<u32>( mFrame.mScreenSize.x ), .mHeight = as<u32>( mFrame.mScreenSize.y ) };
                ctx.CopyTexture( b.Get<CloudsModuleInfo>().mComposite, slice, b.Get<GeomShadingModuleInfo>().mColorImage, slice );
            } ) );
    }

}// namespace mikoto::renderer
