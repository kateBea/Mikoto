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

#ifndef MIKOTO_RENDERER_CLOUDS_CLOUDS_HH
#define MIKOTO_RENDERER_CLOUDS_CLOUDS_HH

#include <Core/Types.hh>
#include <Material/ColorGradient.hh>
#include <Material/MaterialGraphRuntime.hh>

/**
 * Shared cloud types and the GPU records mirrored by base/Clouds_Types.slang.
 *
 * Clouds follow Nubis³: a voxel field per cloud, a separate light cache and a camera march that
 * reads both ( Schneider, "Nubis Cubed", SIGGRAPH 2023 Advances in Real-Time Rendering,
 * https://advances.realtimerendering.com/s2023/Nubis%20Cubed%20(Advances%202023).pdf ).
 * Cloudscape sky layers follow Horizon Zero Dawn's weather-map clouds instead and have no field
 * ( https://www.guerrilla-games.com/read/the-real-time-volumetric-cloudscapes-of-horizon-zero-dawn ).
 */
namespace mikoto::renderer {

    inline constexpr core::u32 kMaxCloudVolumes{ 8 };
    inline constexpr core::u32 kMaxCloudLocalLights{ 8 };
    inline constexpr core::u32 kMaxCloudBoltSegments{ 512 };
    inline constexpr core::u32 kMaxCloudInteractions{ 64 };
    inline constexpr core::u32 kMaxCloudHullPlanes{ 32 };
    inline constexpr core::u32 kMaxCloudPathPoints{ 32 };

    inline constexpr core::u32 kCloudDetailNoiseSide{ 128 };
    inline constexpr core::u32 kCloudDetailNoiseMipCount{ 5 };
    inline constexpr core::u32 kCloudShapeNoiseSide{ 128 };
    inline constexpr core::u32 kCloudWeatherSide{ 512 };

    /** The model buffer starts with a 16-byte header; the records follow, then the authored grids. */
    inline constexpr core::u32 kCloudRecordsOffset{ 16 };

    inline constexpr core::u32 kCloudShadowCascades{ 3 };

    /** The near layer traces one pixel of every block of this many a side ( kCloudNearBlock ). */
    inline constexpr core::u32 kCloudNearBlock{ 4 };

    /** Spatiotemporal blue noise: slices of side x side texels, a byte each ( Resources/Noise/README.md ). */
    inline constexpr core::cstr kCloudBlueNoisePath{ "Resources/Noise/SpatiotemporalBlueNoise.bin" };
    inline constexpr core::u32 kCloudBlueNoiseSide{ 128 };
    inline constexpr core::u32 kCloudBlueNoiseSlices{ 64 };

    /** The kinds of clouds. */
    enum class CloudForm : core::u32 {
        eStratus,
        eStratocumulus,
        eCumulus,
        eCirrus
    };

    /** One authored voxel: profile, detail type ( 0 wispy, 1 billowy ) and density scale, each in
     * [ 0, 1 ], with X changing fastest in a grid. The density scale is independent of the profile
     * envelope ( Nubis Cubed, independent voxel channels ).
     */
    struct CloudVoxel {
        core::f32 mProfile{};
        core::f32 mDetailType{};
        core::f32 mDensityScale{};
    };

    /** What the clouds show instead of their look. */
    enum class CloudsDebugView : core::u32 {
        eLighting,
        eDensity,
        eDistanceField,
        eMarchSteps
    };

    /** Resolution of the camera march against the output. The last one marches twice: clouds nearer
     * than CloudsSettings::mLayerDistance at a quarter of the resolution, rebuilt over 16 frames,
     * and those behind at full resolution ( Frostnova's near and far clouds ).
     */
    enum class CloudTraceResolution : core::u32 {
        eFull,
        eHalf,
        eQuarter,
        eNearQuarter
    };

    /** 38b: the phase function. Legacy is 0.85 HG( g ) + 0.15 HG( -0.2 ); droplet is Jendersie and
     * d'Eon's HG + Draine fit to Mie scattering by droplet diameter.
     * https://research.nvidia.com/labs/rtr/approximate-mie
     */
    enum class CloudPhaseModel : core::u32 {
        eLegacy,
        eDroplet
    };

    /** 38c: ambient light. Legacy is a constant sky colour; atmosphere integrates the sky and the
     * ground's bounce from the atmosphere each frame ( Hillaire 2016 ).
     */
    enum class CloudAmbientModel : core::u32 {
        eLegacy,
        eAtmosphere
    };

    /** 38d: aerial perspective, once at the cloud's mean distance or per march segment. */
    enum class CloudAerialModel : core::u32 {
        eMeanDistance,
        ePerSegment
    };

    /** March jitter: golden-ratio rotation, interleaved gradient noise or spatiotemporal blue noise. */
    enum class CloudJitterModel : core::u32 {
        eGoldenRatio,
        eInterleavedGradient,
        eBlueNoise
    };

    /** Raster cloud quality. Shapes and optical properties live in CloudComponent and VolumeMaterial.
     * The model enums switch an improvement back to the previous behaviour, to compare them.
     */
    struct CloudsSettings {
        bool mEnabled{ true };
        bool mCastSurfaceShadows{ true };
        bool mDistanceFieldEnabled{ true };
        CloudTraceResolution mTraceResolution{ CloudTraceResolution::eHalf };
        core::f32 mLayerDistance{ 350.0f }; /**< Metres where the near layer ends ( eNearQuarter ). */

        // Ray marching.
        core::u32 mFieldResolution{ 128 };
        core::u32 mMaxSteps{ 192 };
        core::u32 mSunSteps{ 16 };
        core::f32 mStepLength{ 8.0f };
        core::f32 mMaxDistance{ 60000.0f };

        // Look.
        core::f32 mDetailStrength{ 1.0f };
        core::f32 mMultipleScattering{ 0.5f };
        core::f32 mAmbientIntensity{ 0.25f };

        core::f32 mHistoryWeight{ 0.9f };

        core::f32 mEdgeDarkening{ 0.4f };
        core::f32 mInnerGlow{ 0.5f };

        /**
         * How fast density rises from the edges, how flat the bases of sky layers are and how much
         * ambient light bases lose, each 0 to 1. At 0 they change nothing.
         */
        core::f32 mEdgeSharpness{ 0.3f };
        core::f32 mBaseFlatness{ 0.5f };
        core::f32 mBaseDarkness{ 0.3f };

        core::f32 mDetailMipBias{};
        core::f32 mAnimatedJitterDistance{ 250.0f };

        CloudsDebugView mDebugView{ CloudsDebugView::eLighting };

        CloudPhaseModel mPhaseModel{ CloudPhaseModel::eDroplet };
        CloudAmbientModel mAmbientModel{ CloudAmbientModel::eAtmosphere };
        CloudAerialModel mAerialModel{ CloudAerialModel::ePerSegment };
        CloudJitterModel mJitterModel{ CloudJitterModel::eBlueNoise };

        /**
         * 38f: metres per screen pixel below which near-camera detail fades in. At 1080p, 0.09
         * matches the previous 50 to 150 m fade.
         */
        core::f32 mNearDetailFootprint{ 0.09f };

        /** 38e: segments past this distance are twice as long; 0 turns the split off. */
        core::f32 mSplitDistance{};

        /**
         * 38a: texels per cascade side, and the half extent of the first cascade in metres; each
         * following cascade is four times larger.
         */
        core::u32 mShadowMapResolution{ 512 };
        core::f32 mShadowMapRange{ 2000.0f };

        auto operator==( const CloudsSettings & ) const -> bool = default;
    };

    /** Internal cloud flashes; time is scene volume time in seconds. */
    struct CloudLightningSettings {
        bool mEnabled{};
        bool mAutomatic{ true };

        // Bolts.
        bool mBoltsEnabled{ true };
        core::f32 mBoltLength{ 300.0f };
        core::f32 mBoltWidth{ 0.4f };
        core::u32 mBoltBranches{ 4 };

        // The flash.
        core::float3 mPosition{}; /**< Fractions of the cloud box, centred at zero. */
        core::float3 mColor{ 0.65f, 0.78f, 1.0f };
        core::f32 mIntensity{ 120.0f };
        core::f32 mRadius{ 1000.0f }; /**< World metres. */

        // Timing.
        core::f32 mInterval{ 6.0f };
        core::f32 mDuration{ 0.35f };
        core::u32 mSeed{ 17 };
    };

    /** A flash of lightning in a cloud, for shaders. */
    struct CloudLightningState {
        core::u32 mBoltSeed{};
        core::float4 mPositionRadius{};
        core::float4 mColorIntensity{};
    };

    /** What a local light in a cloud is. */
    enum class CloudLightType : core::u32 {
        eNone,
        ePoint,
        eSpot
    };

    /** A point or spot light lighting the clouds, mirrored by CloudLocalLight in Clouds_Lighting.slang. */
    struct CloudLocalLight {
        core::float4 mPositionRange{};
        core::float4 mDirectionOuter{};
        core::float4 mColorIntensity{};
        core::float4 mParameters{}; /**< Inner cone cosine, source radius. */
        core::uint4 mControl{};    /**< CloudLightType, casts mesh shadows, mesh-shadow record. */
    };

    /** A mesh shadow map for the clouds, laid out like ShadowRecord in ShadowMap_Helpers.slang. */
    struct CloudMeshShadow {
        // Cascades or cube faces.
        core::float4x4 mViewProjection[6]{};
        core::float4 mCascadeSplits{};

        core::float4 mPositionRange{};

        core::u32 mTextureIDs[6]{};
        core::u32 mFaceCount{};
        core::i32 mLightType{};
        core::float4 mBias{};
    };

    /** The shape of something that parts the clouds. */
    enum class CloudInteractionShape : core::u32 {
        eSphere,
        eBox,
        eCapsule,
        eConvexHull /**< 38j: the hull of the entity's mesh. */
    };

    /** A shape that carves density in world space; the authored field stays intact. Mirrored by
     * CloudInteractionRecord in Clouds_Density.slang.
     */
    struct CloudInteractionRecord {
        core::float4x4 mWorldToLocal{ 1.0f };
        core::float4 mParameters{}; /**< Shape, strength, feather in local units, hull plane count. */
        core::u64 mHullPlanes{};   /**< Address of the hull's planes ( xyz normal, w offset ). */
        core::uint2 mPadding{};
    };

    /** A piece of a lightning bolt. */
    struct CloudBoltSegment {
        core::float4 mStartWidth{};
        core::float4 mEndIntensity{};
        core::float4 mColor{};
    };

    // CloudRecord::mFlags.
    inline constexpr core::u32 kCloudCastsShadows{ 1u };
    inline constexpr core::u32 kCloudReceivesShadows{ 2u };
    inline constexpr core::u32 kCloudAuthoredVoxels{ 4u };

    /** One cloud, mirrored by CloudRecord in Clouds_Types.slang. */
    struct CloudRecord {
        core::float4x4 mWorldToLocal{ 1.0f };
        core::float4x4 mLocalToWorld{ 1.0f };
        core::float4 mExtinction{}; /**< rgb sigma_t per metre at density 1. */
        core::float4 mScattering{}; /**< rgb sigma_s; w legacy Henyey-Greenstein g. */
        core::float4 mExtent{};    /**< xyz box size in metres; w field guard in metric units. */
        core::float4 mWind{};      /**< xyz world velocity in m/s; w droplet diameter in micrometres. */

        core::f32 mDensity{};
        core::f32 mShapeFrequency{};
        core::f32 mErosionFrequency{};
        core::f32 mErosion{};

        core::f32 mCoverage{};
        core::f32 mDetailType{};
        core::f32 mDistanceScale{};
        core::f32 mProfileDepth{};

        core::float4 mWeather{};  /**< Weather frequency, coverage, type and height variation. */
        core::float4 mFormation{}; /**< Formation count, scale, variation; w cloud form. */

        core::float2 mShearAxis{ 1.0f, 0.0f };
        core::f32 mShear{};
        core::u32 mSeed{};

        core::u32 mShape{};
        core::u32 mModel{};
        core::u32 mFlags{};
        core::u32 mGridOffset{};

        core::uint3 mGridSize{};
        core::u32 mDistanceOffset{};

        core::u32 mFieldTexture{};
        core::u32 mLightTexture{};
        core::u32 mLocalLightTexture{};
        core::u32 mDistanceEnabled{};

        core::u32 mPathOffset{}; /**< First point in the path buffer. */
        core::u32 mPathCount{};
        core::f32 mPathWidth{}; /**< Metres from the polyline where density reaches zero. */
        core::u32 mPathPadding{};

        core::float4 mLightningPositionRadius{};
        core::float4 mLightningColorIntensity{};
        material::ColorGradientSettings mColorGradient{};
        material::MaterialGraphBinding mGraph{};
        core::uint4 mGraphSampler{};
    };

    /** The cloud shadow map record, first in the frame buffer so receivers load only it. */
    struct CloudShadowRecord {
        core::float4 mCascades[kCloudShadowCascades]{}; /**< xyz centre, w half extent in metres. */

        // Orientation of the light's view.
        core::float4 mRight{};
        core::float4 mUp{};
        core::float4 mToSun{};

        // Bindless descriptors.
        core::u32 mOpticalDepth{};
        core::u32 mDepth{};
        core::u32 mSampler{};

        core::u32 mEnabled{};
    };

    /** Per-frame cloud data, mirrored by CloudsFrameData in Clouds_Types.slang. */
    struct CloudsFrameData {
        CloudShadowRecord mShadow{};

        // The previous view, to reproject history.
        core::float4x4 mPreviousViewProjection{ 1.0f };
        core::float4 mCamera{};
        core::float4 mPreviousCamera{};

        core::float4 mBoundsMin{};
        core::float4 mBoundsMax{};

        core::float4 mSunDirection{};
        core::float4 mSunColor{};
        core::float4 mAmbientColor{};

        core::float2 mScreenSize{};
        core::float2 mTraceSize{};

        core::f32 mStepLength{};
        core::f32 mMaxDistance{};
        core::f32 mHistoryWeight{};
        core::f32 mMultipleScattering{};

        core::f32 mTime{};
        core::f32 mElapsed{};
        core::f32 mDetailStrength{};
        core::f32 mTransmittanceCutoff{};

        core::f32 mEdgeDarkening{};
        core::f32 mInnerGlow{};
        core::f32 mDetailMipBias{};
        core::f32 mAnimatedJitterDistance{};

        core::u32 mCloudCount{};
        core::u32 mFrameIndex{};
        core::u32 mHistoryValid{};
        core::u32 mDebugView{};

        core::uint3 mFieldSize{};
        core::u32 mSunSteps{};

        core::u32 mViewSteps{};
        core::u32 mResetLighting{};
        core::u32 mAtmosphereEnabled{};
        core::u32 mAerialEnabled{};

        core::u32 mLocalLightCount{};
        core::u32 mBoltCount{};
        core::u32 mInteractionCount{};
        core::u32 mCastSurfaceShadows{};

        core::u32 mDetailNoise{};
        core::u32 mShapeNoise{};
        core::u32 mWeatherMap{};
        core::u32 mClampSampler{};

        core::u32 mRepeatSampler{};
        core::u32 mNoiseSide{};
        core::u32 mNoiseMips{};
        core::u32 mPhaseModel{};

        core::u32 mAtmosphereTransmittance{};
        core::u32 mAerialRadiance{};
        core::u32 mAerialTransmittance{};
        core::u32 mAtmosphereSampler{};

        core::u32 mFogRadiance{};
        core::u32 mFogTransmittance{};
        core::u32 mFogSampler{};
        core::u32 mAmbientModel{};

        core::u32 mAerialModel{};
        core::u32 mJitterModel{};
        core::f32 mNearDetailFootprint{};
        core::f32 mSplitDistance{};

        // The near layer, when it is traced apart.
        core::float2 mNearTraceSize{};
        core::uint2 mNearSample{};

        core::f32 mLayerDistance{};
        core::f32 mEdgeSharpness{};
        core::f32 mBaseFlatness{};
        core::f32 mBaseDarkness{};

        // Buffer addresses.
        core::u64 mModels{};
        core::u64 mInteractions{};
        core::u64 mLocalLights{};
        core::u64 mMeshShadows{};
        core::u64 mBolts{};
        core::u64 mAtmosphere{};
        core::u64 mFogFrame{};
        core::u64 mDistanceFields{};
        core::u64 mTerrainGrids{};
        core::u64 mTerrainBounds{};
        core::u64 mAmbient{};
        core::u64 mPaths{}; /**< Cloud path points ( xyz in cloud-local units ), 38j. */
        core::u64 mBlueNoise{};
    };

    /** Sky and ground light for the ambient term, written on the GPU. */
    struct CloudAmbientLight {
        core::float4 mSky{};
        core::float4 mGround{};
    };

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CLOUDS_CLOUDS_HH
