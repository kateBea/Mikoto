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

#include <filesystem>
#include <fstream>
#include <tuple>

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>
#include <glm/gtx/compatibility.hpp>

#include <yaml-cpp/yaml.h>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Platform.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Filesystem/CacheDirectories.hh>
#include <Filesystem/File.hh>
#include <Filesystem/FileService.hh>

#include <Project/Project.hh>

#include <Scene/SceneCamera.hh>
#include <Scene/Component.hh>

namespace mikoto::project {
    auto Project::SetCompressionEnabled( bool enabled ) -> void {
        if ( enabled ) {
            MKT_THROW_RUNTIME_ERROR( "Project serialization does not support compression." );
        }
    }

    auto Project::IsCompressionEnabled() const -> bool {
        return false;
    }



    using namespace mikoto::filesystem;

    // Its exposure, lens effects and background aren't here: they follow the scene's main camera.
    MKT_NODISCARD static auto SerializeCameraSettings( const scene::SceneCamera &camera ) -> YAML::Node {
        YAML::Node node;
        node["NavigationMode"] = camera.GetNavigationMode() == scene::CameraNavigationMode::eOrbit ? "Orbit" : "Fly";
        node["OrbitDistance"] = camera.GetOrbitDistance();

        for ( int axis{}; axis < 3; ++axis ) {
            node["Position"].push_back( camera.GetPosition()[axis] );
            node["Direction"].push_back( camera.GetTargetForward()[axis] );
        }

        node["Position"].SetStyle( YAML::EmitterStyle::Flow );
        node["Direction"].SetStyle( YAML::EmitterStyle::Flow );
        node["Projection"] = camera.IsOrthographic() ? "Orthographic" : "Perspective";
        node["FieldOfView"] = camera.GetFOV();
        node["OrthographicHeight"] = camera.GetOrthographicHeight();
        node["NearPlane"] = camera.GetNearPlane();
        node["FarPlane"] = camera.GetFarPlane();
        node["MovementSpeed"] = camera.GetMovementSpeed();
        node["RotationSpeed"] = camera.GetRotationSpeed();
        node["SmoothTime"] = camera.GetSmoothTime();
        node["AllowPitch"] = camera.WantsXAxisRotation();
        node["AllowYaw"] = camera.WantsYAxisRotation();
        node["FilmGrain"] = material::SerializeFilmGrain( camera.GetFilmGrainSettings() );
        return node;
    }

    MKT_NODISCARD static auto CaptureCameraSettings( const scene::Camera *camera ) -> eastl::string {
        if ( const auto *sceneCamera{ dynamic_cast<const scene::SceneCamera *>( camera ) } ) {
            return YAML::Dump( SerializeCameraSettings( *sceneCamera ) ).c_str();
        }

        return {};
    }

    static auto DeserializeCameraSettings( scene::SceneCamera &camera, const YAML::Node &node ) -> void {
        camera.ResetSettings();
        camera.ResetView();
        camera.SetFilmGrainSettings( {} );
        // Older projects have no camera mapping. The viewport and input window stay live.
        if ( !node || !node.IsMap() ) {
            return;
        }

        const auto scalar{ [&]( core::cstr key, core::f32 fallback, core::f32 minimum, core::f32 maximum ) {
            const auto value{ node[key].as<core::f32>( fallback ) };
            return glm::clamp( value, minimum, maximum );
        } };
        const auto vector{ [&]( core::cstr key, const core::float3 &fallback ) -> core::float3 {
            const auto value{ node[key] };

            if ( !value || !value.IsSequence() || value.size() != 3 ) {
                return fallback;
            }

            core::float3 result{};

            for ( int axis{}; axis < 3; ++axis ) {
                result[axis] = value[axis].as<core::f32>( fallback[axis] );
            }

            return result;
        } };
        camera.SetFilmGrainSettings( material::DeserializeFilmGrain( node["FilmGrain"] ) );
        camera.SetNavigationMode( node["NavigationMode"].as<std::string>( "Fly" ) == "Orbit" ? scene::CameraNavigationMode::eOrbit : scene::CameraNavigationMode::eFly );
        camera.SetProjectionType( node["Projection"].as<std::string>( "Perspective" ) == "Orthographic" ? scene::ProjectionType::eOrthographic : scene::ProjectionType::ePerspective );
        camera.SetFieldOfView( scalar( "FieldOfView", camera.GetFOV(), 1.0f, 170.0f ) );
        camera.SetOrthographicHeight( scalar( "OrthographicHeight", camera.GetOrthographicHeight(), 0.01f, 1000000.0f ) );
        const auto nearPlane{ scalar( "NearPlane", camera.GetNearPlane(), 0.001f, 100000.0f ) };
        camera.SetClipPlanes( nearPlane, scalar( "FarPlane", camera.GetFarPlane(), nearPlane + 0.01f, 1000000.0f ) );
        camera.SetMovementSpeed( scalar( "MovementSpeed", camera.GetMovementSpeed(), 0.01f, 5000.0f ) );
        camera.SetRotationSpeed( scalar( "RotationSpeed", camera.GetRotationSpeed(), 0.1f, 500.0f ) );
        camera.SetSmoothTime( scalar( "SmoothTime", camera.GetSmoothTime(), 0.0f, 2.0f ) );
        camera.WantRotation( node["AllowPitch"].as<bool>( camera.WantsXAxisRotation() ), node["AllowYaw"].as<bool>( camera.WantsYAxisRotation() ) );
        const auto position{ glm::clamp( vector( "Position", camera.GetPosition() ), core::float3{ -1000000.0f }, core::float3{ 1000000.0f } ) };
        auto direction{ vector( "Direction", camera.GetTargetForward() ) };
        const float lengthSquared{ glm::dot( direction, direction ) };

        if ( lengthSquared < 0.000001f ) {
            direction = camera.GetTargetForward();
        }

        camera.SetViewPose( position, direction );
        camera.SetOrbitDistance( scalar( "OrbitDistance", camera.GetOrbitDistance(), 0.01f, 1000000.0f ) );
    }

    static auto WriteGtao( YAML::Emitter &out, const renderer::GtaoSettings &gtao ) -> void {
        out << YAML::Key << "GTAO" << YAML::Value << YAML::BeginMap;
        out << YAML::Key << "Slices" << YAML::Value << gtao.mSlices;
        out << YAML::Key << "StepsPerSlice" << YAML::Value << gtao.mStepsPerSlice;
        out << YAML::Key << "DenoisePasses" << YAML::Value << gtao.mDenoisePasses;
        out << YAML::Key << "Radius" << YAML::Value << gtao.mRadius;
        out << YAML::Key << "Intensity" << YAML::Value << gtao.mIntensity;
        out << YAML::Key << "RadiusMultiplier" << YAML::Value << gtao.mRadiusMultiplier;
        out << YAML::Key << "FalloffRange" << YAML::Value << gtao.mFalloffRange;
        out << YAML::Key << "SampleDistributionPower" << YAML::Value << gtao.mSampleDistributionPower;
        out << YAML::Key << "ThinOccluderCompensation" << YAML::Value << gtao.mThinOccluderCompensation;
        out << YAML::Key << "FinalValuePower" << YAML::Value << gtao.mFinalValuePower;
        out << YAML::Key << "DepthMipOffset" << YAML::Value << gtao.mDepthMipOffset;
        out << YAML::Key << "DenoiseStrength" << YAML::Value << gtao.mDenoiseStrength;
        out << YAML::EndMap;
    }

    static auto ReadGtao( const YAML::Node &gtao, renderer::GtaoSettings &settings ) -> void {
        if ( !gtao || !gtao.IsMap() ) {
            return;
        }

        settings.mSlices = gtao["Slices"].as<unsigned>( settings.mSlices );
        settings.mStepsPerSlice = gtao["StepsPerSlice"].as<unsigned>( settings.mStepsPerSlice );
        settings.mDenoisePasses = gtao["DenoisePasses"].as<unsigned>( settings.mDenoisePasses );
        settings.mRadius = gtao["Radius"].as<float>( settings.mRadius );
        settings.mIntensity = gtao["Intensity"].as<float>( settings.mIntensity );
        settings.mRadiusMultiplier = gtao["RadiusMultiplier"].as<float>( settings.mRadiusMultiplier );
        settings.mFalloffRange = gtao["FalloffRange"].as<float>( settings.mFalloffRange );
        settings.mSampleDistributionPower = gtao["SampleDistributionPower"].as<float>( settings.mSampleDistributionPower );
        settings.mThinOccluderCompensation = gtao["ThinOccluderCompensation"].as<float>( settings.mThinOccluderCompensation );
        settings.mFinalValuePower = gtao["FinalValuePower"].as<float>( settings.mFinalValuePower );
        settings.mDepthMipOffset = gtao["DepthMipOffset"].as<float>( settings.mDepthMipOffset );
        settings.mDenoiseStrength = gtao["DenoiseStrength"].as<float>( settings.mDenoiseStrength );
    }

    static auto WriteAmbientOcclusion( YAML::Emitter &out, const renderer::AmbientOcclusionSettings &settings ) -> void {
        const auto &ssao{ settings.mSsao };
        const auto &cortao{ settings.mCortao };

        out << YAML::Key << "AmbientOcclusion" << YAML::Value << YAML::BeginMap;
        out << YAML::Key << "Method" << YAML::Value << core::as<unsigned>( settings.mMethod );
        out << YAML::Key << "SSAO" << YAML::Value << YAML::BeginMap;
        out << YAML::Key << "Intensity" << YAML::Value << ssao.mIntensity;
        out << YAML::Key << "Samples" << YAML::Value << ssao.mSamples;
        out << YAML::Key << "Radius" << YAML::Value << ssao.mRadius;
        out << YAML::Key << "Bias" << YAML::Value << ssao.mBias;
        out << YAML::Key << "BlurRadius" << YAML::Value << ssao.mBlurRadius;
        out << YAML::Key << "BlurDepthSigma" << YAML::Value << ssao.mBlurDepthSigma;
        out << YAML::EndMap;
        out << YAML::Key << "CORTAO" << YAML::Value << YAML::BeginMap;
        out << YAML::Key << "Intensity" << YAML::Value << cortao.mIntensity;
        out << YAML::Key << "MaxScreenRadius" << YAML::Value << cortao.mMaxScreenRadius;
        out << YAML::Key << "MipBias" << YAML::Value << cortao.mMipBias;
        out << YAML::Key << "MaxSlopeCompensation" << YAML::Value << cortao.mMaxSlopeCompensation;
        out << YAML::Key << "BackfaceThreshold" << YAML::Value << cortao.mBackfaceThreshold;
        out << YAML::Key << "BackfaceBoost" << YAML::Value << cortao.mBackfaceBoost;
        out << YAML::Key << "FilterDepthSensitivity" << YAML::Value << cortao.mFilterDepthSensitivity;
        out << YAML::Key << "FilterNormalSensitivity" << YAML::Value << cortao.mFilterNormalSensitivity;
        out << YAML::EndMap;
        WriteGtao( out, settings.mGtao );
        out << YAML::EndMap;
    }

    // Projects saved before the method choice stored an SSAO toggle with its intensity and a
    // GTAO toggle, which took precedence, inside the GTAO map.
    static auto ReadAmbientOcclusion( const YAML::Node &node, renderer::AmbientOcclusionSettings &settings ) -> void {
        using renderer::AmbientOcclusionMethod;

        if ( const auto occlusion{ node["AmbientOcclusion"] }; occlusion && occlusion.IsMap() ) {
            settings.mMethod = static_cast<AmbientOcclusionMethod>( occlusion["Method"].as<unsigned>( core::as<unsigned>( settings.mMethod ) ) );

            if ( const auto ssao{ occlusion["SSAO"] }; ssao && ssao.IsMap() ) {
                auto &values{ settings.mSsao };
                values.mIntensity = ssao["Intensity"].as<float>( values.mIntensity );
                values.mSamples = ssao["Samples"].as<unsigned>( values.mSamples );
                values.mRadius = ssao["Radius"].as<float>( values.mRadius );
                values.mBias = ssao["Bias"].as<float>( values.mBias );
                values.mBlurRadius = ssao["BlurRadius"].as<unsigned>( values.mBlurRadius );
                values.mBlurDepthSigma = ssao["BlurDepthSigma"].as<float>( values.mBlurDepthSigma );
            }

            if ( const auto cortao{ occlusion["CORTAO"] }; cortao && cortao.IsMap() ) {
                auto &values{ settings.mCortao };
                values.mIntensity = cortao["Intensity"].as<float>( values.mIntensity );
                values.mMaxScreenRadius = cortao["MaxScreenRadius"].as<float>( values.mMaxScreenRadius );
                values.mMipBias = cortao["MipBias"].as<float>( values.mMipBias );
                values.mMaxSlopeCompensation = cortao["MaxSlopeCompensation"].as<float>( values.mMaxSlopeCompensation );
                values.mBackfaceThreshold = cortao["BackfaceThreshold"].as<float>( values.mBackfaceThreshold );
                values.mBackfaceBoost = cortao["BackfaceBoost"].as<float>( values.mBackfaceBoost );
                values.mFilterDepthSensitivity = cortao["FilterDepthSensitivity"].as<float>( values.mFilterDepthSensitivity );
                values.mFilterNormalSensitivity = cortao["FilterNormalSensitivity"].as<float>( values.mFilterNormalSensitivity );
            }

            ReadGtao( occlusion["GTAO"], settings.mGtao );
            return;
        }

        const auto legacyGtao{ node["GTAO"] };
        ReadGtao( legacyGtao, settings.mGtao );
        settings.mSsao.mIntensity = node["SsaoIntensity"].as<float>( settings.mSsao.mIntensity );

        if ( legacyGtao && legacyGtao.IsMap() && legacyGtao["Enabled"].as<bool>( false ) ) {
            settings.mMethod = AmbientOcclusionMethod::eGtao;
        }
        else if ( node["SsaoEnabled"] ) {
            settings.mMethod = node["SsaoEnabled"].as<bool>( true ) ? AmbientOcclusionMethod::eSsao : AmbientOcclusionMethod::eNone;
        }
    }

    static auto WriteRendererSettings( YAML::Emitter &out, renderer::SceneRenderSettings settings ) -> void {
        settings.Sanitize();
        out << YAML::Key << "Renderer" << YAML::Value << YAML::BeginMap;
        out << YAML::Key << "Version" << YAML::Value << 1;
        out << YAML::Key << "Resolution" << YAML::Value << static_cast<unsigned>( settings.mResolution );
        out << YAML::Key << "ShadingPath" << YAML::Value << static_cast<unsigned>( settings.mShadingPath );
        out << YAML::Key << "AntiAliasing" << YAML::Value << static_cast<unsigned>( settings.mAntiAliasing );
        out << YAML::Key << "TemporalQuality" << YAML::Value << static_cast<unsigned>( settings.mTemporalAntiAliasing.mQuality );
        out << YAML::Key << "TemporalSharpness" << YAML::Value << settings.mTemporalAntiAliasing.mSharpness;
        out << YAML::Key << "MotionBlur" << YAML::Value << settings.mMotionBlur.mEnabled;
        out << YAML::Key << "MotionBlurShutter" << YAML::Value << settings.mMotionBlur.mShutterAngle;
        out << YAML::Key << "GlintsSoftened" << YAML::Value << settings.mGlintsSoftened;
        out << YAML::Key << "SharedLight" << YAML::Value << settings.mSharedLightEnabled;
        out << YAML::Key << "Outlines" << YAML::Value << settings.mOutlinesEnabled;
        out << YAML::Key << "Samples" << YAML::Value << ( 1u << static_cast<unsigned>( settings.mMultisampling ) );
        out << YAML::Key << "ShadowQuality" << YAML::Value << static_cast<unsigned>( settings.mShadowQuality );
        out << YAML::Key << "ShadowMethod" << YAML::Value << static_cast<unsigned>( settings.mShadowMethod );
        out << YAML::Key << "ShadowDistance" << YAML::Value << settings.mShadowDistance;
        out << YAML::Key << "ContactShadows" << YAML::Value << settings.mContactShadowsEnabled;
        out << YAML::Key << "ContactShadowLength" << YAML::Value << settings.mContactShadowLength;
        out << YAML::Key << "LodError" << YAML::Value << settings.mLodError;
        out << YAML::Key << "VirtualGeometry" << YAML::Value << settings.mVirtualGeometryEnabled;
        out << YAML::Key << "PlantClusters" << YAML::Value << settings.mPlantClustersEnabled;
        out << YAML::Key << "ComputeClusters" << YAML::Value << settings.mComputeClustersEnabled;
        out << YAML::Key << "ClusterMemoryShare" << YAML::Value << settings.mClusterMemoryShare;
        out << YAML::Key << "CascadedShadows" << YAML::Value << settings.mCascadedShadowsEnabled;
        // Persist tracing modes beside the sampling budgets they control.
        out << YAML::Key << "PathTracing" << YAML::Value << settings.mRayTracing.mPathTracingEnabled;
        out << YAML::Key << "RayTracedShadows" << YAML::Value << settings.mRayTracing.mShadowsEnabled;
        out << YAML::Key << "RayTracedReflections" << YAML::Value << settings.mRayTracing.mReflectionsEnabled;
        out << YAML::Key << "IndirectLighting" << YAML::Value << static_cast<core::u32>( settings.mRayTracing.mIndirectLighting );
        out << YAML::Key << "IndirectQuality" << YAML::Value << static_cast<core::u32>( settings.mRayTracing.mIndirectQuality );
        out << YAML::Key << "RayTracedAmbientOcclusion" << YAML::Value << settings.mRayTracing.mAmbientOcclusionEnabled;
        out << YAML::Key << "AoCosineSampling" << YAML::Value << settings.mRayTracing.mUseCosineWeightedAoSampling;
        out << YAML::Key << "AoSamplesPerFrame" << YAML::Value << settings.mRayTracing.mAoSamplesPerFrame;
        out << YAML::Key << "AoMaxDistance" << YAML::Value << settings.mRayTracing.mAoMaxDistance;
        out << YAML::Key << "ShadowSamplesPerFrame" << YAML::Value << settings.mRayTracing.mShadowSamplesPerFrame;
        out << YAML::Key << "SampledLamps" << YAML::Value << settings.mRayTracing.mSampledLampsEnabled;
        out << YAML::Key << "ReflectionMaxBounces" << YAML::Value << settings.mRayTracing.mReflectionMaxBounces;
        out << YAML::Key << "RayGiSamplesPerFrame" << YAML::Value << settings.mRayTracing.mRayGiSamplesPerFrame;
        out << YAML::Key << "RayGiMaxBounces" << YAML::Value << settings.mRayTracing.mRayGiMaxBounces;
        out << YAML::Key << "PathSamplesPerFrame" << YAML::Value << settings.mRayTracing.mPathSamplesPerFrame;
        out << YAML::Key << "PathSampleBudget" << YAML::Value << static_cast<unsigned>( settings.mRayTracing.mPathSampleBudget );
        out << YAML::Key << "PathDensity" << YAML::Value << static_cast<core::u32>( settings.mRayTracing.mPathDensity );
        out << YAML::Key << "PathMaxBounces" << YAML::Value << settings.mRayTracing.mPathMaxBounces;
        out << YAML::Key << "PathMaxSamples" << YAML::Value << settings.mRayTracing.mPathMaxSamples;
        out << YAML::Key << "SpectralRendering" << YAML::Value << settings.mRayTracing.mSpectralRenderingEnabled;
        out << YAML::Key << "ShaderSpecialization" << YAML::Value << settings.mRayTracing.mShaderSpecializationEnabled;
        out << YAML::Key << "RayQueryCompute" << YAML::Value << settings.mRayTracing.mRayQueryComputeEnabled;
        out << YAML::Key << "RayClusters" << YAML::Value << settings.mRayTracing.mClustersEnabled;
        out << YAML::Key << "RayPartitions" << YAML::Value << settings.mRayTracing.mPartitionsEnabled;
        out << YAML::Key << "RayHairTubes" << YAML::Value << settings.mRayTracing.mHairTubesEnabled;
        out << YAML::Key << "FireflyClamp" << YAML::Value << static_cast<core::u32>( settings.mRayTracing.mFireflyClamp );
        out << YAML::Key << "FireflyClampNits" << YAML::Value << settings.mRayTracing.mFireflyClampNits;
        out << YAML::Key << "Caustics" << YAML::Value << settings.mRayTracing.mCausticsEnabled;
        out << YAML::Key << "AdaptiveSampling" << YAML::Value << settings.mRayTracing.mAdaptiveSamplingEnabled;
        out << YAML::Key << "AdaptiveSamplingThreshold" << YAML::Value << settings.mRayTracing.mAdaptiveSamplingThreshold;
        out << YAML::Key << "ShadowCatcher" << YAML::Value << settings.mRayTracing.mShadowCatcherEnabled;
        out << YAML::Key << "ShadowCatcherHeight" << YAML::Value << settings.mRayTracing.mShadowCatcherHeight;
        out << YAML::Key << "RestirDI" << YAML::Value << settings.mRayTracing.mRestirDirectEnabled;
        out << YAML::Key << "RestirIndirect" << YAML::Value << static_cast<core::u32>( settings.mRayTracing.mRestirIndirectMode );
        out << YAML::Key << "RadianceCache" << YAML::Value << settings.mRayTracing.mRadianceCacheEnabled;
        out << YAML::Key << "PathGuiding" << YAML::Value << settings.mRayTracing.mPathGuidingEnabled;
        out << YAML::Key << "DisplayEncoding" << YAML::Value << static_cast<core::u32>( settings.mDisplay.mEncoding );
        out << YAML::Key << "PaperWhite" << YAML::Value << settings.mDisplay.mPaperWhite;
        out << YAML::Key << "PeakBrightness" << YAML::Value << settings.mDisplay.mPeak;

        out << YAML::Key << "Denoiser" << YAML::Value << YAML::BeginMap;
        out << YAML::Key << "Enabled" << YAML::Value << settings.mDenoiser.mEnabled;
        out << YAML::Key << "Type" << YAML::Value << static_cast<unsigned>( settings.mDenoiser.mType );
        out << YAML::Key << "Backend" << YAML::Value << static_cast<unsigned>( settings.mDenoiser.mBackend );
        out << YAML::Key << "OidnQuality" << YAML::Value << static_cast<unsigned>( settings.mDenoiser.mOidnQuality );
        out << YAML::Key << "DlssInputResolution" << YAML::Value << static_cast<unsigned>( settings.mDenoiser.mDlssInputResolution );
        out << YAML::Key << "DlssPreset" << YAML::Value << static_cast<unsigned>( settings.mDenoiser.mDlssPreset );
        out << YAML::Key << "ClearSurfaces" << YAML::Value << settings.mDenoiser.mFollowsClearSurfaces;
        out << YAML::Key << "HandOffSamples" << YAML::Value << settings.mDenoiser.mHandOffSamples;
        out << YAML::Key << "HistoryFrames" << YAML::Value << settings.mDenoiser.mHistoryFrames;
        out << YAML::Key << "FastHistoryFrames" << YAML::Value << settings.mDenoiser.mFastHistoryFrames;
        out << YAML::Key << "AtrousIterations" << YAML::Value << settings.mDenoiser.mAtrousIterations;
        out << YAML::Key << "DisocclusionThreshold" << YAML::Value << settings.mDenoiser.mDisocclusionThreshold;
        out << YAML::Key << "AdaptiveSampling" << YAML::Value << settings.mDenoiser.mAdaptiveSampling;
        out << YAML::Key << "ResponsiveHistory" << YAML::Value << settings.mDenoiser.mResponsiveHistory;
        out << YAML::Key << "AntiFirefly" << YAML::Value << settings.mDenoiser.mAntiFirefly;
        out << YAML::EndMap;

        out << YAML::Key << "ScreenSpaceReflections" << YAML::Value << YAML::BeginMap;
        out << YAML::Key << "Enabled" << YAML::Value << settings.mScreenSpaceReflections.mEnabled;
        out << YAML::Key << "HalfResolution" << YAML::Value << settings.mScreenSpaceReflections.mHalfResolution;
        out << YAML::Key << "MaxSteps" << YAML::Value << settings.mScreenSpaceReflections.mMaxSteps;
        out << YAML::Key << "SpatialSamples" << YAML::Value << settings.mScreenSpaceReflections.mSpatialSamples;
        out << YAML::Key << "MaxDistance" << YAML::Value << settings.mScreenSpaceReflections.mMaxDistance;
        out << YAML::Key << "Thickness" << YAML::Value << settings.mScreenSpaceReflections.mThickness;
        out << YAML::Key << "MaxRoughness" << YAML::Value << settings.mScreenSpaceReflections.mMaxRoughness;
        out << YAML::Key << "HistoryWeight" << YAML::Value << settings.mScreenSpaceReflections.mHistoryWeight;
        out << YAML::Key << "SamplingBias" << YAML::Value << settings.mScreenSpaceReflections.mSamplingBias;
        out << YAML::Key << "Intensity" << YAML::Value << settings.mScreenSpaceReflections.mIntensity;
        out << YAML::EndMap;

        // Debug views are a diagnostic of one session, not a project setting.
        out << YAML::Key << "Transparency" << YAML::Value << YAML::BeginMap;
        out << YAML::Key << "Method" << YAML::Value << static_cast<unsigned>( settings.mTransparency.mMethod );
        out << YAML::Key << "CellSize" << YAML::Value << settings.mTransparency.mCellSize;
        out << YAML::Key << "Slices" << YAML::Value << settings.mTransparency.mSlices;
        out << YAML::Key << "MaxDistance" << YAML::Value << settings.mTransparency.mMaxDistance;
        out << YAML::Key << "Colored" << YAML::Value << settings.mTransparency.mColored;
        out << YAML::EndMap;

        out << YAML::Key << "InfiniteGrid" << YAML::Value << YAML::BeginMap;
        out << YAML::Key << "CellSize" << YAML::Value << settings.mInfiniteGrid.mCellSize;
        out << YAML::Key << "Opacity" << YAML::Value << settings.mInfiniteGrid.mOpacity;
        out << YAML::Key << "LineWidth" << YAML::Value << settings.mInfiniteGrid.mLineWidth;
        out << YAML::Key << "AxisWidth" << YAML::Value << settings.mInfiniteGrid.mAxisWidth;
        out << YAML::Key << "ShowXAxis" << YAML::Value << settings.mInfiniteGrid.mShowXAxis;
        out << YAML::Key << "ShowYAxis" << YAML::Value << settings.mInfiniteGrid.mShowYAxis;
        out << YAML::Key << "ShowZAxis" << YAML::Value << settings.mInfiniteGrid.mShowZAxis;
        out << YAML::EndMap;

        out << YAML::Key << "Clouds" << YAML::Value << YAML::BeginMap;
        out << YAML::Key << "Enabled" << YAML::Value << settings.mClouds.mEnabled;
        out << YAML::Key << "TraceResolution" << YAML::Value << core::as<unsigned>( settings.mClouds.mTraceResolution );
        out << YAML::Key << "LayerDistance" << YAML::Value << settings.mClouds.mLayerDistance;
        out << YAML::Key << "CastSurfaceShadows" << YAML::Value << settings.mClouds.mCastSurfaceShadows;
        out << YAML::Key << "FieldResolution" << YAML::Value << settings.mClouds.mFieldResolution;
        out << YAML::Key << "MaxSteps" << YAML::Value << settings.mClouds.mMaxSteps;
        out << YAML::Key << "SunSteps" << YAML::Value << settings.mClouds.mSunSteps;
        out << YAML::Key << "StepLength" << YAML::Value << settings.mClouds.mStepLength;
        out << YAML::Key << "MaxDistance" << YAML::Value << settings.mClouds.mMaxDistance;
        out << YAML::Key << "DetailStrength" << YAML::Value << settings.mClouds.mDetailStrength;
        out << YAML::Key << "DistanceFieldEnabled" << YAML::Value << settings.mClouds.mDistanceFieldEnabled;
        out << YAML::Key << "EdgeDarkening" << YAML::Value << settings.mClouds.mEdgeDarkening;
        out << YAML::Key << "InnerGlow" << YAML::Value << settings.mClouds.mInnerGlow;
        out << YAML::Key << "EdgeSharpness" << YAML::Value << settings.mClouds.mEdgeSharpness;
        out << YAML::Key << "BaseFlatness" << YAML::Value << settings.mClouds.mBaseFlatness;
        out << YAML::Key << "BaseDarkness" << YAML::Value << settings.mClouds.mBaseDarkness;
        out << YAML::Key << "DetailMipBias" << YAML::Value << settings.mClouds.mDetailMipBias;
        out << YAML::Key << "AnimatedJitterDistance" << YAML::Value << settings.mClouds.mAnimatedJitterDistance;
        out << YAML::Key << "MultipleScattering" << YAML::Value << settings.mClouds.mMultipleScattering;
        out << YAML::Key << "AmbientIntensity" << YAML::Value << settings.mClouds.mAmbientIntensity;
        out << YAML::Key << "HistoryWeight" << YAML::Value << settings.mClouds.mHistoryWeight;
        out << YAML::Key << "DebugView" << YAML::Value << core::as<unsigned>( settings.mClouds.mDebugView );
        out << YAML::Key << "PhaseModel" << YAML::Value << core::as<unsigned>( settings.mClouds.mPhaseModel );
        out << YAML::Key << "AmbientModel" << YAML::Value << core::as<unsigned>( settings.mClouds.mAmbientModel );
        out << YAML::Key << "AerialModel" << YAML::Value << core::as<unsigned>( settings.mClouds.mAerialModel );
        out << YAML::Key << "JitterModel" << YAML::Value << core::as<unsigned>( settings.mClouds.mJitterModel );
        out << YAML::Key << "NearDetailFootprint" << YAML::Value << settings.mClouds.mNearDetailFootprint;
        out << YAML::Key << "SplitDistance" << YAML::Value << settings.mClouds.mSplitDistance;
        out << YAML::Key << "ShadowMapResolution" << YAML::Value << settings.mClouds.mShadowMapResolution;
        out << YAML::Key << "ShadowMapRange" << YAML::Value << settings.mClouds.mShadowMapRange;
        out << YAML::EndMap;

        // Persist display effects independently of the lighting technique.
        WriteAmbientOcclusion( out, settings.mAmbientOcclusion );
        out << YAML::Key << "FogQuality" << YAML::Value << static_cast<unsigned>( settings.mFogQuality );
        out << YAML::Key << "DepthOfFieldQuality" << YAML::Value << static_cast<unsigned>( settings.mDepthOfFieldQuality );
        out << YAML::Key << "BloomEnabled" << YAML::Value << settings.mBloom.mEnabled;
        out << YAML::Key << "BloomMethod" << YAML::Value << core::as<core::u32>( settings.mBloom.mMethod );
        out << YAML::Key << "BloomSpread" << YAML::Value << settings.mBloom.mSpread;
        out << YAML::Key << "BloomStopsOverWhite" << YAML::Value << settings.mBloom.mThreshold;
        out << YAML::Key << "BloomIntensity" << YAML::Value << settings.mBloom.mIntensity;
        out << YAML::Key << "BloomScatter" << YAML::Value << settings.mBloom.mScatter;
        out << YAML::Key << "BloomRadius" << YAML::Value << settings.mBloom.mRadius;
        out << YAML::Key << "ChromaticAberrationEnabled" << YAML::Value << settings.mChromaticAberration.mEnabled;
        out << YAML::Key << "ChromaticAberrationIntensity" << YAML::Value << settings.mChromaticAberration.mIntensity;
        out << YAML::Key << "ChromaticAberrationStartOffset" << YAML::Value << settings.mChromaticAberration.mStartOffset;

        out << YAML::Key << "VisualizeCascades" << YAML::Value << settings.mVisualizeCascades;
        out << YAML::Key << "SelectionOutlineWidth" << YAML::Value << settings.mSelectionOutlineWidth;
        out << YAML::Key << "SelectionOutlineFade" << YAML::Value << settings.mSelectionOutlineFade;
        out << YAML::Key << "SelectionOutlineColor" << YAML::Value << YAML::Flow << YAML::BeginSeq
            << settings.mSelectionOutlineColor.x << settings.mSelectionOutlineColor.y
            << settings.mSelectionOutlineColor.z << settings.mSelectionOutlineColor.w << YAML::EndSeq;
        out << YAML::Key << "VisualizeFrustum" << YAML::Value << settings.mVisualizeFrustum;
        out << YAML::EndMap;
    }

    MKT_NODISCARD static auto ReadRendererSettings( const YAML::Node &node ) -> renderer::SceneRenderSettings {
        renderer::SceneRenderSettings settings{};

        if ( !node || !node.IsMap() ) {
            return settings;
        }

        settings.mResolution = static_cast<renderer::rhi::RenderResolution>( node["Resolution"].as<unsigned>( 1 ) );
        settings.mShadingPath = static_cast<renderer::ShadingPath>( node["ShadingPath"].as<unsigned>( static_cast<unsigned>( settings.mShadingPath ) ) );
        settings.mShadowQuality = static_cast<renderer::ShadowMapQuality>( node["ShadowQuality"].as<unsigned>( static_cast<unsigned>( settings.mShadowQuality ) ) );
        settings.mShadowMethod = static_cast<renderer::ShadowMethod>( node["ShadowMethod"].as<unsigned>( static_cast<unsigned>( settings.mShadowMethod ) ) );
        settings.mShadowDistance = node["ShadowDistance"].as<float>( settings.mShadowDistance );
        settings.mContactShadowsEnabled = node["ContactShadows"].as<bool>( settings.mContactShadowsEnabled );
        settings.mContactShadowLength = node["ContactShadowLength"].as<float>( settings.mContactShadowLength );
        settings.mLodError = node["LodError"].as<float>( settings.mLodError );
        settings.mVirtualGeometryEnabled = node["VirtualGeometry"].as<bool>( settings.mVirtualGeometryEnabled );
        settings.mPlantClustersEnabled = node["PlantClusters"].as<bool>( settings.mPlantClustersEnabled );
        settings.mComputeClustersEnabled = node["ComputeClusters"].as<bool>( settings.mComputeClustersEnabled );
        settings.mClusterMemoryShare = node["ClusterMemoryShare"].as<float>( settings.mClusterMemoryShare );
        settings.mCascadedShadowsEnabled = node["CascadedShadows"].as<bool>( settings.mCascadedShadowsEnabled );
        const auto samples{ node["Samples"].as<unsigned>( 1 ) };

        for ( unsigned index{}; index <= core::as<unsigned>( renderer::rhi::Multisampling::eMsaaX16 ); ++index ) {
            if ( samples == ( 1u << index ) ) {
                settings.mMultisampling = static_cast<renderer::rhi::Multisampling>( index );
                break;
            }
        }

        // A project from before there was a choice looks as it did: MSAA, or nothing.
        const auto formerChoice{ samples > 1 ? renderer::AntiAliasing::eMsaa : renderer::AntiAliasing::eNone };
        settings.mAntiAliasing = static_cast<renderer::AntiAliasing>( node["AntiAliasing"].as<unsigned>( static_cast<unsigned>( formerChoice ) ) );
        settings.mTemporalAntiAliasing.mQuality = static_cast<renderer::TemporalQuality>(
            node["TemporalQuality"].as<unsigned>( static_cast<unsigned>( settings.mTemporalAntiAliasing.mQuality ) ) );
        settings.mTemporalAntiAliasing.mSharpness = node["TemporalSharpness"].as<core::f32>( settings.mTemporalAntiAliasing.mSharpness );
        settings.mMotionBlur.mEnabled = node["MotionBlur"].as<bool>( settings.mMotionBlur.mEnabled );
        settings.mMotionBlur.mShutterAngle = node["MotionBlurShutter"].as<core::f32>( settings.mMotionBlur.mShutterAngle );
        settings.mGlintsSoftened = node["GlintsSoftened"].as<bool>( settings.mGlintsSoftened );
        settings.mSharedLightEnabled = node["SharedLight"].as<bool>( settings.mSharedLightEnabled );
        settings.mOutlinesEnabled = node["Outlines"].as<bool>( settings.mOutlinesEnabled );

        // Missing keys retain current defaults so older projects keep valid tracing budgets.
        settings.mRayTracing.mPathTracingEnabled = node["PathTracing"].as<bool>( settings.mRayTracing.mPathTracingEnabled );
        settings.mRayTracing.mShadowsEnabled = node["RayTracedShadows"].as<bool>( settings.mRayTracing.mShadowsEnabled );
        settings.mRayTracing.mReflectionsEnabled = node["RayTracedReflections"].as<bool>( settings.mRayTracing.mReflectionsEnabled );
        // Older projects have a switch for ray-traced global illumination and one for half resolution.
        const auto indirectLighting{ node["RayTracedGlobalIllumination"].as<bool>( false ) ? renderer::IndirectLighting::eRayTraced : settings.mRayTracing.mIndirectLighting };
        const auto indirectQuality{ node["RayGiHalfResolution"].as<bool>( true ) ? settings.mRayTracing.mIndirectQuality : renderer::IndirectLightingQuality::eBest };
        settings.mRayTracing.mIndirectLighting = static_cast<renderer::IndirectLighting>( glm::min(
            node["IndirectLighting"].as<core::u32>( static_cast<core::u32>( indirectLighting ) ), static_cast<core::u32>( renderer::IndirectLighting::eRayTraced ) ) );
        settings.mRayTracing.mIndirectQuality = static_cast<renderer::IndirectLightingQuality>( glm::min(
            node["IndirectQuality"].as<core::u32>( static_cast<core::u32>( indirectQuality ) ), static_cast<core::u32>( renderer::IndirectLightingQuality::eBest ) ) );
        settings.mRayTracing.mAmbientOcclusionEnabled = node["RayTracedAmbientOcclusion"].as<bool>( settings.mRayTracing.mAmbientOcclusionEnabled );
        settings.mRayTracing.mUseCosineWeightedAoSampling = node["AoCosineSampling"].as<bool>( settings.mRayTracing.mUseCosineWeightedAoSampling );
        settings.mRayTracing.mAoSamplesPerFrame = node["AoSamplesPerFrame"].as<unsigned>( settings.mRayTracing.mAoSamplesPerFrame );
        settings.mRayTracing.mAoMaxDistance = node["AoMaxDistance"].as<float>( settings.mRayTracing.mAoMaxDistance );
        settings.mRayTracing.mRayGiSamplesPerFrame = node["RayGiSamplesPerFrame"].as<unsigned>( settings.mRayTracing.mRayGiSamplesPerFrame );
        settings.mRayTracing.mRayGiMaxBounces = node["RayGiMaxBounces"].as<unsigned>( settings.mRayTracing.mRayGiMaxBounces );
        settings.mRayTracing.mPathSamplesPerFrame = node["PathSamplesPerFrame"].as<unsigned>( settings.mRayTracing.mPathSamplesPerFrame );
        settings.mRayTracing.mPathSampleBudget = static_cast<renderer::PathSampleBudget>( glm::min(
            node["PathSampleBudget"].as<unsigned>( static_cast<unsigned>( settings.mRayTracing.mPathSampleBudget ) ),
            static_cast<unsigned>( renderer::PathSampleBudget::eMaxQuality ) ) );
        settings.mRayTracing.mPathDensity = static_cast<renderer::PathDensity>(
            glm::min( node["PathDensity"].as<core::u32>( 0u ), static_cast<core::u32>( renderer::PathDensity::eHalf ) ) );
        settings.mRayTracing.mPathMaxBounces = node["PathMaxBounces"].as<unsigned>( settings.mRayTracing.mPathMaxBounces );
        settings.mRayTracing.mShadowSamplesPerFrame = node["ShadowSamplesPerFrame"].as<unsigned>( settings.mRayTracing.mShadowSamplesPerFrame );
        settings.mRayTracing.mSampledLampsEnabled = node["SampledLamps"].as<bool>( settings.mRayTracing.mSampledLampsEnabled );
        // Older projects used the path-tracing depth for reflections, capped at four.
        settings.mRayTracing.mReflectionMaxBounces = node["ReflectionMaxBounces"].as<unsigned>( glm::min( settings.mRayTracing.mPathMaxBounces, 4u ) );
        settings.mRayTracing.mPathMaxSamples = node["PathMaxSamples"].as<unsigned>( settings.mRayTracing.mPathMaxSamples );
        settings.mRayTracing.mSpectralRenderingEnabled = node["SpectralRendering"].as<bool>( settings.mRayTracing.mSpectralRenderingEnabled );
        settings.mRayTracing.mShaderSpecializationEnabled = node["ShaderSpecialization"].as<bool>( settings.mRayTracing.mShaderSpecializationEnabled );
        settings.mRayTracing.mRayQueryComputeEnabled = node["RayQueryCompute"].as<bool>( settings.mRayTracing.mRayQueryComputeEnabled );
        settings.mRayTracing.mClustersEnabled = node["RayClusters"].as<bool>( settings.mRayTracing.mClustersEnabled );
        settings.mRayTracing.mPartitionsEnabled = node["RayPartitions"].as<bool>( settings.mRayTracing.mPartitionsEnabled );
        settings.mRayTracing.mHairTubesEnabled = node["RayHairTubes"].as<bool>( settings.mRayTracing.mHairTubesEnabled );
        settings.mRayTracing.mFireflyClamp = static_cast<renderer::PathFireflyClamp>(
            glm::min( node["FireflyClamp"].as<core::u32>( 0u ), static_cast<core::u32>( renderer::PathFireflyClamp::eAuto ) ) );
        settings.mRayTracing.mFireflyClampNits = node["FireflyClampNits"].as<core::f32>( settings.mRayTracing.mFireflyClampNits );
        settings.mRayTracing.mCausticsEnabled = node["Caustics"].as<bool>( settings.mRayTracing.mCausticsEnabled );
        settings.mRayTracing.mAdaptiveSamplingEnabled = node["AdaptiveSampling"].as<bool>( settings.mRayTracing.mAdaptiveSamplingEnabled );
        settings.mRayTracing.mAdaptiveSamplingThreshold = node["AdaptiveSamplingThreshold"].as<core::f32>( settings.mRayTracing.mAdaptiveSamplingThreshold );
        settings.mRayTracing.mShadowCatcherEnabled = node["ShadowCatcher"].as<bool>( settings.mRayTracing.mShadowCatcherEnabled );
        settings.mRayTracing.mShadowCatcherHeight = node["ShadowCatcherHeight"].as<core::f32>( settings.mRayTracing.mShadowCatcherHeight );
        settings.mRayTracing.mRestirDirectEnabled = node["RestirDI"].as<bool>( settings.mRayTracing.mRestirDirectEnabled );
        settings.mRayTracing.mRestirIndirectMode = static_cast<renderer::RestirIndirectMode>(
            glm::min( node["RestirIndirect"].as<core::u32>( 0u ), static_cast<core::u32>( renderer::RestirIndirectMode::ePaths ) ) );
        settings.mRayTracing.mRadianceCacheEnabled = node["RadianceCache"].as<bool>( settings.mRayTracing.mRadianceCacheEnabled );
        settings.mRayTracing.mPathGuidingEnabled = node["PathGuiding"].as<bool>( settings.mRayTracing.mPathGuidingEnabled );
        settings.mDisplay.mEncoding = node["DisplayEncoding"].as<core::u32>( 0u ) == static_cast<core::u32>( renderer::DisplayEncoding::ePq )
                                          ? renderer::DisplayEncoding::ePq : renderer::DisplayEncoding::eSrgb;
        settings.mDisplay.mPaperWhite = node["PaperWhite"].as<core::f32>( settings.mDisplay.mPaperWhite );
        settings.mDisplay.mPeak = node["PeakBrightness"].as<core::f32>( settings.mDisplay.mPeak );
        if ( const auto denoiser{ node["Denoiser"] } ) {
            settings.mDenoiser.mEnabled = denoiser["Enabled"].as<bool>( settings.mDenoiser.mEnabled );
            settings.mDenoiser.mBackend = static_cast<renderer::DenoiserBackend>( denoiser["Backend"].as<unsigned>( static_cast<unsigned>( settings.mDenoiser.mBackend ) ) );
            settings.mDenoiser.mOidnQuality = static_cast<renderer::OidnQuality>( denoiser["OidnQuality"].as<unsigned>( static_cast<unsigned>( settings.mDenoiser.mOidnQuality ) ) );
            settings.mDenoiser.mDlssInputResolution = static_cast<renderer::DlssInputResolution>( denoiser["DlssInputResolution"].as<unsigned>( static_cast<unsigned>( settings.mDenoiser.mDlssInputResolution ) ) );
            settings.mDenoiser.mDlssPreset = static_cast<renderer::rhi::RayReconstructionPreset>( denoiser["DlssPreset"].as<unsigned>( static_cast<unsigned>( settings.mDenoiser.mDlssPreset ) ) );
            settings.mDenoiser.mFollowsClearSurfaces = denoiser["ClearSurfaces"].as<bool>( settings.mDenoiser.mFollowsClearSurfaces );
            settings.mDenoiser.mHandOffSamples = denoiser["HandOffSamples"].as<unsigned>( settings.mDenoiser.mHandOffSamples );
            settings.mDenoiser.mType = static_cast<renderer::DenoiserType>( denoiser["Type"].as<unsigned>( static_cast<unsigned>( settings.mDenoiser.mType ) ) );
            settings.mDenoiser.mHistoryFrames = denoiser["HistoryFrames"].as<unsigned>( settings.mDenoiser.mHistoryFrames );
            settings.mDenoiser.mFastHistoryFrames = denoiser["FastHistoryFrames"].as<unsigned>( settings.mDenoiser.mFastHistoryFrames );
            settings.mDenoiser.mAtrousIterations = denoiser["AtrousIterations"].as<unsigned>( settings.mDenoiser.mAtrousIterations );
            settings.mDenoiser.mDisocclusionThreshold = denoiser["DisocclusionThreshold"].as<float>( settings.mDenoiser.mDisocclusionThreshold );
            settings.mDenoiser.mAdaptiveSampling = denoiser["AdaptiveSampling"].as<bool>( settings.mDenoiser.mAdaptiveSampling );
            settings.mDenoiser.mResponsiveHistory = denoiser["ResponsiveHistory"].as<bool>( settings.mDenoiser.mResponsiveHistory );
            settings.mDenoiser.mAntiFirefly = denoiser["AntiFirefly"].as<bool>( settings.mDenoiser.mAntiFirefly );
        }


        // Optional for existing projects; hardware RT and path tracing retain precedence.
        if ( const auto reflections{ node["ScreenSpaceReflections"] }; reflections && reflections.IsMap() ) {
            auto &values{ settings.mScreenSpaceReflections };
            values.mEnabled = reflections["Enabled"].as<bool>( values.mEnabled );
            values.mHalfResolution = reflections["HalfResolution"].as<bool>( values.mHalfResolution );
            values.mMaxSteps = reflections["MaxSteps"].as<unsigned>( values.mMaxSteps );
            values.mSpatialSamples = reflections["SpatialSamples"].as<unsigned>( values.mSpatialSamples );
            values.mMaxDistance = reflections["MaxDistance"].as<float>( values.mMaxDistance );
            values.mThickness = reflections["Thickness"].as<float>( values.mThickness );
            values.mMaxRoughness = reflections["MaxRoughness"].as<float>( values.mMaxRoughness );
            values.mHistoryWeight = reflections["HistoryWeight"].as<float>( values.mHistoryWeight );
            values.mSamplingBias = reflections["SamplingBias"].as<float>( values.mSamplingBias );
            values.mIntensity = reflections["Intensity"].as<float>( values.mIntensity );
        }

        // Optional for existing projects; sorted transparency until chosen.
        if ( const auto transparency{ node["Transparency"] }; transparency && transparency.IsMap() ) {
            auto &values{ settings.mTransparency };
            const auto method{ transparency["Method"].as<unsigned>( static_cast<unsigned>( values.mMethod ) ) };
            values.mMethod = method < static_cast<unsigned>( renderer::TransparencyMethod::eCount ) ? static_cast<renderer::TransparencyMethod>( method ) : values.mMethod;
            values.mCellSize = transparency["CellSize"].as<unsigned>( values.mCellSize );
            values.mSlices = transparency["Slices"].as<unsigned>( values.mSlices );
            values.mMaxDistance = transparency["MaxDistance"].as<float>( values.mMaxDistance );
            values.mColored = transparency["Colored"].as<bool>( values.mColored );
        }

        if ( const auto grid{ node["InfiniteGrid"] }; grid && grid.IsMap() ) {
            auto &values{ settings.mInfiniteGrid };
            values.mCellSize = grid["CellSize"].as<float>( values.mCellSize );
            values.mOpacity = grid["Opacity"].as<float>( values.mOpacity );
            values.mLineWidth = grid["LineWidth"].as<float>( values.mLineWidth );
            values.mAxisWidth = grid["AxisWidth"].as<float>( values.mAxisWidth );
            values.mShowXAxis = grid["ShowXAxis"].as<bool>( values.mShowXAxis );
            values.mShowYAxis = grid["ShowYAxis"].as<bool>( values.mShowYAxis );
            values.mShowZAxis = grid["ShowZAxis"].as<bool>( values.mShowZAxis );
        }

        if ( const auto clouds{ node["Clouds"] }; clouds && clouds.IsMap() ) {
            auto &values{ settings.mClouds };
            values.mEnabled = clouds["Enabled"].as<bool>( values.mEnabled );
            // Projects saved before the trace-resolution choice stored a half-resolution flag.
            if ( const auto resolution{ clouds["TraceResolution"] } ) {
                values.mTraceResolution = static_cast<renderer::CloudTraceResolution>( glm::min( resolution.as<unsigned>( 1 ), core::as<unsigned>( renderer::CloudTraceResolution::eNearQuarter ) ) );
            }
            else if ( const auto half{ clouds["HalfResolution"] } ) {
                values.mTraceResolution = half.as<bool>( true ) ? renderer::CloudTraceResolution::eHalf : renderer::CloudTraceResolution::eFull;
            }

            values.mLayerDistance = clouds["LayerDistance"].as<float>( values.mLayerDistance );
            values.mCastSurfaceShadows = clouds["CastSurfaceShadows"].as<bool>( values.mCastSurfaceShadows );
            values.mFieldResolution = clouds["FieldResolution"].as<unsigned>( values.mFieldResolution );
            values.mMaxSteps = clouds["MaxSteps"].as<unsigned>( values.mMaxSteps );
            values.mSunSteps = clouds["SunSteps"].as<unsigned>( values.mSunSteps );
            values.mStepLength = clouds["StepLength"].as<float>( values.mStepLength );
            values.mMaxDistance = clouds["MaxDistance"].as<float>( values.mMaxDistance );
            values.mDetailStrength = clouds["DetailStrength"].as<float>( values.mDetailStrength );
            values.mDistanceFieldEnabled = clouds["DistanceFieldEnabled"].as<bool>( values.mDistanceFieldEnabled );
            values.mEdgeDarkening = clouds["EdgeDarkening"].as<float>( values.mEdgeDarkening );
            values.mInnerGlow = clouds["InnerGlow"].as<float>( values.mInnerGlow );
            values.mEdgeSharpness = clouds["EdgeSharpness"].as<float>( values.mEdgeSharpness );
            values.mBaseFlatness = clouds["BaseFlatness"].as<float>( values.mBaseFlatness );
            values.mBaseDarkness = clouds["BaseDarkness"].as<float>( values.mBaseDarkness );
            values.mDetailMipBias = clouds["DetailMipBias"].as<float>( values.mDetailMipBias );
            values.mAnimatedJitterDistance = clouds["AnimatedJitterDistance"].as<float>( values.mAnimatedJitterDistance );
            values.mMultipleScattering = clouds["MultipleScattering"].as<float>( values.mMultipleScattering );
            values.mAmbientIntensity = clouds["AmbientIntensity"].as<float>( values.mAmbientIntensity );
            values.mHistoryWeight = clouds["HistoryWeight"].as<float>( values.mHistoryWeight );
            values.mDebugView = static_cast<renderer::CloudsDebugView>( glm::min( clouds["DebugView"].as<unsigned>( 0 ), 3u ) );
            values.mPhaseModel = static_cast<renderer::CloudPhaseModel>( glm::min( clouds["PhaseModel"].as<unsigned>( core::as<unsigned>( values.mPhaseModel ) ), 1u ) );
            values.mAmbientModel = static_cast<renderer::CloudAmbientModel>( glm::min( clouds["AmbientModel"].as<unsigned>( core::as<unsigned>( values.mAmbientModel ) ), 1u ) );
            values.mAerialModel = static_cast<renderer::CloudAerialModel>( glm::min( clouds["AerialModel"].as<unsigned>( core::as<unsigned>( values.mAerialModel ) ), 1u ) );
            values.mJitterModel = static_cast<renderer::CloudJitterModel>( glm::min( clouds["JitterModel"].as<unsigned>( core::as<unsigned>( values.mJitterModel ) ), core::as<unsigned>( renderer::CloudJitterModel::eBlueNoise ) ) );
            values.mNearDetailFootprint = clouds["NearDetailFootprint"].as<float>( values.mNearDetailFootprint );
            values.mSplitDistance = clouds["SplitDistance"].as<float>( values.mSplitDistance );
            values.mShadowMapResolution = glm::clamp( clouds["ShadowMapResolution"].as<unsigned>( values.mShadowMapResolution ), 64u, 2048u );
            values.mShadowMapRange = clouds["ShadowMapRange"].as<float>( values.mShadowMapRange );
        }

        ReadAmbientOcclusion( node, settings.mAmbientOcclusion );
        settings.mFogQuality = static_cast<renderer::FogQuality>( node["FogQuality"].as<unsigned>( static_cast<unsigned>( settings.mFogQuality ) ) );
        settings.mDepthOfFieldQuality = static_cast<renderer::DepthOfFieldQuality>( node["DepthOfFieldQuality"].as<unsigned>( static_cast<unsigned>( settings.mDepthOfFieldQuality ) ) );
        settings.mBloom.mEnabled = node["BloomEnabled"].as<bool>( settings.mBloom.mEnabled );
        settings.mBloom.mMethod = static_cast<renderer::BloomMethod>(
            glm::min( node["BloomMethod"].as<core::u32>( 0u ), static_cast<core::u32>( renderer::BloomMethod::eGlow ) ) );
        settings.mBloom.mSpread = node["BloomSpread"].as<float>( settings.mBloom.mSpread );
        settings.mBloom.mThreshold = node["BloomStopsOverWhite"].as<float>( settings.mBloom.mThreshold );
        settings.mBloom.mIntensity = node["BloomIntensity"].as<float>( settings.mBloom.mIntensity );
        settings.mBloom.mScatter = node["BloomScatter"].as<float>( settings.mBloom.mScatter );
        settings.mBloom.mRadius = node["BloomRadius"].as<float>( settings.mBloom.mRadius );
        settings.mChromaticAberration.mEnabled = node["ChromaticAberrationEnabled"].as<bool>( settings.mChromaticAberration.mEnabled );
        settings.mChromaticAberration.mIntensity = node["ChromaticAberrationIntensity"].as<float>( settings.mChromaticAberration.mIntensity );
        settings.mChromaticAberration.mStartOffset = node["ChromaticAberrationStartOffset"].as<float>( settings.mChromaticAberration.mStartOffset );

        settings.mVisualizeCascades = node["VisualizeCascades"].as<bool>( settings.mVisualizeCascades );
        settings.mSelectionOutlineWidth = node["SelectionOutlineWidth"].as<float>( settings.mSelectionOutlineWidth );
        settings.mSelectionOutlineFade = node["SelectionOutlineFade"].as<float>( settings.mSelectionOutlineFade );

        if ( node["SelectionOutlineColor"] ) {
            const auto color{ node["SelectionOutlineColor"] };

            if ( color.IsSequence() && color.size() == 4 ) {
                settings.mSelectionOutlineColor.x = color[0].as<float>( settings.mSelectionOutlineColor.x );
                settings.mSelectionOutlineColor.y = color[1].as<float>( settings.mSelectionOutlineColor.y );
                settings.mSelectionOutlineColor.z = color[2].as<float>( settings.mSelectionOutlineColor.z );
                settings.mSelectionOutlineColor.w = color[3].as<float>( settings.mSelectionOutlineColor.w );
            }
        }

        settings.mVisualizeFrustum = node["VisualizeFrustum"].as<bool>( settings.mVisualizeFrustum );
        settings.Sanitize();
        return settings;
    }

    Project::Project( eastl::string_view name )
        : mName{ name } {
    }

    Project::Project( const ProjectCreateDescription &desc )
        : mName{ desc.mName },
          mAssetsRootDirectory{ desc.mAssetsRootDirectory },
          mCacheDirectory{ desc.mCacheDirectory } {
    }

    auto Project::CaptureEditorSettings( const scene::SceneCamera &camera, const renderer::SceneRenderSettings &settings ) -> eastl::string {
        // Navigation moves these every frame; undo must never move the view.
        auto cameraNode{ SerializeCameraSettings( camera ) };
        cameraNode.remove( "Position" );
        cameraNode.remove( "Direction" );
        cameraNode.remove( "OrbitDistance" );

        YAML::Emitter out{};
        out << YAML::BeginMap;
        out << YAML::Key << "EditorCamera" << YAML::Value << cameraNode;
        WriteRendererSettings( out, settings );
        out << YAML::EndMap;

        return eastl::string{ out.c_str() };
    }

    auto Project::ApplyEditorSettings( eastl::string_view text, scene::SceneCamera &camera, renderer::SceneRenderSettings &settings ) -> void {
        const auto document{ YAML::Load( std::string{ text.data(), text.size() } ) };

        // Missing keys keep the camera's current values, so its pose stays where it is.
        DeserializeCameraSettings( camera, document["EditorCamera"] );
        settings = ReadRendererSettings( document["Renderer"] );
    }

    auto Project::SetLocation( const filesystem::Path &file ) -> void {
        MKT_BEGIN_PROFILER();
        const auto location{ file.ToAbsolute() };

        if ( mLocation == location ) {
            return;
        }

        mLocation = location;
        const auto root{ mLocation.GetPathTyped<std::filesystem::path>().parent_path() };
        mAssetsRootDirectory = filesystem::Path{ root / "Assets" };
        mCacheDirectory = CacheDirectories::GetProjectCache( mLocation );
        BumpRevision();
    }

    auto Project::SetDirectories( const filesystem::Path &assets, const filesystem::Path &cache ) -> void {
        MKT_BEGIN_PROFILER();

        if ( assets.IsEmpty() || cache.IsEmpty() ) {
            MKT_THROW_RUNTIME_ERROR( "Project asset and cache paths cannot be empty." );
        }

        mAssetsRootDirectory = assets.ToAbsolute();
        mCacheDirectory = cache.ToAbsolute();
        BumpRevision();
    }

    auto Project::SetScenePath( const filesystem::Path &file ) -> void {
        MKT_BEGIN_PROFILER();
        const auto path{ file.IsEmpty() ? filesystem::Path{} : file.ToAbsolute() };

        if ( mScenePath != path ) {
            mScenePath = path;
            BumpRevision();
        }
    }

    auto Project::GetLocation() const -> const filesystem::Path & {
        MKT_BEGIN_PROFILER();
        return mLocation;
    }

    auto Project::GetAssetsDirectory() const -> const filesystem::Path & {
        MKT_BEGIN_PROFILER();
        return mAssetsRootDirectory;
    }

    auto Project::GetCacheDirectory() const -> const filesystem::Path & {
        MKT_BEGIN_PROFILER();
        return mCacheDirectory;
    }

    auto Project::GetScenePath() const -> const filesystem::Path & {
        MKT_BEGIN_PROFILER();
        return mScenePath;
    }

    auto Project::SetMainCamera( const scene::Camera *camera ) -> void {
        // Attachment follows RestoreMainCamera; establish the loaded view's baseline.
        if ( !mMainCamera ) {
            mSerializedCameraSettings = CaptureCameraSettings( camera );
        }

        mMainCamera = camera;
    }

    auto Project::HasUnsavedChanges() const -> bool {
        return !IsRevision( mSerializedRevision ) ||
               ( mMainCamera && CaptureCameraSettings( mMainCamera ) != mSerializedCameraSettings );
    }

    auto Project::RestoreMainCamera( scene::Camera &camera ) const -> void {
        if ( auto *sceneCamera{ dynamic_cast<scene::SceneCamera *>( &camera ) } ) {
            std::ifstream input{ mLocation.GetPathTyped<std::filesystem::path>(), std::ios::binary };

            if ( !input ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot open project camera settings." );
            }

            const auto document{ YAML::Load( input ) };
            DeserializeCameraSettings( *sceneCamera, document["EditorCamera"] );
        }
    }

    auto Project::Serialize( const filesystem::Path &filename ) const -> void {
        MKT_BEGIN_PROFILER();
        const auto cameraSettings{ CaptureCameraSettings( mMainCamera ) };
        const auto directory{ filename.ToAbsolute().GetPathTyped<std::filesystem::path>().parent_path() };
        const auto relative = [&]( const filesystem::Path &path ) {
            if ( path.IsEmpty() ) {
                return std::string{};
            }
            // Relative paths make the project folder portable. Cross-volume
            // references remain absolute, since no relative path exists.
            const auto absolute{ path.ToAbsolute().GetPathTyped<std::filesystem::path>() };
            const auto result{ absolute.lexically_relative( directory ) };
            return ( result.empty() ? absolute : result ).generic_string();
        };

        YAML::Emitter out;
        out << YAML::BeginMap << YAML::Key << "Version" << YAML::Value << 1;
        out << YAML::Key << "Project" << YAML::Value << mName.c_str();
        out << YAML::Key << "Assets" << YAML::Value << relative( mAssetsRootDirectory );
        out << YAML::Key << "Scene" << YAML::Value << relative( mScenePath );
        out << YAML::Key << "CompressTextures" << YAML::Value << mCompressTextures;
        out << YAML::Key << "AutoSave" << YAML::Value << mIsAutoSaveEnabled;
        out << YAML::Key << "AutoSaveIntervalMs" << YAML::Value << mAutoSaveInterval;
        out << YAML::Key << "PhysicsStepRate" << YAML::Value << mPhysicsStepRate;
        out << YAML::Key << "InputActions" << YAML::Value;
        mInputActions.Serialize( out );
        out << YAML::Key << "ExecutionOrder" << YAML::Value << YAML::BeginSeq;

        for ( const auto &entry: mExecutionOrder ) {
            out << YAML::BeginMap << YAML::Key << "Class" << YAML::Value << entry.mClass.c_str() << YAML::Key << "Order" << YAML::Value << entry.mOrder << YAML::EndMap;
        }

        out << YAML::EndSeq;
        const auto writeClass = [&]( const char *key, const scene::GameClassReference &reference ) {
            out << YAML::Key << key << YAML::Value << YAML::BeginMap;
            out << YAML::Key << "Language" << YAML::Value << reference.mLanguage.c_str();
            out << YAML::Key << "Source" << YAML::Value << reference.mSource.c_str();
            out << YAML::Key << "Class" << YAML::Value << reference.mClass.c_str();
            out << YAML::EndMap;
        };

        out << YAML::Key << "TagsAndLayers" << YAML::Value;
        mTagsAndLayers.Serialize( out );

        out << YAML::Key << "GameClasses" << YAML::Value << YAML::BeginMap;
        writeClass( "GameInstance", mGameClasses.mGameInstance );
        writeClass( "GameMode", mGameClasses.mGameMode );
        writeClass( "GameState", mGameClasses.mGameState );
        out << YAML::EndMap;

        if ( const auto *camera{ dynamic_cast<const scene::SceneCamera *>( mMainCamera ) } ) {
            out << YAML::Key << "EditorCamera" << YAML::Value << SerializeCameraSettings( *camera );
        }

        WriteRendererSettings( out, mSceneRendererSettings );
        out << YAML::EndMap;
        filesystem::FileHandle file{ filesystem::FileService::Get()->CreateNewFile( filename ) };

        if ( file.IsEmpty() ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot open project file for writing." );
        }

        file->Write( out.c_str() );
        // Only a successful write acknowledges these settings as saved.
        mSerializedCameraSettings = cameraSettings;
        mSerializedRevision = GetRevision();
    }

    auto Project::Deserialize( const filesystem::Path &filename ) -> void {
        MKT_BEGIN_PROFILER();
        std::ifstream input{ filename.GetPathTyped<std::filesystem::path>(), std::ios::binary };

        if ( !input ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot open project file." );
        }

        const auto document{ YAML::Load( input ) };

        if ( !document.IsMap() || !document["Project"] || document["Version"].as<core::u32>( 0 ) != 1 ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid or unsupported Mikoto project." );
        }

        const auto name{ document["Project"].as<std::string>() };

        if ( name.empty() ) {
            MKT_THROW_RUNTIME_ERROR( "The project name is empty." );
        }

        Project loaded{ name.c_str() };
        loaded.SetLocation( filename );
        const auto directory{ loaded.mLocation.GetPathTyped<std::filesystem::path>().parent_path() };
        const auto resolve = [&]( core::cstr key, core::cstr fallback ) {
            const auto value{ document[key].as<std::string>( fallback ) };
            return value.empty() ? filesystem::Path{} : filesystem::Path{ ( directory / std::filesystem::u8path( value ) ).lexically_normal() };
        };
        loaded.mAssetsRootDirectory = resolve( "Assets", "Assets" );
        loaded.mScenePath = resolve( "Scene", "" );

        if ( loaded.mAssetsRootDirectory.IsEmpty() ) {
            MKT_THROW_RUNTIME_ERROR( "The project's asset path cannot be empty." );
        }

        loaded.mCompressTextures = document["CompressTextures"].as<bool>( true );
        loaded.mIsAutoSaveEnabled = document["AutoSave"].as<bool>( false );
        loaded.SetAutoSaveInterval( document["AutoSaveIntervalMs"].as<core::f32>( 2000 ) );
        loaded.SetPhysicsStepRate( document["PhysicsStepRate"].as<core::u32>( physics::kDefaultFixedStepRate ) );

        // A project saved before input actions existed gets the default set.
        if ( const auto actions{ document["InputActions"] } ) {
            loaded.mInputActions = platform::InputActionMap::Deserialize( actions );
        }

        if ( const auto order{ document["ExecutionOrder"] }; order && order.IsSequence() ) {
            for ( const auto &entry: order ) {
                loaded.mExecutionOrder.push_back( { .mClass = entry["Class"].as<std::string>( "" ).c_str(), .mOrder = entry["Order"].as<core::i32>( 0 ) } );
            }
        }
        // A project saved before tags and layers existed gets the default table.
        if ( const auto table{ document["TagsAndLayers"] }; table && table.IsMap() ) {
            loaded.mTagsAndLayers = scene::TagsAndLayers::Deserialize( table );
        }

        // Older projects name no game classes.
        if ( const auto classes{ document["GameClasses"] }; classes && classes.IsMap() ) {
            // A project may name only some of them ( the Kenney games name a Game Instance alone ).
            const auto read = []( const YAML::Node &node ) -> scene::GameClassReference {
                if ( !node || !node.IsMap() ) {
                    return {};
                }

                return {
                    .mLanguage = node["Language"].as<std::string>( "" ).c_str(),
                    .mSource = node["Source"].as<std::string>( "" ).c_str(),
                    .mClass = node["Class"].as<std::string>( "" ).c_str(),
                };
            };

            loaded.mGameClasses = { .mGameInstance = read( classes["GameInstance"] ), .mGameMode = read( classes["GameMode"] ), .mGameState = read( classes["GameState"] ) };
        }

        loaded.mSceneRendererSettings = ReadRendererSettings( document["Renderer"] );

        // Commit only validated fields, so a
        // malformed project never partially replaces the current workspace.
        auto &project{ *this };
        project.mName = eastl::move( loaded.mName );
        project.mLocation = eastl::move( loaded.mLocation );
        project.mAssetsRootDirectory = eastl::move( loaded.mAssetsRootDirectory );
        project.mCacheDirectory = eastl::move( loaded.mCacheDirectory );
        project.mScenePath = eastl::move( loaded.mScenePath );
        project.mCompressTextures = loaded.mCompressTextures;
        project.mIsAutoSaveEnabled = loaded.mIsAutoSaveEnabled;
        project.mAutoSaveInterval = loaded.mAutoSaveInterval;
        project.mPhysicsStepRate = loaded.mPhysicsStepRate;
        project.mInputActions = eastl::move( loaded.mInputActions );
        project.mExecutionOrder = eastl::move( loaded.mExecutionOrder );
        project.mGameClasses = eastl::move( loaded.mGameClasses );
        project.mTagsAndLayers = eastl::move( loaded.mTagsAndLayers );
        project.mSceneRendererSettings = loaded.mSceneRendererSettings;

        BumpRevision();

        mSerializedRevision = GetRevision();
        mSerializedCameraSettings.clear();
        mMainCamera = nullptr;
    }

    auto Project::Serialize( filesystem::FileHandle file ) const -> void {
        MKT_BEGIN_PROFILER();

        if ( file.IsEmpty() ) {
            MKT_THROW_RUNTIME_ERROR( "No project file selected." );
        }

        Serialize( file->GetPath() );
    }

    auto Project::Deserialize( filesystem::FileHandle file ) -> void {
        MKT_BEGIN_PROFILER();

        if ( file.IsEmpty() ) {
            MKT_THROW_RUNTIME_ERROR( "No project file selected." );
        }

        Deserialize( file->GetPath() );
    }

    auto Project::SetCompressTextures( bool enabled ) -> void {
        if ( mCompressTextures != enabled ) {
            mCompressTextures = enabled;
            BumpRevision();
        }
    }

    auto Project::GetCompressTextures() const -> bool {
        return mCompressTextures;
    }

    auto Project::SetName( eastl::string_view name ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !name.empty() && mName != name ) {
            mName = name;
            BumpRevision();
        }
    }

    auto Project::SetAutoSaveInterval( core::f32 milliseconds ) -> void {
        MKT_BEGIN_PROFILER();

        if ( milliseconds >= 1000.0f && mAutoSaveInterval != milliseconds ) {
            mAutoSaveInterval = milliseconds;
            BumpRevision();
        }
    }

    auto Project::SetPhysicsStepRate( const core::u32 stepsPerSecond ) -> void {
        MKT_BEGIN_PROFILER();
        const auto rate{ eastl::clamp( stepsPerSecond, physics::kMinFixedStepRate, physics::kMaxFixedStepRate ) };

        if ( mPhysicsStepRate != rate ) {
            mPhysicsStepRate = rate;
            BumpRevision();
        }
    }

    auto Project::GetPhysicsStepRate() const -> core::u32 {
        return mPhysicsStepRate;
    }

    auto Project::SetInputActions( platform::InputActionMap actions ) -> void {
        if ( mInputActions != actions ) {
            mInputActions = eastl::move( actions );
            BumpRevision();
        }
    }

    auto Project::GetInputActions() const -> const platform::InputActionMap & {
        return mInputActions;
    }

    auto Project::SetExecutionOrder( eastl::vector<scripting::ExecutionOrderEntry> entries ) -> void {
        if ( mExecutionOrder != entries ) {
            mExecutionOrder = eastl::move( entries );
            BumpRevision();
        }
    }

    auto Project::GetExecutionOrder() const -> eastl::span<const scripting::ExecutionOrderEntry> {
        return mExecutionOrder;
    }

    auto Project::SetGameClasses( const scripting::GameClasses &classes ) -> void {
        if ( mGameClasses != classes ) {
            mGameClasses = classes;
            BumpRevision();
        }
    }

    auto Project::GetGameClasses() const -> const scripting::GameClasses & {
        return mGameClasses;
    }

    auto Project::SetTagsAndLayers( scene::TagsAndLayers table ) -> void {
        table.Normalize();

        if ( mTagsAndLayers != table ) {
            mTagsAndLayers = eastl::move( table );
            BumpRevision();
        }
    }

    auto Project::GetTagsAndLayers() const -> const scene::TagsAndLayers & {
        return mTagsAndLayers;
    }

    auto Project::SetEnableSaveInterval( bool enable ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mIsAutoSaveEnabled != enable ) {
            mIsAutoSaveEnabled = enable;
            BumpRevision();
        }
    }

    auto Project::GetName() const -> eastl::string_view {
        MKT_BEGIN_PROFILER();
        return mName;
    }

    auto Project::GetScriptProjectPath() const -> filesystem::Path {
        const auto assets{ mAssetsRootDirectory.GetPathTyped<std::filesystem::path>() };
        const auto directory{ assets / "Scripts" / "CSharp" };
        // Existing project files and their references remain user-owned.
        for ( const auto &root: { directory, assets } ) {
            if ( !std::filesystem::exists( root ) ) {
                continue;
            }

            filesystem::Path project{};

            for ( const auto &entry: std::filesystem::directory_iterator{ root } ) {
                if ( entry.is_regular_file() && entry.path().extension() == ".csproj" ) {
                    if ( !project.IsEmpty() ) {
                        MKT_THROW_RUNTIME_ERROR( "Keep each C# project in a separate directory." );
                    }

                    project = filesystem::Path{ entry.path() };
                }
            }

            if ( !project.IsEmpty() ) {
                return project;
            }
        }

        return filesystem::Path{ directory / "Mikoto.Scripts.csproj" };
    }

    auto Project::EnsureScriptProject( const filesystem::Path &scriptCore ) const -> filesystem::Path {
        if ( mLocation.IsEmpty() ) {
            return {};
        }

        const auto assets{ mAssetsRootDirectory.GetPathTyped<std::filesystem::path>() };

        // The folders ProjectScripts reads each language's scripts from.
        for ( const auto *language: { "Cpp", "Lua", "CSharp" } ) {
            std::filesystem::create_directories( assets / "Scripts" / language );
        }

        if ( !scriptCore.Exists() ) {
            return {};
        }

        const auto xml{ []( eastl::string_view value ) {
            eastl::string escaped{};

            for ( const auto character: value ) {
                switch ( character ) {
                    case '&':
                        escaped += "&amp;";
                        break;
                    case '<':
                        escaped += "&lt;";
                        break;
                    case '>':
                        escaped += "&gt;";
                        break;
                    case '"':
                        escaped += "&quot;";
                        break;
                    default:
                        escaped += character;
                        break;
                }
            }

            return escaped;
        } };

        const auto scripts{ GetScriptProjectPath() };

        // The project remains editable; only this machine-specific SDK reference
        // is regenerated so moving the editor does not leave a stale HintPath.
        const filesystem::Path properties{ scripts.GetPathTyped<std::filesystem::path>().parent_path() / "Mikoto.ScriptCore.generated.props" };
        const auto assembly{ xml( scriptCore.GetAbsolute() ) };
        const auto templateDirectory{ scriptCore.GetPathTyped<std::filesystem::path>().parent_path() };
        const auto loadTemplate{ [&]( core::cstr name ) -> eastl::string {
            const filesystem::Path path{ templateDirectory / name };
            return filesystem::FileHandle::New( path )->GetContentsString();
        } };
        const auto substitute{ []( eastl::string &text, eastl::string_view token, eastl::string_view value ) {
            core::usize offset{};

            while ( ( offset = text.find( token.data(), offset, token.size() ) ) != eastl::string::npos ) {
                text.replace( offset, token.size(), value.data(), value.size() );
                offset += value.size();
            }
        } };

#if defined( MIKOTO_ARCH_ARM64 )
        constexpr auto architecture{ "ARM64" };
#else
        constexpr auto architecture{ "x64" };
#endif
        // Scripts execute inside the native editor, so their target must match
        // its architecture. Keep this in regenerated properties so existing
        // game projects receive the fix without rewriting their .csproj files.
        auto propertiesText{ loadTemplate( "Mikoto.ScriptCore.generated.props.in" ) };
        substitute( propertiesText, "@PLATFORM_TARGET@", architecture );
        substitute( propertiesText, "@SCRIPT_CORE_PATH@", assembly );
        filesystem::FileHandle propertiesFile{ filesystem::FileService::Get()->CreateNewFile( properties ) };

        if ( propertiesFile.IsEmpty() ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot create script project properties." );
        }

        propertiesFile->Write( propertiesText );

        if ( !scripts.Exists() ) {
            filesystem::FileHandle scriptFile{ filesystem::FileService::Get()->CreateNewFile( scripts ) };

            if ( scriptFile.IsEmpty() ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot create script project file." );
            }

            scriptFile->Write( loadTemplate( "Mikoto.Scripts.csproj.in" ) );
        }

        const auto root{ mLocation.GetPathTyped<std::filesystem::path>().parent_path() };
        const filesystem::Path solution{ root / "Mikoto.Scripts.slnx" };

        if ( !solution.Exists() ) {
            const filesystem::Path relative{ std::filesystem::relative( scripts.GetPathTyped<std::filesystem::path>(), root ) };
            auto solutionText{ loadTemplate( "Mikoto.Scripts.slnx.in" ) };
            substitute( solutionText, "@SCRIPT_PROJECT_PATH@", xml( relative.GetPath() ) );
            filesystem::FileHandle solutionFile{ filesystem::FileService::Get()->CreateNewFile( solution ) };

            if ( solutionFile.IsEmpty() ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot create script solution file." );
            }

            solutionFile->Write( solutionText );
        }

        return solution;
    }

    auto Project::SetSceneRendererSettings( renderer::SceneRenderSettings settings ) -> void {
        settings.Sanitize();

        // View options belong to one view ( overlays, output selection ), not to the project.
        settings.mView = {};
        // Compare the fields written by WriteRendererSettings, excluding transient
        // renderer diagnostics. Reapplying unchanged settings must not dirty a project.
        const auto persistentFields{ []( const renderer::SceneRenderSettings &value ) {
            return std::tie( value.mResolution, value.mShadingPath, value.mAntiAliasing, value.mTemporalAntiAliasing, value.mMotionBlur, value.mOutlinesEnabled, value.mGlintsSoftened, value.mSharedLightEnabled, value.mMultisampling, value.mShadowQuality,
                value.mShadowMethod, value.mShadowDistance, value.mContactShadowsEnabled, value.mContactShadowLength, value.mLodError, value.mVirtualGeometryEnabled, value.mPlantClustersEnabled, value.mComputeClustersEnabled, value.mClusterMemoryShare, value.mCascadedShadowsEnabled, value.mRayTracing.mPathTracingEnabled,
                value.mRayTracing.mShadowsEnabled, value.mRayTracing.mReflectionsEnabled,
                value.mRayTracing.mIndirectLighting, value.mRayTracing.mIndirectQuality, value.mRayTracing.mAmbientOcclusionEnabled,
                value.mRayTracing.mUseCosineWeightedAoSampling, value.mRayTracing.mAoSamplesPerFrame, value.mRayTracing.mAoMaxDistance,
                value.mRayTracing.mShadowSamplesPerFrame, value.mRayTracing.mReflectionMaxBounces,
                value.mRayTracing.mRayGiSamplesPerFrame,
                value.mRayTracing.mRayGiMaxBounces, value.mRayTracing.mPathSamplesPerFrame, value.mRayTracing.mPathSampleBudget,
                value.mRayTracing.mPathMaxBounces, value.mRayTracing.mPathMaxSamples, value.mRayTracing.mSpectralRenderingEnabled,
                value.mRayTracing.mShaderSpecializationEnabled, value.mRayTracing.mRayQueryComputeEnabled,
                value.mRayTracing.mClustersEnabled, value.mRayTracing.mPartitionsEnabled, value.mRayTracing.mHairTubesEnabled,
                value.mRayTracing.mFireflyClamp, value.mRayTracing.mFireflyClampNits, value.mRayTracing.mCausticsEnabled,
                value.mRayTracing.mAdaptiveSamplingEnabled, value.mRayTracing.mAdaptiveSamplingThreshold,
                value.mRayTracing.mShadowCatcherEnabled, value.mRayTracing.mShadowCatcherHeight, value.mRayTracing.mRestirDirectEnabled,
                value.mRayTracing.mRestirIndirectMode, value.mRayTracing.mPathDensity, value.mRayTracing.mSampledLampsEnabled, value.mRayTracing.mRadianceCacheEnabled,
                value.mRayTracing.mPathGuidingEnabled,
                value.mDisplay.mEncoding, value.mDisplay.mPaperWhite, value.mDisplay.mPeak,
                value.mAmbientOcclusion, value.mFogQuality, value.mDepthOfFieldQuality,
                value.mBloom.mEnabled, value.mBloom.mMethod, value.mBloom.mSpread, value.mBloom.mThreshold, value.mBloom.mIntensity,
                value.mBloom.mScatter, value.mBloom.mRadius, value.mChromaticAberration.mEnabled,
                value.mChromaticAberration.mIntensity, value.mChromaticAberration.mStartOffset,
                value.mVisualizeCascades, value.mSelectionOutlineWidth, value.mSelectionOutlineFade, value.mSelectionOutlineColor,
                value.mVisualizeFrustum, value.mScreenSpaceReflections, value.mClouds, value.mInfiniteGrid,
                value.mTransparency.mMethod, value.mTransparency.mCellSize, value.mTransparency.mSlices,
                value.mTransparency.mMaxDistance, value.mTransparency.mColored,
                value.mDenoiser.mDlssInputResolution, value.mDenoiser.mDlssPreset, value.mDenoiser.mFollowsClearSurfaces,
                value.mDenoiser.mHandOffSamples,
                value.mDenoiser.mEnabled, value.mDenoiser.mBackend, value.mDenoiser.mOidnQuality, value.mDenoiser.mType, value.mDenoiser.mHistoryFrames,
                value.mDenoiser.mFastHistoryFrames, value.mDenoiser.mAtrousIterations,
                value.mDenoiser.mDisocclusionThreshold,
                value.mDenoiser.mAntiFirefly,
                value.mDenoiser.mAdaptiveSampling, value.mDenoiser.mResponsiveHistory );
        } };

        if ( persistentFields( mSceneRendererSettings ) != persistentFields( settings ) ) {
            BumpRevision();
        }

        mSceneRendererSettings = settings;
    }

    auto Project::GetSceneRendererSettings() const -> const renderer::SceneRenderSettings & {
        return mSceneRendererSettings;
    }
}// namespace mikoto::project
