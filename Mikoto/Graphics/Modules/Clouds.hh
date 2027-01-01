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

#ifndef MIKOTO_GRAPHICS_CLOUDS_HH
#define MIKOTO_GRAPHICS_CLOUDS_HH

#include <limits>

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>

#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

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

/**
 * The cloud shadow map: sun-space cascades of optical depth through the clouds, read by
 * every surface, fog and water receiver. A shared cloud shadow for surfaces and fog follows
 * Hillaire, "Physically Based Sky, Atmosphere and Cloud Rendering in Frostbite", SIGGRAPH 2016
 * Physically Based Shading course.
 * https://media.contentapi.ea.com/content/dam/eacom/frostbite/files/s2016_pbs_frostbite_sky_clouds.pdf
 */

namespace mikoto::graphics {

    // =================================================
    // What clouds are made of
    // =================================================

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
        core::u64 mPages{}; /**< not used here */
        core::u64 mPadding{};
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
        core::u32 mAerialModel{};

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
        core::u32 mAtmosphereSampler{};
        core::u32 mAmbientModel{};
        core::u32 mJitterModel{};

        core::f32 mNearDetailFootprint{};
        core::f32 mSplitDistance{};
        core::float2 mNearTraceSize{}; /**< of the near layer, when it is traced apart */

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

    // =================================================
    // Density
    // =================================================

    /** What each channel of an imported slice means. */
    enum class CloudSliceLayout : core::u32 {
        eProfileTypeDensity,       /**< Frostnova/Nubis modeling data: RGB. */
        eDistanceProfileTypeDensity /**< Cumulus NVDF: encoded distance, profile, type, density. */
    };

    /**
     * Empty channel names select profile/dimensional_profile, detail_type/detail,
     * and density_scale/density aliases. VDB import resolution is bounded to 1..256 per axis.
     * The editor imports an owned snapshot on a worker and installs it on the UI thread.
     */
    struct CloudVolumeImportSettings {
        eastl::string mProfileGrid{}, mDetailGrid{}, mDensityGrid{}; /**< Empty selects recognized channel names. */
        core::u32 mMaxResolution{ 256 };
        core::f32 mDetailType{ .75f }, mProfileDepth{ .08f };
        CloudSliceLayout mSliceLayout{ CloudSliceLayout::eProfileTypeDensity };
    };

    /**
     * The offline fluid solver advects temperature, vapour and liquid, with cooling,
     * condensation/evaporation, buoyancy, vorticity, pressure projection and wind shear.
     * This is a bounded shape-authoring approximation, not calibrated meteorology.
     * References: GPU Gems 3 chapter 30 and Stam's stable-fluids solver:
     * https://developer.nvidia.com/gpugems/gpugems3/part-v-physics-simulation/chapter-30-real-time-simulation-and-rendering-3d-fluids
     * https://www.dgp.toronto.edu/public_user/stam/reality/Research/pdf/GDC03.pdf
     */
    struct CloudDensityBakeDescription {
        // Size of the simulation.
        core::u32 mResolution{ 48 };
        core::u32 mSteps{ 48 };
        core::u32 mSeed{ 17 };

        // Forces and thermodynamics.
        core::f32 mBuoyancy{ 1.1f };
        core::f32 mVorticity{ 0.6f };
        core::f32 mHumidity{ 0.75f };
        core::f32 mCooling{ 0.35f };
        core::f32 mCondensation{ 1.0f };
        core::f32 mEvaporation{ 0.1f };
        core::f32 mWindShear{ 0.8f };

        core::u32 mPressureIterations{ 48 };

        // Shape of the result.
        CloudForm mCloudForm{ CloudForm::eCumulus };
        core::f32 mDetailType{ 0.75f };
        core::f32 mProfileDepth{ 0.08f };

        auto operator==( const CloudDensityBakeDescription & ) const -> bool = default;
    };

    /** The grid that a cloud's authoring turned into. */
    struct CloudDensityBake {
        core::uint3 mDimensions{};
        eastl::vector<core::f32> mDensity{};
        CloudForm mCloudForm{ CloudForm::eCumulus };
        eastl::vector<CloudVoxel> mVoxels{};
    };

    /** What a layer's density is made from. */
    enum class CloudLayerSource : core::u32 {
        eFluid,
        eEllipsoid,
        eBox,
        eGrid,
        eMesh,
        ePointCloud,
    };
    /** How a layer joins those below. */
    enum class CloudLayerOperation : core::u32 {
        eUnion,
        eSubtract,
        eIntersect,
        eReplace,
    };

    /** One layer of a cloud: where its density comes from and how it joins the layers below. */
    struct CloudAuthoringLayer {
        bool mEnabled{ true };

        /** Where the layer comes from, and how it joins those below. */
        CloudLayerSource mSource{ CloudLayerSource::eFluid };
        CloudLayerOperation mOperation{ CloudLayerOperation::eUnion };

        // Placement.
        core::float3 mOffset{}; /**< Fractions of the output box, centered at zero. */
        core::float3 mScale{ 1.0f };
        core::float3 mRotation{}; /**< Euler degrees. */

        // Shape.
        core::f32 mOpacity{ 1.0f };
        core::f32 mErosion{};
        core::f32 mSoftness{ 0.15f };

        // Sources: points, a file or a baked fluid.
        core::f32 mPointRadius{ 0.035f }; /**< Fraction of the source bounding box. */
        CloudVolumeImportSettings mImport{};
        eastl::string mAssetPath{}; /**< Absolute in memory, material-relative on disk. */
        CloudDensityBakeDescription mFluid{};
    };

    /**
     * Layers compose in stack order: Union, Subtract, Intersect or Replace.
     * Offset/scale use fractions of the output box; rotation uses Euler degrees.
     * Opacity, erosion and softness apply to normalized masks before rebuilding the
     * final profile. Direct VDB import preserves coefficients better than Boolean masks.
     * Domain proportions retain thickness in thin sky layers. A larger box at unchanged
     * resolution reduces shape precision: runtime fields are dense, finite voxel grids.
     * Repeated fluid descriptions share their simulation during composition. Workers
     * own inputs; install results on the editor thread and save to retain recipe + grid.
     */
    struct CloudAuthoringDescription {
        core::u32 mResolution{ 64 }; /**< Legacy cubic resolution when dimensions are zero. */
        core::uint3 mDimensions{};
        core::float3 mDomainAspect{ 1.0f }; /**< World proportions; normalized to the shortest axis. */
        core::f32 mProfileDepth{ 0.08f };
        eastl::vector<CloudAuthoringLayer> mLayers{};
    };

    /** The density of one layer. */
    struct CloudLayerGrid {
        core::uint3 mDimensions{};
        eastl::vector<CloudVoxel> mVoxels{};
    };

    /** Offline shape authoring: advect velocity/density, project pressure and
     * retain independent profile, detail-type and density-scale fields. It owns no scene, GPU or material resources.
     * Call from an authoring task, then install the result on the editor thread.
     */
    class CloudDensityBaker final {
    public:
        /** Editable sky layout built from reused, transformed fluid formations. */
        MKT_NODISCARD static auto CreateCumulusSkyRecipe() -> CloudAuthoringDescription;

        /** Composite transformed layers, then rebuild the final dimensional profile.
         * Grid entries correspond to recipe layers; callers load imported assets.
         * The worker owns all inputs and never changes live material/scene objects.
         */
        MKT_NODISCARD static auto Compose( const CloudAuthoringDescription &description,
            const eastl::vector<CloudLayerGrid> &grids ) -> CloudDensityBake;

        /** CPU voxelization of normalized source geometry. Triangle meshes must
         * be closed; point clouds are splatted using the normalized radius.
         */
        /**
         * Closed meshes use BVH ray parity; open planes are not solids. Point sources
         * are splatted using normalized radius. The geometry budget is two million
         * vertices/triangles, with bounded 16..256-axis output (at most 16M voxels).
         */
        MKT_NODISCARD static auto Voxelize( const eastl::vector<core::float3> &positions,
            const eastl::vector<core::u32> &indices, core::uint3 dimensions, core::f32 pointRadius,
            core::f32 detailType, core::f32 profileDepth ) -> CloudLayerGrid;

        /** Build a distance-derived profile while retaining independent density.
         * Empty cells remain empty; profile depth is in normalized grid units.
         */
        /**
         * Scalar imports derive their envelope from occupied support using separable
         * Euclidean distance transforms to occupied/empty voxel centres. A half-voxel
         * surface adjustment and analytic box boundary define the sampled envelope.
         * The profile ramp is relative to the shortest physical extent, preserving
         * non-uniform sky-layer thickness. Empty support stays empty; supplied authored
         * profiles are preserved instead of reconstructed.
         * https://cs.brown.edu/people/pfelzens/papers/dt-final.pdf
         */
        MKT_NODISCARD static auto BuildVolume( core::uint3 dimensions, const eastl::vector<core::f32> &density,
            core::f32 detailType = 0.75f, core::f32 profileDepth = 0.08f,
            core::float3 aspect = core::float3{ 1.0f } ) -> eastl::vector<CloudVoxel>;

        MKT_NODISCARD static auto Bake( const CloudDensityBakeDescription &description ) -> CloudDensityBake;
    };

    // =================================================
    // Files
    // =================================================

    /** Owns sampled voxels, source-space bounds and a density restoration factor. */
    struct CloudImportedVolume {
        CloudLayerGrid mGrid{};
        /** Source bounds describe voxel spacing; runtime placement is independent. */
        core::float3 mWorldMinimum{};
        core::float3 mWorldMaximum{ 1 };
        core::f32 mDensityMultiplier{ 1 }; /**< Restores density values above the normalized voxel range. */
    };

    /** Where the values of a VDB file are, in its own space. */
    struct VdbExtent {
        core::float3 mMinimum{};
        core::float3 mMaximum{};
        core::f32 mVoxelSize{};              /**< the finest channel's */
        eastl::vector<core::f32> mPeaks{};   /**< the highest value of each channel */
        bool mIsEmpty{ true };
    };

    /** A box of voxels to fill from a VDB file. */
    struct VdbSampling {
        core::float3 mOrigin{}; /**< the middle of the first voxel, in the file's space */
        core::float3 mStepX{};  /**< from one voxel to the next along each side of the box */
        core::float3 mStepY{};
        core::float3 mStepZ{};
        core::uint3 mSize{};
    };

    /**
     * CPU authoring interchange; imported grids retain no VDB trees or file storage.
     * VDB operations require MIKOTO_ENABLE_OPENVDB (cloud-authoring); TGA import does not.
     * @see https://www.openvdb.org/documentation/doxygen/codeExamples.html
     */
    class CloudVolumeIO final {
    public:
        /**
         * Returns all VDB grid names from metadata without loading voxel trees.
         * @throws If OpenVDB is disabled or the file cannot be read.
         */
        MKT_NODISCARD static auto ListVdbGrids( const filesystem::Path &path ) -> eastl::vector<eastl::string>;

        /**
         * Resamples float/double fog channels into a shared Y-up world-space grid.
         * Preserves aspect ratio and channel transforms; density is required when no profile grid is found.
         * @param settings Channel selection and maximum per-axis resolution (1..256).
         * @return Owned voxels, source bounds and a multiplier restoring normalized density.
         * @throws On read errors, missing required channels, level sets, non-affine transforms or disabled OpenVDB.
         */
        MKT_NODISCARD static auto ImportVdb( const filesystem::Path &path, const CloudVolumeImportSettings &settings = {} ) -> CloudImportedVolume;

        /** @throws As ImportVdb does. A file without any values is empty, not an error. */
        MKT_NODISCARD static auto GetVdbExtent( const filesystem::Path &path, const eastl::vector<eastl::string> &grids ) -> VdbExtent;

        /** The channels' values at the voxels of a box, x fastest, then y; not below 0. @throws As ImportVdb does. */
        MKT_NODISCARD static auto SampleVdb( const filesystem::Path &path, const eastl::vector<eastl::string> &grids, const VdbSampling &sampling ) -> eastl::vector<eastl::vector<core::f32>>;

        /**
         * Imports matching numbered TGA siblings of path in numeric order, without gamma conversion.
         * settings.mSliceLayout selects RGB profile/type/density or RGBA distance/profile/type/density; distance is discarded.
         * Image X/Y map to volume X/Y, respecting TGA orientation; slice order maps to Z.
         * @return Owned voxels with unit spacing and bounds [0, dimensions].
         * @throws On unreadable slices, duplicate/missing indices, invalid layouts or dimensions beyond settings.mMaxResolution.
         */
        MKT_NODISCARD static auto ImportSlices( const filesystem::Path &path, const CloudVolumeImportSettings &settings = {} ) -> CloudImportedVolume;

        /**
         * Writes dimensional_profile, detail_type and density_scale as float fog grids.
         * Uses volume bounds for physical spacing/origin and restores density with mDensityMultiplier.
         * @throws If OpenVDB is disabled or the destination cannot be written.
         */
        static auto ExportVdb( const filesystem::Path &path, const CloudImportedVolume &volume ) -> void;
    };

    // =================================================
    // Light
    // =================================================

    /**
     * Mesh shadow maps for the clouds: one 1024-square map per cloud for the sun, six 256-square
     * faces per point light and one per spot light. At eight clouds and lights that is about
     * 44 MiB of depth.
     */
    inline constexpr core::u32 kCloudSunMapSize{ 1024 };
    inline constexpr core::u32 kCloudLocalMapSize{ 256 };
    inline constexpr core::u32 kCloudCubeFaces{ 6 };

    /** The sun map keeps two texels of border, so filtering at the cloud's edge stays inside it. */
    inline constexpr core::u32 kCloudSunMapBorder{ 4 };

    /** Below this the sun is treated as straight up, and the light basis picks another up vector. */
    inline constexpr core::f32 kCloudVerticalCosine{ 0.99f };

    inline auto GetCloudLightUp( const core::float3 &forward ) -> core::float3 {
        return glm::abs( forward.y ) > kCloudVerticalCosine ? core::float3{ 0, 0, 1 } : core::float3{ 0, 1, 0 };
    }

    /** The eight corners of the unit box at ±0.5. */
    inline auto GetCloudBoxCorner( core::u32 corner ) -> core::float4 {
        return core::float4{ corner & 1 ? 0.5f : -0.5f, corner & 2 ? 0.5f : -0.5f, corner & 4 ? 0.5f : -0.5f, 1.0f };
    }

    /** An orthographic sun view around one cloud box, reaching upstream by upstreamDistance so
     * mesh casters off camera still shadow it. The centre snaps to whole texels, so the map does
     * not shimmer as the cloud drifts.
     */
    inline auto BuildCloudSunShadow( const core::float4x4 &cloud, core::float3 toSun, core::u32 resolution, core::f32 upstreamDistance ) -> core::float4x4 {
        using namespace core;

        toSun = glm::normalize( toSun );
        const auto view{ glm::lookAtRH( float3{}, -toSun, GetCloudLightUp( toSun ) ) * glm::translate( float4x4{ 1 }, -float3{ cloud[3] } ) };

        float3 minimum{ std::numeric_limits<f32>::max() };
        float3 maximum{ std::numeric_limits<f32>::lowest() };

        for ( u32 corner{}; corner < 8; ++corner ) {
            const float3 point{ view * cloud * GetCloudBoxCorner( corner ) };
            minimum = glm::min( minimum, point );
            maximum = glm::max( maximum, point );
        }

        const float2 span{ glm::max( float2{ maximum - minimum }, float2{ 1.0f } ) };
        const float2 texel{ span / f32( resolution - kCloudSunMapBorder ) };
        const float2 center{ glm::round( float2{ minimum + maximum } * 0.5f / texel ) * texel };
        const float2 half{ texel * f32( resolution ) * 0.5f };

        return glm::orthoRH_ZO( center.x - half.x, center.x + half.x, center.y - half.y, center.y + half.y,
                   -maximum.z - glm::max( upstreamDistance, 1.0f ), -minimum.z + 1.0f ) * view;
    }

    /** Local light maps cover range / 1000 to range: the near plane keeps depth precision. */
    inline constexpr core::f32 kCloudLocalNearFraction{ 0.001f };
    inline constexpr core::f32 kCloudMinimumLocalNear{ 0.001f };
    inline constexpr core::f32 kCloudMinimumLocalRange{ 0.02f };
    inline constexpr core::f32 kCloudMinimumConeCosine{ 0.001f };
    inline constexpr core::f32 kCloudMaximumConeCosine{ 0.99999f };

    /** One face of a point light's cube ( face 0..5 along ±x, ±y, ±z ), or a spot light's cone. */
    inline auto BuildCloudLocalShadow( core::float3 position, core::float3 direction, core::f32 range, core::f32 outerCosine,
        core::u32 face, bool point ) -> core::float4x4 {
        using namespace core;

        constexpr eastl::array<float3, kCloudCubeFaces> kDirections{ float3{ 1, 0, 0 }, float3{ -1, 0, 0 }, float3{ 0, 1, 0 },
            float3{ 0, -1, 0 }, float3{ 0, 0, 1 }, float3{ 0, 0, -1 } };
        constexpr eastl::array<float3, kCloudCubeFaces> kUps{ float3{ 0, -1, 0 }, float3{ 0, -1, 0 }, float3{ 0, 0, 1 },
            float3{ 0, 0, -1 }, float3{ 0, -1, 0 }, float3{ 0, -1, 0 } };

        const float3 forward{ point ? kDirections[face] : glm::normalize( direction ) };
        const float3 up{ point ? kUps[face] : GetCloudLightUp( forward ) };
        const f32 angle{ point ? glm::radians( 90.0f ) : 2.0f * glm::acos( glm::clamp( outerCosine, kCloudMinimumConeCosine, kCloudMaximumConeCosine ) ) };

        return glm::perspectiveRH_ZO( angle, 1.0f, glm::max( range * kCloudLocalNearFraction, kCloudMinimumLocalNear ), glm::max( range, kCloudMinimumLocalRange ) ) *
               glm::lookAtRH( float3{}, forward, up ) * glm::translate( float4x4{ 1 }, -position );
    }

    /**
     * Bolt shape: a 24-segment trunk falling one bolt length, then up to eight branches of eight
     * segments each, starting in its upper middle. Radiance follows the flash envelope only, so
     * the topology stays fixed within one flash.
     */
    inline constexpr core::u32 kCloudBoltTrunkSegments{ 24 };
    inline constexpr core::u32 kCloudBoltMaxBranches{ 8 };
    inline constexpr core::u32 kCloudBoltBranchSegments{ 8 };
    inline constexpr core::u32 kCloudBoltBranchFirstRoot{ 3 };
    inline constexpr core::u32 kCloudBoltBranchRootRange{ 15 };
    inline constexpr core::f32 kCloudBoltTrunkEnergy{ 40.0f };
    inline constexpr core::f32 kCloudBoltBranchEnergy{ 16.0f };
    inline constexpr core::f32 kCloudBoltTrunkTaper{ 0.45f };
    inline constexpr core::f32 kCloudBoltBranchWidth{ 0.45f };
    inline constexpr core::f32 kCloudBoltDrift{ 0.3f };
    inline constexpr core::f32 kCloudBoltJitter{ 0.035f };
    inline constexpr core::f32 kCloudBoltVerticalJitter{ 0.35f };
    inline constexpr core::f32 kCloudBoltBranchStep{ 0.025f };
    inline constexpr core::f32 kCloudBoltBranchJitter{ 0.012f };
    inline constexpr core::f32 kCloudBoltMinimumSegment{ 0.001f };
    inline constexpr core::float2 kCloudBoltLengthRange{ 1.0f, 10000.0f };
    inline constexpr core::float2 kCloudBoltWidthRange{ 0.01f, 20.0f };

    /** Seeded, branching ribbons for one flash. An artistic discharge model, not an electrical simulation. */
    inline auto BuildCloudBolt( const CloudLightningSettings &settings, const CloudLightningState &state, eastl::vector<CloudBoltSegment> &segments ) -> void {
        using namespace core;

        if ( !settings.mBoltsEnabled || state.mColorIntensity.w <= 0 || segments.size() >= kMaxCloudBoltSegments ) {
            return;
        }

        // lowbias32 over a golden-ratio Weyl sequence: a cheap, well-mixed random stream.
        u32 seed{ state.mBoltSeed };
        const auto random{ [&]() -> f32 {
            seed += 0x9e3779b9u;
            u32 x{ seed };
            x ^= x >> 16;
            x *= 0x7feb352du;
            x ^= x >> 15;
            x *= 0x846ca68bu;
            x ^= x >> 16;

            return f32( x >> 8 ) / 16777216.0f;
        } };

        const auto append{ [&]( float3 start, float3 end, f32 width, f32 energy ) {
            if ( segments.size() < kMaxCloudBoltSegments && glm::length( end - start ) > kCloudBoltMinimumSegment ) {
                segments.push_back( { float4{ start, width }, float4{ end, state.mColorIntensity.w * energy }, float4{ settings.mColor, 1 } } );
            }
        } };

        const f32 length{ glm::clamp( settings.mBoltLength, kCloudBoltLengthRange.x, kCloudBoltLengthRange.y ) };
        const f32 width{ glm::clamp( settings.mBoltWidth, kCloudBoltWidthRange.x, kCloudBoltWidthRange.y ) };
        const float3 origin{ state.mPositionRadius };
        const float3 drift{ random() - 0.5f, 0, random() - 0.5f };

        eastl::array<float3, kCloudBoltTrunkSegments + 1> trunk{};
        trunk[0] = origin;

        for ( u32 i{ 1 }; i <= kCloudBoltTrunkSegments; ++i ) {
            const f32 t{ f32( i ) / kCloudBoltTrunkSegments };
            const float3 jitter{ random() - 0.5f, ( random() - 0.5f ) * kCloudBoltVerticalJitter, random() - 0.5f };
            trunk[i] = origin + length * ( float3{ drift.x * t * kCloudBoltDrift, -t, drift.z * t * kCloudBoltDrift } + jitter * kCloudBoltJitter );
            append( trunk[i - 1], trunk[i], width * ( 1 - kCloudBoltTrunkTaper * t ), kCloudBoltTrunkEnergy );
        }

        for ( u32 branch{}; branch < glm::min( settings.mBoltBranches, kCloudBoltMaxBranches ); ++branch ) {
            float3 start{ trunk[kCloudBoltBranchFirstRoot + u32( random() * kCloudBoltBranchRootRange )] };
            const float3 forward{ glm::normalize( float3{ ( random() - 0.5f ) * 2, -0.5f - random(), ( random() - 0.5f ) * 2 } ) };

            for ( u32 i{}; i < kCloudBoltBranchSegments; ++i ) {
                const float3 jitter{ random() - 0.5f, random() - 0.5f, random() - 0.5f };
                const float3 end{ start + length * ( forward * kCloudBoltBranchStep + jitter * kCloudBoltBranchJitter ) };
                append( start, end, width * kCloudBoltBranchWidth * ( 1 - f32( i ) / ( kCloudBoltBranchSegments + 1 ) ), kCloudBoltBranchEnergy );
                start = end;
            }
        }
    }

    // =================================================
    // Shadows
    // =================================================

    /** Each cascade covers four times the half extent of the one before. */
    inline constexpr core::f32 kCloudShadowCascadeScale{ 4.0f };

    /** A cascade re-centres once the camera is a quarter of its half extent away. */
    inline constexpr core::f32 kCloudShadowRecentre{ 0.25f };

    /** The sun-space axes: mToSun towards the sun, mRight and mUp across it. */
    inline auto BuildCloudShadowBasis( core::float3 toSun ) -> CloudShadowRecord {
        using namespace core;

        toSun = glm::normalize( toSun );
        const float3 right{ glm::normalize( glm::cross( GetCloudLightUp( toSun ), toSun ) ) };
        const float3 up{ glm::cross( toSun, right ) };

        return CloudShadowRecord{
            .mRight = float4{ right, 0 },
            .mUp = float4{ up, 0 },
            .mToSun = float4{ toSun, 0 },
        };
    }

    inline auto GetCloudShadowHalfExtent( core::f32 range, core::u32 cascade ) -> core::f32 {
        return glm::max( range, 1.0f ) * glm::pow( kCloudShadowCascadeScale, core::as<core::f32>( cascade ) );
    }

    /** A cascade centre at a point, snapped to whole texels in the sun's plane so shadows do not
     * shimmer as it moves. Along the sun direction the position does not move the texels.
     */
    inline auto SnapCloudShadowCenter( const CloudShadowRecord &basis, const core::float3 &point, core::f32 halfExtent, core::u32 resolution ) -> core::float3 {
        using namespace core;

        const float3 right{ basis.mRight };
        const float3 up{ basis.mUp };
        const float3 toSun{ basis.mToSun };
        const f32 texel{ 2 * halfExtent / f32( glm::max( resolution, 1u ) ) };
        const float2 planar{ glm::round( float2{ glm::dot( point, right ), glm::dot( point, up ) } / texel ) * texel };

        return right * planar.x + up * planar.y + toSun * glm::dot( point, toSun );
    }

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_CLOUDS_HH
