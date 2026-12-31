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


#include <algorithm>
#include <array>

#if MIKOTO_MODULE_RENDERER
    #include <Renderer/Core/SceneRenderer.hh>
#endif

#include <Scripting/Game/GameRendering.hh>
#include <Scripting/Game/GameSettings.hh>

namespace mikoto::scripting {

    static GameRenderingValues sValues{};
    static GameRenderingValues sProject{};
    static core::u64 sRevision{ 1 };

#if MIKOTO_MODULE_RENDERER
    // By GameRenderView.
    static constexpr std::array kViews{
        renderer::FinalImageType::eTonemap_Output,
        renderer::FinalImageType::eVisibilityBuffer,
        renderer::FinalImageType::eLevelsOfDetail,
        renderer::FinalImageType::eVirtualClusters,
        renderer::FinalImageType::eVirtualLevels,
        renderer::FinalImageType::eTriangleSize,
        renderer::FinalImageType::eShadowPages,
        renderer::FinalImageType::eLightContributionOverlay,
        renderer::FinalImageType::eAmbientLight,
        renderer::FinalImageType::eDenoiserColor,
        renderer::FinalImageType::eMotion,
        renderer::FinalImageType::eShadowTexels,
        renderer::FinalImageType::eShadowKept,
        renderer::FinalImageType::eShadowTiles,
        renderer::FinalImageType::eExposureColors,
        renderer::FinalImageType::eDepthOfField,
    };

    // By GameDenoiser, from eAutomatic on.
    static constexpr std::array kDenoisers{
        renderer::DenoiserBackend::eAutomatic,
        renderer::DenoiserBackend::eNrd,
        renderer::DenoiserBackend::eOidn,
        renderer::DenoiserBackend::eDlss,
    };

    static auto GetDenoiser( const renderer::DenoiserSettings &settings ) -> GameDenoiser {
        if ( !settings.mEnabled ) {
            return GameDenoiser::eOff;
        }

        const auto found{ std::ranges::find( kDenoisers, settings.mBackend ) };
        return static_cast<GameDenoiser>( 1 + std::distance( kDenoisers.begin(), found ) );
    }
#endif

    auto GameRendering::Get() -> const GameRenderingValues & {
        return sValues;
    }

    auto GameRendering::SetProject( const renderer::SceneRenderSettings &project ) -> void {
        sProject = {};

#if MIKOTO_MODULE_RENDERER
        const auto &traced{ project.mRayTracing };
        sProject = {
            .mPathTracing = traced.mPathTracingEnabled,
            .mDeferredShading = project.mShadingPath == renderer::ShadingPath::eDeferred,
            .mVirtualGeometry = project.mVirtualGeometryEnabled,
            .mLodError = project.mQuality.mLodError,
            .mVirtualShadowMaps = project.mShadowMethod == renderer::ShadowMethod::eVirtual,
            .mContactShadows = project.mContactShadowsEnabled,
            .mSampledLamps = traced.mSampledLampsEnabled,
            .mRayTracedReflections = traced.mReflectionsEnabled,
            .mIndirectLight = static_cast<GameIndirectLight>( traced.mIndirectLighting ),
            .mFogQuality = static_cast<GameFogQuality>( project.mFogQuality ),
            .mPathSamples = static_cast<core::i32>( traced.mPathSamplesPerFrame ),
            .mDenoiser = GetDenoiser( project.mDenoiser ),
            .mTemporalQuality = static_cast<GameTemporalQuality>( project.mTemporalAntiAliasing.mQuality ),
            .mMotionBlur = project.mMotionBlur.mEnabled ? project.mMotionBlur.mShutterAngle : 0.0f,
        };
#else
        ( void )project;
#endif

        Reset();
    }

    auto GameRendering::Set( const GameRenderingValues &values ) -> void {
        if ( values != sValues ) {
            sValues = values;
            ++sRevision;
        }
    }

    auto GameRendering::Reset() -> void {
        Set( sProject );
    }

    auto GameRendering::GetRevision() -> core::u64 {
        return sRevision;
    }

    auto GameRendering::ApplyTo( renderer::SceneRenderSettings &settings ) -> void {
#if MIKOTO_MODULE_RENDERER
        // What scripts left alone keeps what the project and the player have.
        const auto apply{ []( const auto GameRenderingValues::*member, auto &&change ) {
            if ( sValues.*member != sProject.*member ) {
                change( sValues.*member );
            }
        } };

        const bool canTrace{ GameSettings::IsRayTracingSupported() };
        auto &traced{ settings.mRayTracing };

        apply( &GameRenderingValues::mPathTracing, [&]( const bool value ) { traced.mPathTracingEnabled = value && canTrace; } );
        apply( &GameRenderingValues::mDeferredShading, [&]( const bool value ) {
            settings.mShadingPath = value ? renderer::ShadingPath::eDeferred : renderer::ShadingPath::eForward;
        } );
        apply( &GameRenderingValues::mVirtualGeometry, [&]( const bool value ) { settings.mVirtualGeometryEnabled = value; } );
        apply( &GameRenderingValues::mLodError, [&]( const core::f32 value ) { settings.mQuality.mLodError = value; } );

        apply( &GameRenderingValues::mVirtualShadowMaps, [&]( const bool value ) {
            settings.mShadowMethod = value ? renderer::ShadowMethod::eVirtual : renderer::ShadowMethod::eConventional;
        } );
        apply( &GameRenderingValues::mContactShadows, [&]( const bool value ) { settings.mContactShadowsEnabled = value; } );
        apply( &GameRenderingValues::mSampledLamps, [&]( const bool value ) { traced.mSampledLampsEnabled = value; } );
        apply( &GameRenderingValues::mRayTracedReflections, [&]( const bool value ) { traced.mReflectionsEnabled = value && canTrace; } );
        apply( &GameRenderingValues::mIndirectLight, [&]( const GameIndirectLight value ) {
            if ( value != GameIndirectLight::eRayTraced || canTrace ) {
                traced.mIndirectLighting = static_cast<renderer::IndirectLighting>( value );
            }
        } );
        apply( &GameRenderingValues::mFogQuality, [&]( const GameFogQuality value ) { settings.mFogQuality = static_cast<renderer::FogQuality>( value ); } );

        apply( &GameRenderingValues::mPathSamples, [&]( const core::i32 value ) {
            traced.mPathSampleBudget = renderer::PathSampleBudget::eFixed;
            traced.mPathSamplesPerFrame = static_cast<core::u32>( std::max( value, 1 ) );
        } );
        apply( &GameRenderingValues::mDenoiser, [&]( const GameDenoiser value ) {
            settings.mDenoiser.mEnabled = value != GameDenoiser::eOff;

            if ( settings.mDenoiser.mEnabled ) {
                settings.mDenoiser.mBackend = kDenoisers[static_cast<core::usize>( value ) - 1];
            }
        } );

        apply( &GameRenderingValues::mTemporalQuality, [&]( const GameTemporalQuality value ) {
            settings.mTemporalAntiAliasing.mQuality = static_cast<renderer::TemporalQuality>( value );
        } );
        apply( &GameRenderingValues::mMotionBlur, [&]( const core::f32 value ) {
            settings.mMotionBlur = { .mEnabled = value > 0.0f, .mShutterAngle = value };
        } );

        if ( sValues.mView != GameRenderView::ePicture ) {
            settings.mView.mFinalImage = kViews[static_cast<core::usize>( sValues.mView )];
            settings.mDenoiser.mShowsGuides |= sValues.mView == GameRenderView::eNoise;
        }

        settings.Sanitize();
#else
        ( void )settings;
#endif
    }

}// namespace mikoto::scripting
