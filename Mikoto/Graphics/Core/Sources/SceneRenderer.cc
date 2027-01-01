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
#include <mutex>

#include <EASTL/algorithm.h>
#include <EASTL/memory.h>
#include <EASTL/string.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Graphics/Compatibility/CompatibilityRenderer.hh>
#include <Graphics/Core/SceneRenderer.hh>
#include <Graphics/Forward/ForwardRenderer.hh>
#include <Graphics/Modules/Lighting/ShadowMappingModule.hh>

#include <Logging/Logger.hh>

#include <Rhi/GpuDevice.hh>
#include <Rhi/Utility.hh>

#include <Scene/World.hh>

namespace mikoto::graphics {

    // =================================================
    // Features of other modules
    // =================================================

    struct RegisteredViewFeature {
        eastl::string mName{};
        ViewFeatureFactory mFactory{};
    };

    // Function-local statics: registration can run before main's static objects exist.
    static auto GetRegistryMutex() -> std::mutex & {
        static std::mutex mutex{};
        return mutex;
    }

    static auto GetRegisteredFeatures() -> eastl::vector<RegisteredViewFeature> & {
        static eastl::vector<RegisteredViewFeature> features{};
        return features;
    }

    auto ViewFeatureRegistry::Register( eastl::string_view name, ViewFeatureFactory factory ) -> void {
        const std::lock_guard lock{ GetRegistryMutex() };
        auto &features{ GetRegisteredFeatures() };

        // Re-registering replaces the factory but keeps the feature's place in the order.
        const auto found{ eastl::find_if( features.begin(), features.end(), [&]( const RegisteredViewFeature &feature ) {
            return feature.mName == name;
        } ) };

        if ( found != features.end() ) {
            found->mFactory = eastl::move( factory );
            return;
        }

        features.push_back( RegisteredViewFeature{ .mName = eastl::string{ name }, .mFactory = eastl::move( factory ) } );
    }

    auto ViewFeatureRegistry::Unregister( eastl::string_view name ) -> void {
        const std::lock_guard lock{ GetRegistryMutex() };

        eastl::erase_if( GetRegisteredFeatures(), [&]( const RegisteredViewFeature &feature ) {
            return feature.mName == name;
        } );
    }

    auto ViewFeatureRegistry::Create( rhi::RenderResolution resolution ) -> eastl::vector<eastl::unique_ptr<IViewFeature>> {
        const std::lock_guard lock{ GetRegistryMutex() };
        eastl::vector<eastl::unique_ptr<IViewFeature>> features{};

        for ( const auto &registered: GetRegisteredFeatures() ) {
            if ( auto feature{ registered.mFactory( resolution ) } ) {
                features.push_back( eastl::move( feature ) );
            }
        }

        return features;
    }

    // =================================================
    // A renderer of scenes
    // =================================================

    auto SceneViewOptions::ShowsInfo() const -> bool {
        return mInfoOverlay && ( mEditorOverlays || mIsEditorView );
    }

    auto ISceneRenderer::Create() -> SceneRendererCreateInfo {
        return {};
    }

    auto GetSceneEnvironment( const scene::World *world ) -> SceneEnvironment {
        if ( !world ) {
            return {};
        }

        return SceneEnvironment{
            .mSkybox = world->GetSkyPicture(),
            .mToneMapper = world->GetToneMapping(),
            .mIntensity = world->GetEnvironmentIntensity(),
        };
    }

    auto GetSceneBackground( const scene::CameraClearFlags flags ) -> SceneBackgroundType {
        switch ( flags ) {
            case scene::CameraClearFlags::eSkybox:
                return SceneBackgroundType::eSkybox;
            case scene::CameraClearFlags::eBlurredSkybox:
                return SceneBackgroundType::ePrefilterMap;
            default:
                return SceneBackgroundType::eClearColor;
        }
    }

    auto SceneRendererCreateInfo::Build() const -> eastl::unique_ptr<ISceneRenderer> {
        MKT_BEGIN_PROFILER();

        if ( !mDevice ) {
            MKT_THROW_INVALID_ARGUMENT( "A scene renderer requires a GPU device." );
        }

        switch ( mType ) {
            case SceneRendererType::eForwardPlus:
                if ( !mDevice->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::BindlessDescriptorTables ) ) {
                    MKT_CORE_LOGGER_DEBUG( "ForwardPlus scene rendering requires a Vulkan or D3D12 device. Defaulting to compatibility mode." );
                }
                else {
                    return eastl::make_unique<ForwardRenderer>( *this );
                }
            default:
                return eastl::make_unique<CompatibilityRenderer>( *this );
        }
    }

    auto SceneRendererCreateInfo::SetName( eastl::string_view name ) -> SceneRendererCreateInfo & {
        MKT_BEGIN_PROFILER();
        this->mName = name;
        return *this;
    }

    auto SceneRendererCreateInfo::SetDevice( rhi::IGpuDevice *device ) -> SceneRendererCreateInfo & {
        MKT_BEGIN_PROFILER();
        this->mDevice = device;
        return *this;
    }

    auto SceneRendererCreateInfo::SetRendererType( SceneRendererType type ) -> SceneRendererCreateInfo & {
        mType = type;
        return *this;
    }

    auto SceneRendererCreateInfo::SetFlags( const SceneRendererFlags flags ) -> SceneRendererCreateInfo & {
        mFlags = flags;
        return *this;
    }

    auto SceneRendererCreateInfo::SetQuality( const QualityDescription &quality ) -> SceneRendererCreateInfo & {
        mQuality = quality;
        return *this;
    }

    auto SceneRendererCreateInfo::SetViewportConvention( rhi::ViewportConvention convention ) -> SceneRendererCreateInfo & {
        MKT_BEGIN_PROFILER();
        mViewportConvention = convention;
        return *this;
    }

    // Authoring bounds, not per-pixel checks: positive radii and sensitivities keep the
    // sampling and filter denominators finite.
    static auto SanitizeAmbientOcclusion( AmbientOcclusionSettings &settings ) -> void {
        auto &ssao{ settings.mSsao };
        ssao.mIntensity = glm::clamp( ssao.mIntensity, 0.0f, kMaxAmbientOcclusionIntensity );
        ssao.mSamples = glm::clamp( ssao.mSamples, SsaoSettings::kMinSamples, SsaoSettings::kMaxSamples );
        ssao.mRadius = glm::clamp( ssao.mRadius, SsaoSettings::kMinRadius, SsaoSettings::kMaxRadius );
        ssao.mBias = glm::clamp( ssao.mBias, 0.0f, SsaoSettings::kMaxBias );
        ssao.mBlurRadius = glm::min( ssao.mBlurRadius, SsaoSettings::kMaxBlurRadius );
        ssao.mBlurDepthSigma = glm::clamp( ssao.mBlurDepthSigma, SsaoSettings::kMinBlurDepthSigma, SsaoSettings::kMaxBlurDepthSigma );

        auto &cortao{ settings.mCortao };
        cortao.mIntensity = glm::clamp( cortao.mIntensity, 0.0f, kMaxAmbientOcclusionIntensity );
        cortao.mMaxScreenRadius = glm::clamp( cortao.mMaxScreenRadius, CortaoSettings::kMinScreenRadius, CortaoSettings::kMaxScreenRadius );
        cortao.mMipBias = glm::clamp( cortao.mMipBias, CortaoSettings::kMinMipBias, CortaoSettings::kMaxMipBias );
        cortao.mMaxSlopeCompensation = glm::clamp( cortao.mMaxSlopeCompensation, CortaoSettings::kMinSlopeCompensation, CortaoSettings::kMaxSlopeCompensation );
        cortao.mBackfaceThreshold = glm::clamp( cortao.mBackfaceThreshold, CortaoSettings::kMinBackfaceThreshold, CortaoSettings::kMaxBackfaceThreshold );
        cortao.mBackfaceBoost = glm::clamp( cortao.mBackfaceBoost, 0.0f, CortaoSettings::kMaxBackfaceBoost );
        cortao.mFilterDepthSensitivity = glm::clamp( cortao.mFilterDepthSensitivity, CortaoSettings::kMinFilterDepthSensitivity, CortaoSettings::kMaxFilterDepthSensitivity );
        cortao.mFilterNormalSensitivity = glm::clamp( cortao.mFilterNormalSensitivity, CortaoSettings::kMinFilterNormalSensitivity, CortaoSettings::kMaxFilterNormalSensitivity );

        auto &gtao{ settings.mGtao };
        gtao.mSlices = glm::clamp( gtao.mSlices, 1u, GtaoSettings::kMaxSlices );
        gtao.mStepsPerSlice = glm::clamp( gtao.mStepsPerSlice, 1u, GtaoSettings::kMaxStepsPerSlice );
        gtao.mDenoisePasses = glm::min( gtao.mDenoisePasses, GtaoSettings::kMaxDenoisePasses );
        gtao.mRadius = glm::clamp( gtao.mRadius, 0.01f, 20.0f );
        gtao.mIntensity = glm::clamp( gtao.mIntensity, 0.0f, kMaxAmbientOcclusionIntensity );
        gtao.mRadiusMultiplier = glm::clamp( gtao.mRadiusMultiplier, 0.5f, 3.0f );
        gtao.mFalloffRange = glm::clamp( gtao.mFalloffRange, 0.05f, 1.0f );
        gtao.mSampleDistributionPower = glm::clamp( gtao.mSampleDistributionPower, 1.0f, 3.0f );
        gtao.mThinOccluderCompensation = glm::clamp( gtao.mThinOccluderCompensation, 0.0f, 1.0f );
        gtao.mFinalValuePower = glm::clamp( gtao.mFinalValuePower, 0.5f, 4.0f );
        gtao.mDepthMipOffset = glm::clamp( gtao.mDepthMipOffset, 0.0f, 6.0f );
        gtao.mDenoiseStrength = glm::clamp( gtao.mDenoiseStrength, 0.0f, 1.0f );
    }

    auto GetRayTracingSetup( const SceneRenderSettings &settings ) -> RayTracingSetup {
        return RayTracingSetup{ settings.mRayTracing, settings.mQuality.mRayTracedShadows, settings.mQuality.mIndirectQuality };
    }

    auto GetDlaaSupport( rhi::IGpuDevice &device ) -> rhi::DenoiserSupport {
        return device.GetDenoiserInputSizes( rhi::DenoiserDescription{ .mType = rhi::ImageDenoiserType::eDlssAntiAliasing } ).mSupport;
    }

    auto GetShadingPath( const SceneRenderSettings &settings ) -> ShadingPath {
        return settings.mQuality.GetSceneMultisampling() == rhi::Multisampling::eMsaaX1 ? settings.mShadingPath : ShadingPath::eForward;
    }

    auto SceneRenderSettings::Sanitize() -> void {
        mQuality.Sanitize();

        if ( mTemporalAntiAliasing.mQuality >= TemporalQuality::eCount ) {
            mTemporalAntiAliasing.mQuality = TemporalQuality::eHigh;
        }

        mTemporalAntiAliasing.mSharpness = glm::clamp( mTemporalAntiAliasing.mSharpness, 0.0f, 1.0f );
        mMotionBlur.mShutterAngle = glm::clamp( mMotionBlur.mShutterAngle, 0.0f, kFullShutterAngle );

        if ( static_cast<unsigned>( mFogQuality ) > static_cast<unsigned>( FogQuality::eEpic ) ) {
            mFogQuality = FogQuality::eMedium;
        }

        if ( mShadowMethod >= ShadowMethod::eCount ) {
            mShadowMethod = ShadowMethod::eConventional;
        }

        mRayTracing.Sanitize();
        mDenoiser.Sanitize();

        mInfiniteGrid.mCellSize = glm::clamp( mInfiniteGrid.mCellSize, 0.01f, 10000.0f );
        mInfiniteGrid.mOpacity = glm::clamp( mInfiniteGrid.mOpacity, 0.0f, 1.0f );
        mInfiniteGrid.mLineWidth = glm::clamp( mInfiniteGrid.mLineWidth, 0.5f, 4.0f );
        mInfiniteGrid.mAxisWidth = glm::clamp( mInfiniteGrid.mAxisWidth, 0.5f, 8.0f );

        mClouds.mFieldResolution = mClouds.mFieldResolution <= 64 ? 64 : mClouds.mFieldResolution <= 128 ? 128
                                                                                                         : 256;
        mClouds.mMaxSteps = glm::clamp( mClouds.mMaxSteps, 32u, 512u );
        mClouds.mSunSteps = glm::clamp( mClouds.mSunSteps, 4u, 64u );
        mClouds.mStepLength = glm::clamp( mClouds.mStepLength, 0.5f, 128.0f );
        mClouds.mMaxDistance = glm::clamp( mClouds.mMaxDistance, 100.0f, 200000.0f );
        mClouds.mHistoryWeight = glm::clamp( mClouds.mHistoryWeight, 0.0f, 0.98f );
        mClouds.mDetailStrength = glm::clamp( mClouds.mDetailStrength, 0.0f, 2.0f );
        mClouds.mMultipleScattering = glm::clamp( mClouds.mMultipleScattering, 0.0f, 0.9f );
        mClouds.mAmbientIntensity = glm::clamp( mClouds.mAmbientIntensity, 0.0f, 4.0f );
        mClouds.mEdgeDarkening = glm::clamp( mClouds.mEdgeDarkening, 0.0f, 1.0f );
        mClouds.mInnerGlow = glm::clamp( mClouds.mInnerGlow, 0.0f, 1.0f );
        mClouds.mLayerDistance = glm::clamp( mClouds.mLayerDistance, 50.0f, 5000.0f );
        mClouds.mEdgeSharpness = glm::clamp( mClouds.mEdgeSharpness, 0.0f, 1.0f );
        mClouds.mBaseFlatness = glm::clamp( mClouds.mBaseFlatness, 0.0f, 1.0f );
        mClouds.mBaseDarkness = glm::clamp( mClouds.mBaseDarkness, 0.0f, 1.0f );
        mClouds.mDetailMipBias = glm::clamp( mClouds.mDetailMipBias, -2.0f, 2.0f );
        mClouds.mAnimatedJitterDistance = glm::clamp( mClouds.mAnimatedJitterDistance, 0.0f, 2000.0f );

        auto &reflections{ mScreenSpaceReflections };
        reflections.mMaxSteps = glm::clamp( reflections.mMaxSteps, 16u, 256u );
        reflections.mSpatialSamples = glm::clamp( reflections.mSpatialSamples, 1u, 16u );
        reflections.mMaxDistance = glm::clamp( reflections.mMaxDistance, 0.1f, 1000.0f );
        reflections.mThickness = glm::clamp( reflections.mThickness, 0.005f, 5.0f );
        reflections.mMaxRoughness = glm::clamp( reflections.mMaxRoughness, 0.05f, 1.0f );
        reflections.mHistoryWeight = glm::clamp( reflections.mHistoryWeight, 0.0f, 0.98f );
        reflections.mSamplingBias = glm::clamp( reflections.mSamplingBias, 0.0f, 0.9f );
        reflections.mIntensity = glm::clamp( reflections.mIntensity, 0.0f, 1.0f );

        SanitizeAmbientOcclusion( mAmbientOcclusion );

        mShadowDistance = glm::clamp( mShadowDistance, kMinimumShadowDistance, kMaximumShadowDistance );
        mContactShadowLength = glm::clamp( mContactShadowLength, 0.0f, kMaximumContactShadow );
        mClusterMemoryShare = glm::clamp( mClusterMemoryShare, kSmallestClusterMemoryShare, kLargestClusterMemoryShare );
        mChromaticAberration = mChromaticAberration.Clamped();
        mSelectionOutlineFade = glm::clamp( mSelectionOutlineFade, 0.0f, 1.0f );
        mSelectionOutlineWidth = glm::clamp( mSelectionOutlineWidth, kMinOutlineWidth, kMaxOutlineWidth );

        for ( int axis{}; axis < 4; ++axis ) {
            mSelectionOutlineColor[axis] = glm::clamp( mSelectionOutlineColor[axis], 0.0f, 1.0f );
        }

        if ( mView.mArmatureDebugMode > ArmatureDebugMode::eArmatureOnly ) {
            mView.mArmatureDebugMode = ArmatureDebugMode::eDisabled;
        }
    }

}// namespace mikoto::graphics
