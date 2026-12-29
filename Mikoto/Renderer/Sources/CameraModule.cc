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

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/AirModule.hh>
#include <Renderer/ForwardRenderer/Passes/AmbientLightModule.hh>
#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/DecalModule.hh>
#include <Renderer/ForwardRenderer/Passes/HairModule.hh>
#include <Renderer/ForwardRenderer/Passes/OpenPbrTablesModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/ReflectionProbeModule.hh>
#include <Renderer/ForwardRenderer/Passes/TransparencyModule.hh>
#include <Renderer/ForwardRenderer/Passes/VolumeModule.hh>
#include <Renderer/ForwardRenderer/Passes/WeatherModule.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::renderer::rhi;

    CameraModule::CameraModule( renderer::rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto CameraModule::SetExposure( core::f32 exposure ) -> void {
        MKT_BEGIN_PROFILER();
        mExposure = exposure;
    }

    auto CameraModule::SetCamera( const scene::Camera *camera ) -> void {
        MKT_BEGIN_PROFILER();
        mCamera = camera;
    }

    auto CameraModule::SetTime( const core::f64 seconds ) -> void {
        mCameraData.mTime = static_cast<core::f32>( seconds );
    }

    auto CameraModule::RegisterCameraSetupPass( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        // Every surface pass shades OpenPBR through the camera's table bindings.
        OpenPbrTablesModule{}.RegisterPasses( graph );

        auto &info{ graph.GetOrCreate<CameraModuleInfo>() };
        auto bufferDesc{ FGBufferDescription{}
            .SetName( "CameraPass_Buffer01" )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured | renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( MKT_SIZEOF( CameraData ) )
            .SetHeapType( renderer::rhi::HeapType::eDeviceLocal ) };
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

    auto CameraModule::SetFilmShift( const core::float4x4 &shift ) -> void {
        mFilmShift = shift;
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

    auto CameraModule::SetShadowDebugView( const ShadowDebugView view ) -> void {
        mCameraData.mShadowDebugView = core::as<core::u32>( view );
    }
}// namespace mikoto::renderer
