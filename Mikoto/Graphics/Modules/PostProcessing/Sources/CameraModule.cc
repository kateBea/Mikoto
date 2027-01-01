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

#include <EASTL/algorithm.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Core/Light.hh>
#include <Graphics/Forward/ViewFrame.hh>
#include <Graphics/Modules/Atmosphere/AirModule.hh>
#include <Graphics/Modules/Atmosphere/CloudsModule.hh>
#include <Graphics/Modules/Atmosphere/WeatherModule.hh>
#include <Graphics/Modules/Geometry/HairModule.hh>
#include <Graphics/Modules/Geometry/PrepassModule.hh>
#include <Graphics/Modules/Lighting/IndirectLightingModule.hh>
#include <Graphics/Modules/PostProcessing/CameraModule.hh>
#include <Graphics/Modules/PostProcessing/TemporalModule.hh>
#include <Graphics/Modules/Surfaces/DecalModule.hh>
#include <Graphics/Modules/Surfaces/SurfaceModule.hh>
#include <Graphics/Modules/Surfaces/TransparencyModule.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::rhi;

    // =================================================
    // The view
    // =================================================

    CameraModule::CameraModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto CameraModule::Prepare( const ViewFrame &frame, const TemporalModule &temporal ) -> void {
        mCamera = frame.mCamera;
        mExposure = frame.mExposure;
        mFilmShift = temporal.GetFilmShiftMatrix();

        // The cascade tint is a renderer setting that works under any output.
        mCameraData.mShadowDebugView = core::as<core::u32>( frame.mSettings.mVisualizeCascades ? ShadowDebugView::eCascades : ShadowDebugView::eOff );
        mCameraData.mTime = frame.mWorld ? static_cast<core::f32>( frame.mWorld->GetTime().mPreviewTime ) : 0.0f;
    }

    auto CameraModule::RegisterCameraSetupPass( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        // Every surface pass shades OpenPBR through the camera's table bindings.
        OpenPbrTablesModule{}.RegisterPasses( graph );

        auto &info{ graph.GetOrCreate<CameraModuleInfo>() };
        auto bufferDesc{ FGBufferDescription{}
            .SetName( "CameraPass_Buffer01" )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( MKT_SIZEOF( CameraData ) )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) };
        info.mCameraData = graph.Create( bufferDesc );

        auto task{ FGTask::Transfer( "CameraInfoPass", kPassGroup ) };

        task.CopyDestination( graph.GetData<CameraModuleInfo>().mCameraData );

        if ( const auto *clouds{ graph.TryGetData<CloudsModuleInfo>() } ) {
            task.CopySource( clouds->mFrame );
        }

        if ( const auto *volumes{ graph.TryGetData<VolumeModuleInfo>() } ) {
            task.CopySource( volumes->mData );
        }

        if ( const auto *air{ graph.TryGetData<AirInfo>() } ) {
            task.CopySource( air->mFrame );
        }

        if ( const auto *hair{ graph.TryGetData<HairModuleInfo>() } ) {
            task.CopySource( hair->Get( HairStorage::eGrooms ) )
                .CopySource( hair->Get( HairStorage::eDensity ) );
        }

        if ( const auto *transparency{ graph.TryGetData<TransparencyModuleInfo>() } ) {
            task.CopySource( transparency->mFrame );
        }

        if ( const auto *decals{ graph.TryGetData<DecalModuleInfo>() } ) {
            task.CopySource( decals->mFrame );
        }

        if ( const auto *ambient{ graph.TryGetData<AmbientLightInfo>() } ) {
            task.CopySource( ambient->mFrame );
        }

        if ( const auto *weather{ graph.TryGetData<WeatherInfo>() } ) {
            task.CopySource( weather->mFrame );
        }

        graph.AddTask( task.Executes( [this]( TransferContext &ctx, core::Blackboard &b ) -> void {
            const auto &data{ b.Get<CameraModuleInfo>() };

            auto dimensions{ InferDimensions( mResolution ) };
            mCameraData.mView = mCamera->GetViewMatrix();
            SetProjection( mFilmShift * mCamera->GetProjection() );

            mCameraData.mPlaneBounds = core::float4{ mCamera->GetNearPlane(), mCamera->GetFarPlane(), .0f, .0f };
            mCameraData.mScreenDimensions = core::float4{ dimensions.first, dimensions.second, .0f, .0f };
            mCameraData.mCameraPosition = core::float4{ mCamera->GetPosition(), 1.0f };

            mCameraData.mExposure = mExposure;
            mCameraData.mVolumes = b.Contains<VolumeModuleInfo>() ? ctx.GetAddress( b.Get<VolumeModuleInfo>().mData ) : 0;

            const auto *air{ b.TryGet<AirInfo>() };
            mCameraData.mAir = air ? ctx.GetAddress( air->mFrame ) : 0;
            mCameraData.mFogShadow = air && air->mShadowFrame.mHandle ? ctx.GetAddress( air->mShadowFrame ) : 0;

            mCameraData.mClouds = b.Contains<CloudsModuleInfo>() ? ctx.GetAddress( b.Get<CloudsModuleInfo>().mFrame ) : 0;

            // Hair shadows on surfaces need the world's grooms; none while the scene has none.
            const auto *hair{ b.TryGet<HairModuleInfo>() };
            const auto *hairWorld{ hair && hair->mModule ? hair->mModule->GetWorld() : nullptr };
            mCameraData.mHairGroomCount = hairWorld ? static_cast<core::u32>( hairWorld->GetGrooms().size() ) : 0;
            mCameraData.mHairGrooms = mCameraData.mHairGroomCount > 0 ? ctx.GetAddress( hair->Get( HairStorage::eGrooms ) ) : 0;
            mCameraData.mHairDensity = mCameraData.mHairGroomCount > 0 ? ctx.GetAddress( hair->Get( HairStorage::eDensity ) ) : 0;

            // Hair's opacity shadow maps, when this view renders them ( HairModule::RegisterHairShadows ).
            const auto *opacity{ b.TryGet<HairOpacityInfo>() };
            mCameraData.mHairShadow = mCameraData.mHairGroomCount > 0 && opacity ? ctx.GetAddress( opacity->mRecord ) : 0;

            const auto *transparency{ b.TryGet<TransparencyModuleInfo>() };
            mCameraData.mTransparency = transparency ? ctx.GetAddress( transparency->mFrame ) : 0;

            const auto *decals{ b.TryGet<DecalModuleInfo>() };
            mCameraData.mDecals = decals ? ctx.GetAddress( decals->mFrame ) : 0;

            const auto *probes{ b.TryGet<ReflectionProbeModuleInfo>() };
            mCameraData.mReflectionProbes = probes ? ctx.GetAddress( probes->mFrame ) : 0;

            const auto *ambient{ b.TryGet<AmbientLightInfo>() };
            mCameraData.mAmbientLight = ambient ? ctx.GetAddress( ambient->mFrame ) : 0;

            const auto *lights{ b.TryGet<PrepassModuleInfo>() };
            mCameraData.mLights = lights && lights->mLightGrid.mHandle ? ctx.GetAddress( lights->mLightGrid ) : 0;

            const auto *weather{ b.TryGet<WeatherInfo>() };
            mCameraData.mWeather = weather && weather->mModule->IsVisible() ? ctx.GetAddress( weather->mFrame ) : 0;

            const auto &tables{ b.Get<OpenPbrTablesInfo>() };
            for ( core::usize table{}; table < tables.mTables.size(); ++table ) {
                mCameraData.mOpenPbrTables[table] = ctx.GetSRV( tables.mTables[table] );
            }
            mCameraData.mOpenPbrSampler = ctx.GetSampler( tables.mSampler );
            mCameraData.mAtmosphere = 0;
            if ( const auto *atmosphere{ b.TryGet<AtmosphereModuleInfo>() }; atmosphere && atmosphere->mSunLight ) {
                // Surface passes consume these bindings after the LUT bake.
                mCameraData.mAtmosphere = ctx.GetAddress( atmosphere->mParameters );
                mCameraData.mAtmosphereTransmittance = ctx.GetSRV( atmosphere->mTransmittance );
                mCameraData.mAtmosphereSampler = ctx.GetSampler( atmosphere->mSampler );
            }

            ctx.UploadValue( data.mCameraData, 0, mCameraData );
        } ) );
    }

    auto CameraModule::RegisterSteadyCamera( FrameGraph &graph ) -> void {
        graph.AddTask( FGTask::Transfer( "CameraInfo_Steady", kPassGroup )
            .CopyDestination( graph.GetData<CameraModuleInfo>().mCameraData )
            .RunsWhen( [this] { return mCamera != nullptr; } )
            .Executes( [this]( TransferContext &context, core::Blackboard &blackboard ) {
                SetProjection( mCamera->GetProjection() );
                context.UploadValue( blackboard.Get<CameraModuleInfo>().mCameraData, 0, mCameraData );
            } ) );
    }

    // The projection and what follows from it and the view.
    auto CameraModule::SetProjection( const core::float4x4 &projection ) -> void {
        mCameraData.mProjection = projection;
        mCameraData.mInverseProjection = glm::inverse( projection );

        // Inverted in double precision: in float the camera's position, mixed into the
        // projection's large terms, costs millimetres of reconstructed position. Shaders that
        // need the receiver exactly ( shadow visibility ) go through view space instead.
        mCameraData.mInverseViewProjection = core::float4x4{ glm::inverse( glm::dmat4{ projection } * glm::dmat4{ mCameraData.mView } ) };
    }

    // =================================================
    // Where to focus
    // =================================================

    // FocusMeter_Comp writes this where the point is on the sky.
    static constexpr f32 kNoDistance{ 0.0f };

    auto FocusMeterModule::Prepare( const ViewFrame &frame ) -> void {
        mCamera = frame.mCamera;
    }

    static auto FocusesOnScreen( const scene::Camera *camera ) -> bool {
        if ( !camera || camera->IsOrthographic() ) {
            return false;
        }

        const auto &settings{ camera->GetDepthOfFieldSettings() };
        return settings.mEnabled && settings.mFocus.mMode == scene::CameraFocusMode::eScreen;
    }

    auto FocusMeterModule::IsActive() const -> bool {
        return FocusesOnScreen( mCamera );
    }

    auto FocusMeterModule::RegisterPasses( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<FocusMeterModuleInfo>() };

        info.mDistance = graph.Create( FGBufferDescription{}
            .SetName( "FocusMeter_Distance" )
            .SetSizeBytes( sizeof( f32 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        info.mReadback = graph.Create( FGBufferDescription{}
            .SetName( "FocusMeter_Readback" )
            .SetSizeBytes( sizeof( f32 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eReadback ) );

        const auto pipeline{ graph.CreateCompute( "FocusMeter_Pipeline", "FocusMeter_Comp.slang" ) };

        const auto depth{ graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget };

        graph.AddTask( FGTask::Compute( "FocusMeter", kPassGroup )
            .Reads( depth )
            .Writes( info.mDistance )
            .RunsWhen( [this] { return IsActive(); } )
            .Executes( [this, pipeline, depth]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &focus{ mCamera->GetDepthOfFieldSettings().mFocus };

                // Matches Parameters in FocusMeter_Comp.slang.
                struct Parameters {
                    u64 mOutput{};
                    float2 mPoint{};
                    f32 mRadius{};
                    f32 mNearPlane{};
                    f32 mFarPlane{};
                    u32 mDepth{};
                };

                context.Bind( pipeline );
                context.SetParameters( Parameters{
                    .mOutput = context.GetAddress( blackboard.Get<FocusMeterModuleInfo>().mDistance ),
                    .mPoint = focus.mScreenPoint,
                    .mRadius = focus.mScreenRadius,
                    .mNearPlane = mCamera->GetNearPlane(),
                    .mFarPlane = mCamera->GetFarPlane(),
                    .mDepth = context.GetSRV( depth ),
                } );
                context.Dispatch( 1, 1, 1 );
            } ) );

        graph.AddTask( FGTask::Transfer( "FocusMeter_Copy", kPassGroup )
            .CopySource( info.mDistance )
            .CopyDestination( info.mReadback )
            .KeepAlive()
            .RunsWhen( [this] { return IsActive(); } )
            .Executes( []( TransferContext &context, Blackboard &blackboard ) {
                const auto &meter{ blackboard.Get<FocusMeterModuleInfo>() };
                context.CopyBuffer( meter.mDistance, meter.mReadback );
            } ) );

        graph.RegisterReadback( [this]( Blackboard &blackboard, const FGResources &manager ) {
            auto &meter{ blackboard.Get<FocusMeterModuleInfo>() };
            const auto *distance{ static_cast<const f32 *>( manager.GetBufferMappedAddress( meter.mReadback ) ) };
            meter.mMeasured.reset();

            if ( distance && IsActive() && *distance > kNoDistance ) {
                meter.mMeasured = *distance;
            }
        }, true );
    }

    auto FocusMeterModule::GetDistance( const FrameGraph &graph, const scene::Camera *camera ) const -> eastl::optional<f32> {
        const auto *info{ graph.TryGetData<FocusMeterModuleInfo>() };
        return info && FocusesOnScreen( camera ) ? info->mMeasured : eastl::nullopt;
    }

    // =================================================
    // How bright the picture is
    // =================================================

    // Matches LightMeter_Comp.slang.
    static constexpr u32 kGroupSize{ 8 };
    static constexpr u32 kPixelStride{ 4 };
    static constexpr u32 kInvalidImage{ ~u32{} };

    /** What the shader writes. */
    struct MeterResult {
        f32 mNits{};
        f32 mLux{};
        eastl::array<u32, kLightMeterBins> mHistogram{};
    };

    static constexpr f32 kPointRadius{ 0.006f };

    auto LightMeterModule::Prepare( const ViewFrame &frame ) -> void {
        mPoint = frame.mSettings.mView.mLightMeterPoint;
        mExposure = frame.mExposure;
    }

    auto LightMeterModule::RegisterPasses( FrameGraph &graph, const uint2 &size, const FGTextureHandle picture, const FGTextureHandle baseColor ) -> void {
        auto &info{ graph.GetOrCreate<LightMeterModuleInfo>() };

        info.mCounts = graph.Create( FGBufferDescription{}
            .SetName( "LightMeter_Counts" )
            .SetSizeBytes( sizeof( MeterResult ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        info.mReadback = graph.Create( FGBufferDescription{}
            .SetName( "LightMeter_Readback" )
            .SetSizeBytes( sizeof( MeterResult ) )
            .SetUsage( rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eReadback ) );

        const auto pipeline{ graph.CreateCompute( "LightMeter_Pipeline", "LightMeter_Comp.slang" ) };

        // The point's pass clears the counts, so it comes first.
        static constexpr cstr kStages[]{ "LightMeter_Point", "LightMeter_Histogram" };

        for ( u32 stage{}; stage < std::size( kStages ); ++stage ) {
            auto task{ FGTask::Compute( kStages[stage], kPassGroup ) };
            task.Reads( picture ).Writes( info.mCounts );

            if ( baseColor.mHandle ) {
                task.Reads( baseColor );
            }

            graph.AddTask( task
                .RunsWhen( [this] { return mPoint.has_value(); } )
                .Executes( [this, stage, pipeline, size, picture, baseColor]( ComputeContext &context, Blackboard &blackboard ) {
                    struct Parameters {
                        u64 mOutput{};
                        float2 mPoint{};
                        f32 mRadius{};
                        f32 mToNits{};
                        u32 mSource{};
                        u32 mBaseColor{};
                        u32 mStage{};
                    };

                    context.Bind( pipeline );
                    context.SetParameters( Parameters{
                        .mOutput = context.GetAddress( blackboard.Get<LightMeterModuleInfo>().mCounts ),
                        .mPoint = *mPoint,
                        .mRadius = kPointRadius,
                        .mToNits = 1.0f / kPhotometricScale,
                        .mSource = context.GetSRV( picture ),
                        .mBaseColor = baseColor.mHandle ? context.GetSRV( baseColor ) : kInvalidImage,
                        .mStage = stage,
                    } );

                    if ( stage == 0 ) {
                        context.Dispatch( 1, 1, 1 );
                        return;
                    }

                    static constexpr u32 kGroupPixels{ kGroupSize * kPixelStride };
                    context.DispatchThreads( size, kGroupPixels );
                } ) );
        }

        graph.AddTask( FGTask::Transfer( "LightMeter_Copy", kPassGroup )
            .CopySource( info.mCounts )
            .CopyDestination( info.mReadback )
            .KeepAlive()
            .RunsWhen( [this] { return mPoint.has_value(); } )
            .Executes( []( TransferContext &context, Blackboard &blackboard ) {
                const auto &meter{ blackboard.Get<LightMeterModuleInfo>() };
                context.CopyBuffer( meter.mCounts, meter.mReadback );
            } ) );

        graph.RegisterReadback( [this]( Blackboard &blackboard, const FGResources &manager ) {
            auto &meter{ blackboard.Get<LightMeterModuleInfo>() };
            const auto *result{ static_cast<const MeterResult *>( manager.GetBufferMappedAddress( meter.mReadback ) ) };
            meter.mReading.reset();

            if ( result && mPoint ) {
                meter.mReading = LightMeterReading{
                    .mNits = result->mNits,
                    .mLux = result->mLux,
                    .mExposure = mExposure,
                    .mHistogram = result->mHistogram,
                };
            }
        }, true );
    }

    auto LightMeterModule::GetReading( const FrameGraph &graph ) const -> eastl::optional<LightMeterReading> {
        const auto *info{ graph.TryGetData<LightMeterModuleInfo>() };
        return info && mPoint ? info->mReading : eastl::nullopt;
    }

}// namespace mikoto::graphics
