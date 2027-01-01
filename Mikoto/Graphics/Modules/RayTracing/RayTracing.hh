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

#ifndef MIKOTO_GRAPHICS_RAY_TRACING_HH
#define MIKOTO_GRAPHICS_RAY_TRACING_HH

#include <ankerl/unordered_dense.h>

#include <glm/glm.hpp>

#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/unordered_map.h>
#include <EASTL/vector.h>

#include <Assets/Image.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Graphics/Core/Light.hh>
#include <Graphics/Core/MeshRenderData.hh>
#include <Graphics/Modules/Geometry/VirtualMesh.hh>

#include <Material/SurfaceMaterial.hh>

#include <Rhi/AccelerationStructure.hh>
#include <Rhi/Texture.hh>

namespace mikoto::graphics {

    // =================================================
    // Settings and numbers
    // =================================================

    /** Where the light comes from that bounced off other things before it reached a surface. Saved by number. */
    enum class IndirectLighting : core::u8 {
        eEnvironment,  /**< the sky and reflection probes */
        eProbeVolumes, /**< baked beforehand ( ProbeVolumeComponent ), on every device */
        eRayTraced,    /**< live, where the GPU Device traces rays */
    };

    /** How finely ray-traced indirect light is gathered. Reflections follow. Saved by number. */
    enum class IndirectLightingQuality : core::u8 {
        eFast,     /**< from a volume of light around the camera ( AmbientLightModule ), no rays for pixels */
        eBalanced, /**< one pixel of four, the rest from their neighbors */
        eBest,     /**< every pixel */
    };

    /** What resamples the real-time mode's indirect light: nothing, the first bounce ( ReSTIR GI ), or whole paths ( ReSTIR PT ). */
    enum class RestirIndirectMode : core::u8 {
        eOff,
        eFirstBounce,
        ePaths,
    };

    /** How many pixels get a path in each frame while a denoiser with a memory gathers them ( base/SparsePaths.slang ). */
    enum class PathDensity : core::u8 {
        eFull,
        eThreeQuarters,
        eHalf,
    };

    /** How many samples a frame takes: a fixed number, or what a frame time leaves room for. */
    enum class PathSampleBudget : core::u8 {
        eFixed,
        eInteractive,
        eBalanced,
        eQuality,
        eMaxQuality,
    };

    /** The GPU frame time, in milliseconds, an automatic budget fills: 60, 30, 15 and 4 frames per second. */
    MKT_NODISCARD constexpr auto GetPathFrameBudget( const PathSampleBudget budget ) -> core::f64 {
        constexpr core::f64 kMillisecondsPerSecond{ 1000.0 };
        switch ( budget ) {
            case PathSampleBudget::eInteractive: return kMillisecondsPerSecond / 60.0;
            case PathSampleBudget::eBalanced: return kMillisecondsPerSecond / 30.0;
            case PathSampleBudget::eQuality: return kMillisecondsPerSecond / 15.0;
            case PathSampleBudget::eMaxQuality: return kMillisecondsPerSecond / 4.0;
            default: return 0.0;
        }
    }

    /** Transport options shared by the hybrid renderer and full path tracer. */
    enum class PathFireflyClamp : core::u32 {
        eOff,
        eUser, /**< at RayTracingConfiguration::mFireflyClampNits */
        eAuto, /**< at kAutoFireflyClampRatio times the pixel's running mean */
    };

    /** Auto clamp: a sample may be this many times brighter than its pixel's mean. */
    inline constexpr core::f32 kAutoFireflyClampRatio{ 32.0f };
    /** Caustics off: the roughness floor after a rough bounce. */
    inline constexpr core::f32 kCausticsOffRoughness{ 0.3f };
    inline constexpr core::f32 kMinFireflyClampNits{ 1.0f };
    /** Adaptive sampling's relative standard error: from near-reference to visibly noisy. */
    inline constexpr core::f32 kMinAdaptiveSamplingThreshold{ 0.001f };
    inline constexpr core::f32 kMaxAdaptiveSamplingThreshold{ 0.5f };

    /** Which effects are ray traced, and how many samples they take. */
    struct RayTracingConfiguration {
        static constexpr core::u32 kMaxPathSamplesPerFrame{ 1024 };
        static constexpr core::u32 kMaxShadowSamplesPerFrame{ 16 };

        bool mPathTracingEnabled{};

        bool mReflectionsEnabled{};
        bool mAmbientOcclusionEnabled{};

        bool mUseCosineWeightedAoSampling{ true };
        core::u32 mAoSamplesPerFrame{ 2 };
        core::f32 mAoMaxDistance{}; /**< Zero selects PBRT's unlimited-distance default. */

        core::u32 mShadowSamplesPerFrame{ 1 };

        /**
         * With ray-traced shadows: a pixel tries a few lamps, reuses what its neighbors and the last frames found, and
         * traces one ray, however many lamps there are ( ReSTIR DI ). Needs ray queries and a denoiser with a memory.
         */
        bool mSampledLampsEnabled{};
        core::u32 mReflectionMaxBounces{ 4 };

        /** Chosen for a project; only its quality is the player's choice ( QualityDescription::mIndirectQuality ). */
        IndirectLighting mIndirectLighting{ IndirectLighting::eEnvironment };

        /** Shared indirect sampling budget for hybrid reflections and diffuse GI. */
        core::u32 mRayGiSamplesPerFrame{ 1 };
        core::u32 mRayGiMaxBounces{ 2 };

        /**
         * Interactive defaults, as vk_gltf_renderer's ( numSamples 1, maxDepth 5 ): more samples
         * accumulate over frames, and Russian roulette ends most paths well before the cap.
         * https://github.com/nvpro-samples/vk_gltf_renderer/blob/main/shaders/shaderio.h
         */
        core::u32 mPathSamplesPerFrame{ 1 };
        PathSampleBudget mPathSampleBudget{ PathSampleBudget::eFixed }; /**< automatic budgets ignore mPathSamplesPerFrame */
        PathDensity mPathDensity{ PathDensity::eFull };              /**< counts where a frame takes one sample per pixel */
        core::u32 mPathMaxBounces{ 5 };
        core::u32 mPathMaxSamples{ 4096 };

        /**
         * Path tracing carries four sampled wavelengths instead of RGB ( PBRT chapter 4 ). Hybrid
         * lighting stays RGB; the film converts back to linear RGB before tone mapping and denoising.
         */
        bool mSpectralRenderingEnabled{};

        /**
         * Traces with shaders compiled for the features the scene uses ( kPathFeature* ) instead of all there are, as
         * vk_gltf_renderer's "Optimize Shader": they are ready sooner and run faster.
         */
        bool mShaderSpecializationEnabled{ true };

        /**
         * Traces the path loop in a compute shader with inline ray queries ( RayQuery ) instead of a
         * ray-tracing pipeline, where the device has ray queries. Same image; which is faster depends
         * on the GPU and the scene: hit shaders and reordering against no shader table or recursion.
         */
        bool mRayQueryComputeEnabled{};

        /**
         * Shades with Adobe's openpbr-bsdf instead of Mikoto's OpenPBR BSDF: an editor check that the
         * two agree ( pbrt/OpenPbrOracle.slang ). RGB surface lobes only; not saved with the project.
         */
        bool mOpenPbrOracleEnabled{};

        /**
         * Path tracing also accumulates first-hit AOVs ( albedos, normal, depth ) for reference renders
         * to save beside the beauty. Set by the reference render; not saved with the project.
         */
        bool mPathAovsEnabled{};

        /**
         * The picture starts over with every change. Otherwise, where the scene only gets finer ( clusters and textures
         * that arrive ), the new detail fades into what is there. Set by renders to a file; not saved with the project.
         */
        bool mStartsOver{};

        /**
         * Offline polish ( PathTracing_Pixel.slang ). The firefly clamp caps a camera sample's luminance:
         * at mFireflyClampNits, or at a multiple of its pixel's running mean. Caustics off regularizes
         * paths: after a rough bounce every surface is at least kCausticsOffRoughness rough. Adaptive
         * sampling stops a pixel once its relative standard error is under the threshold.
         */
        PathFireflyClamp mFireflyClamp{ PathFireflyClamp::eOff };
        core::f32 mFireflyClampNits{ 100000.0f };
        bool mCausticsEnabled{ true };
        bool mAdaptiveSamplingEnabled{};
        core::f32 mAdaptiveSamplingThreshold{ 0.02f };

        /**
         * An infinite ground plane at mShadowCatcherHeight ( world y ) that only catches shadows: camera
         * rays see the background through it, darkened where the scene shadows it ( product shots ).
         */
        bool mShadowCatcherEnabled{};
        core::f32 mShadowCatcherHeight{};

        /**
         * ReSTIR for the real-time mode ( Restir_Comp, RestirPT_Comp ): the camera path's first surface
         * draws its direct light ( DI ) and its indirect light, either the first bounce ( GI ) or whole
         * paths ( PT ), from reservoirs reused over neighbours and frames. It feeds DLSS RR only, and
         * needs ray queries; reference accumulation stays unbiased without it.
         */
        bool mRestirDirectEnabled{};
        RestirIndirectMode mRestirIndirectMode{};

        /**
         * Paths seen through a denoiser end in a world-space cache of bounced light ( RadianceCache_Comp )
         * after a bounce wide enough, so indirect light needs fewer bounces and has less noise. Same
         * requirements as ReSTIR. Raster's ray-traced indirect light always uses it.
         */
        bool mRadianceCacheEnabled{};

        /**
         * Path guiding for reference accumulation ( PathGuiding_Comp ): rough bounces also draw from
         * a directional histogram per voxel, learned from the render's own paths. Unbiased; it helps
         * where light arrives through small openings, and costs time per bounce.
         */
        bool mPathGuidingEnabled{};

        /**
         * Rays meet dense meshes as clusters, with about the detail the picture shows, instead of a mesh of their own.
         * Only where VirtualRayGeometry::IsSupported.
         */
        bool mClustersEnabled{};

        /** Changes build only the part of the scene around them. Only where RayScenePartitions::IsSupported. */
        bool mPartitionsEnabled{};

        /** Hair is made of tubes instead of crossed strips. Only where RayTracingModule::CanTraceTubes. */
        bool mHairTubesEnabled{};

        auto Sanitize() -> void;
    };

    /** What a view traces: the configuration, with what its quality decides. */
    struct RayTracingSetup : RayTracingConfiguration {
        bool mShadowsEnabled{};
        IndirectLightingQuality mIndirectQuality{ IndirectLightingQuality::eBalanced };

        /** Whether raster traces rays for diffuse indirect light at each pixel. */
        MKT_NODISCARD auto TracesIndirectLight() const -> bool;

        /** Whether lamps are sampled, where the device and the denoiser can. */
        MKT_NODISCARD auto SamplesLamps() const -> bool;
    };

    inline constexpr core::u64 kRevisionHashSeed{ 1469598103934665603ull };
    inline constexpr core::u64 kRevisionHashPrime{ 1099511628211ull };

    inline constexpr core::u32 kTriangleIndexCount{ 3 };
    inline constexpr core::usize kPositionStreamStride{ 3 * sizeof( core::f32 ) };// Packed by MeshRenderData.
    inline constexpr core::u32 kInstanceTransformRows{ 3 };
    inline constexpr core::u32 kInstanceTransformColumns{ 4 };
    inline constexpr core::i32 kInvalidTextureIndex{ -1 };
    inline constexpr core::u32 kRayHitPayloadBytes{ 20 };// Hit in PathTracing_Common.slang.
    inline constexpr core::u32 kOcclusionHistoryLimit{ 4096 };
    inline constexpr core::u32 kHybridHistoryLimit{ 256 };
    /** Half-resolution indirect light: pixels per pixel of it and axis. */
    inline constexpr core::u32 kIndirectScale{ 2 };

    /**
     * Shape streams in MeshStream order (position, normal, colour, UV0, UV1), stored as
     * float3, float3, float4, float2 and float2 per vertex like the raster arena.
     */
    inline constexpr core::u32 kRayStreamCount{ 5 };
    inline constexpr eastl::array<core::u32, kRayStreamCount> kRayStreamStrides{ 12, 12, 16, 8, 8 };

    // InstanceRecord::mFlags; mirror PathTracing_Common.slang. Without the arena bit the
    // shape lives in the ray-traced buffers packed on the CPU. With the deformed bit its
    // positions and normals come from the GPU-deformed buffer ( float4 each ) instead;
    // indices, colours and UVs still come from the arena, or from the packed buffers for a
    // surface. A surface ( terrain, water ) also takes its colour from the deformed buffer.
    inline constexpr core::u32 kRayInstanceArenaBit{ 1u << 0 };
    inline constexpr core::u32 kRayInstanceDeformedBit{ 1u << 1 };
    inline constexpr core::u32 kRayInstanceSurfaceBit{ 1u << 2 };
    /** Made of the clusters of a virtual mesh ( VirtualRayGeometry ), whose number stands for the first index. */
    inline constexpr core::u32 kRayInstanceClusterBit{ 1u << 3 };
    /** Strands of hair as tubes instead of strips ( rhi::AccelStructureCreateDescription::mIsTubes ). */
    inline constexpr core::u32 kRayInstanceTubeBit{ 1u << 4 };

    /**
     * The TLAS mask of what only casts shadows: shadow rays meet every instance, the others those with the lowest
     * bit ( RAY_VISIBLE_INSTANCES ).
     */
    inline constexpr core::u8 kRayShadowOnlyMask{ 0xFE };

    // Bottom-level build sources, selected by FGAccelerationGeometry::mSource.
    inline constexpr core::u32 kRayPackedSource{ 0 };
    inline constexpr core::u32 kRayArenaSource{ 1 };
    inline constexpr core::u32 kRayDeformedSource{ 2 };// deformed positions, arena indices
    inline constexpr core::u32 kRaySurfaceSource{ 3 }; // deformed positions, packed indices
    inline constexpr core::u32 kRaySourceCount{ 4 };
    inline constexpr core::u32 kRayDeformedStride{ 16 };// float4 per deformed position or normal

    /**
     * A deformed arena shape keeps three float4 blocks per vertex: position, normal and previous
     * position. A surface adds a fourth, its colour, since no arena stream holds it.
     */
    inline constexpr core::u32 kRayDeformedBlocks{ 3 };
    inline constexpr core::u32 kRaySurfaceBlocks{ 4 };

    /**
     * The sky's importance table ( pbrt/InfiniteLights.slang ): cells per side of the equal-area
     * square, and its floats: cells, per-row CDFs, row integrals, the marginal CDF and the integral.
     */
    inline constexpr core::u32 kEnvironmentDistributionSize{ 128 };
    inline constexpr core::u32 kEnvironmentDistributionFloats{ kEnvironmentDistributionSize * kEnvironmentDistributionSize +
        kEnvironmentDistributionSize * ( kEnvironmentDistributionSize + 1 ) + kEnvironmentDistributionSize + ( kEnvironmentDistributionSize + 1 ) + 1 };

    /**
     * After the table, the same buffer holds the media around the camera: a count and a stack of
     * material indices ( kPathMediumStackCapacity in PathTracing_Constants.slang ).
     */
    inline constexpr core::u32 kRayMediumStackCapacity{ 8 };
    inline constexpr core::u32 kCameraMediaWords{ 1 + kRayMediumStackCapacity };

    /**
     * FrameConstants::mOptions.z; mirror PathTracing_Common.slang without
     * changing the frame-buffer layout shared by every ray-generation variant.
     */
    inline constexpr core::u32 kHybridReflectionsOption{ 1u << 0 };
    inline constexpr core::u32 kHybridGiOption{ 1u << 1 };
    inline constexpr core::u32 kHybridShadowHistoryOption{ 1u << 2 };
    inline constexpr core::u32 kHybridWithoutSunsOption{ 1u << 3 };

    /**
     * Features of the shaders that trace, mirrored by kPathFeature* in PathTracing_Constants.slang: they are
     * compiled with those a scene's materials, surfaces and view use ( RenderGraphKey::mPathFeatures ). The low bits
     * are OpenPBR's lobes ( material::kOpenPbrFeature* ), so a material's features pass straight
     * through; the high bits are surfaces, the view and Mikoto's extensions.
     */
    inline constexpr core::u32 kPathFeatureMetal{ material::kOpenPbrFeatureMetal };
    inline constexpr core::u32 kPathFeatureTransmission{ material::kOpenPbrFeatureTransmission };
    inline constexpr core::u32 kPathFeatureSubsurface{ material::kOpenPbrFeatureSubsurface };
    inline constexpr core::u32 kPathFeatureCoat{ material::kOpenPbrFeatureCoat };
    inline constexpr core::u32 kPathFeatureFuzz{ material::kOpenPbrFeatureFuzz };
    inline constexpr core::u32 kPathFeatureThinFilm{ material::kOpenPbrFeatureThinFilm };
    inline constexpr core::u32 kPathFeatureEmission{ material::kOpenPbrFeatureEmission };
    inline constexpr core::u32 kPathFeatureAnisotropy{ material::kOpenPbrFeatureAnisotropy };
    inline constexpr core::u32 kPathFeatureDispersion{ material::kOpenPbrFeatureDispersion };
    inline constexpr core::u32 kPathFeatureThinWalled{ material::kOpenPbrFeatureThinWalled };
    inline constexpr core::u32 kPathFeatureCutout{ material::kOpenPbrFeatureCutout };
    inline constexpr core::u32 kPathFeatureHair{ 1u << 16 };
    inline constexpr core::u32 kPathFeatureTerrain{ 1u << 17 };
    inline constexpr core::u32 kPathFeatureMaterialGraph{ 1u << 18 };
    inline constexpr core::u32 kPathFeatureVolumes{ 1u << 19 };
    inline constexpr core::u32 kPathFeatureAtmosphere{ 1u << 20 };
    inline constexpr core::u32 kPathFeatureDiffuseRoughness{ 1u << 21 };// EON diffuse ( base_diffuse_roughness )
    inline constexpr core::u32 kPathFeatureMeasuredConductor{ 1u << 22 };// material::MeasuredConductor
    inline constexpr core::u32 kPathFeatureWater{ 1u << 23 };
    inline constexpr core::u32 kPathFeatureWeather{ 1u << 24 };
    inline constexpr core::u32 kPathFeatureDrawn{ 1u << 25 };     // the anime, toon and cell looks
    inline constexpr core::u32 kPathFeatureBehindHair{ 1u << 26 };// brows and eyes that show through drawn hair
    inline constexpr core::u32 kPathFeaturesAll{ ~0u };

    /** Which shaders a view traces with. */
    enum class PathShaderState : core::u8 {
        eUniversal,   /**< with every feature compiled */
        eBuilding,    /**< those for the scene are being built, and it is drawn without rays meanwhile */
        eSpecialized, /**< for the features of its scene */
        eFailed,      /**< they could not be built: the scene is drawn without rays */
    };

    /**
     * Path tracing reads the material record every renderer shares. Its texture
     * indices address this scene's texture list until the frame resolves them.
     */
    using Material = MeshMaterialInfo;

    /** A light as ray-tracing shaders read it. */
    struct Light {
        core::float4 mPositionType{};
        core::float4 mDirectionRadius{};
        core::float4 mColorIntensity{};
        core::float4 mSpot{}; /**< Cone cosines (xy), emitting sphere radius / solar half-angle in radians (z). */
        core::float4 mProfileNadir{};  // an IES profile's photometric axis ( xyz )
        /**
         * Its zero horizontal angle ( xyz ). w holds bits: while the scene is collected, one plus the
         * profile's index in SceneInputs::mLightProfiles; once packed, its byte offset in the scene data.
         */
        core::float4 mProfileTangent{};
    };

    /** A rectangle that gives off light. */
    struct RectangleEmitter {
        eastl::array<core::float3, 4> mCorners{};
        core::float3 mNormal{};
        core::float3 mRadiance{};
        bool mTwoSided{};
    };

    /** CPU snapshot used to detect scene changes and pack the GPU scene records. */
    struct MeshInstance {
        Material mMaterial{};
        core::u64 mShapeRevision{};

        MeshRenderDataHandle mMesh{};
        core::float4x4 mTransform{ 1.0f };
        eastl::vector<core::float4x4> mPalette{};

        // Wind.
        core::float4 mFoliageMotion{};
        core::float4 mFoliageShape{};
        core::float4 mFoliageWind{};

        material::SurfaceMaterialHandle mMaterialSource{};

        core::u32 mSlot{ ~0u }; /**< raster instance slot, for GPU deformation */
        core::u32 mRasterInstance{}; /**< that slot + 1 of an anime face, for its head; 0 for others */
        core::u32 mDecalLayers{}; /**< the decal layers it receives ( scene::kDecalLayer* ) */

        // Its clusters.
        core::u32 mVirtualMesh{ kVirtualNoIndex };
        core::u64 mVirtualSerial{};

        bool mMeshEmitter{};
        bool mDeformed{};   /**< skinned, wind-blown or displaced */
        bool mGpuDeformed{}; /**< deformed on the GPU from the raster scene; otherwise the CPU packs its posed shape */
        bool mFoliage{};    /**< wind moves it every frame */
        bool mShadowOnly{}; /**< only shadow rays meet it ( MeshComponent::IsShadowOnly ) */
    };

    /**
     * Surfaces whose shape the GPU writes into the deformed buffer: a terrain's grid
     * ( TerrainModule ) and, later, a water surface's displaced grid.
     */
    enum class RaySurfaceKind : core::u32 {
        eTerrain,
        eWater,
        eGrass, /**< mColumns vertices per blade strip, mRows blade slots */
        eHair, /**< DOTS ( RTXCR ): two crossed strips per traced strand, mColumns = 2 ( P - 1 ) + 1 vertices each, mRows strips */
    };

    /**
     * InstanceRecord::mSurface of a surface instance: its kind in the high byte, and the index of
     * its record in that kind's own buffer ( terrain: TerrainModuleInfo::mSurfaces ) below.
     */
    inline constexpr core::u32 kRaySurfaceKindShift{ 24 };
    inline constexpr core::u32 kRaySurfaceRecordMask{ ( 1u << kRaySurfaceKindShift ) - 1u };

    /**
     * CPU snapshot of one traced surface: a regular grid of columns x rows vertices, placed
     * by mTransform. Its UVs and indices are static; positions, normals and colours are
     * written on the GPU from the surface's own source.
     */
    struct SurfaceInstance {
        Material mMaterial{};
        core::float4x4 mTransform{ 1.0f };

        core::float3 mMinimum{}; /**< local bounds */
        core::float3 mMaximum{};

        core::u32 mEntity{};    /**< entt id of the owning entity */
        core::u32 mRecord{};    /**< index of its record in the kind's buffer */

        core::u32 mColumns{};
        core::u32 mRows{};
        RaySurfaceKind mKind{};
        bool mHasHoles{}; /**< rays pass where the surface is open ( landscape holes ) */
        bool mIsTubes{};  /**< hair: a row per strand and a column per point, instead of strips */
    };

    /** The addresses of everything ray-tracing shaders read about a scene. */
    struct SceneInputs {
        // Material graphs.
        eastl::vector<const material::MaterialGraphProgram*> mGraphPrograms{};
        ankerl::unordered_dense::map<const material::SurfaceMaterial*, core::u32> mGraphIndices{};

        eastl::vector<Light> mLights{};
        eastl::vector<const IesProfile *> mLightProfiles{}; /**< referenced by Light::mProfileTangent.w */

        eastl::vector<const MeshInstance *> mMeshes{}; /**< only while the scene is packed */
        eastl::vector<SurfaceInstance> mSurfaces{};

        eastl::vector<rhi::TextureHandle> mTextures{};
        eastl::vector<RectangleEmitter> mRectangleEmitters{};

        ankerl::unordered_dense::map<const rhi::ITexture *, core::i32> mTextureIndices{};

        core::i32 mEnvironmentIndex{ kInvalidTextureIndex };
        core::u32 mEnvironmentFaceBase{};
        core::u64 mHash{ kRevisionHashSeed };
        core::u64 mTopologyHash{ kRevisionHashSeed };
        core::u64 mLightingHash{ kRevisionHashSeed };

        bool mCubeEnvironment{};

        /** Material references use these local indices until the frame resolves descriptors. */
        MKT_NODISCARD auto AddTexture( const rhi::TextureHandle &texture ) -> core::i32 {
            if ( !texture || texture->GetDimension() != rhi::TextureDimension::eTexture2D ) {
                return kInvalidTextureIndex;
            }

            const auto [slot, added]{ mTextureIndices.try_emplace( texture.GetPtr(), core::as<core::i32>( mTextures.size() ) ) };

            if ( added ) {
                mTextures.push_back( texture );
            }

            return slot->second;
        }
    };

    // =================================================
    // A tree of lights
    // =================================================

    /** A light's bounds for importance sampling ( PBRT v4 12.6.1, LightBounds ): where it is, its
     *  power phi, and the cones that bound its emission. Every point of the light emits around
     *  directions within mCosThetaO of mDirection, and each such direction spreads over a further
     *  mCosThetaE ( a diffuse surface: theta_e = pi / 2 ). */
    struct LightBounds {
        core::float3 mMinimum{};
        core::float3 mMaximum{};

        core::f32 mPhi{};

        // Cone its normals and emission stay in.
        core::float3 mDirection{ 0.0f, 0.0f, 1.0f };
        core::f32 mCosThetaO{ 1.0f };
        core::f32 mCosThetaE{ 1.0f };

        bool mTwoSided{};
    };

    /**
     * Mirrors LightTreeNode in pbrt/LightSampler.slang ( PBRT's LightBVHNode with CompactLightBounds,
     * 12.6.3 ): power, child or light, octahedral direction, quantized cone cosines and bounds.
     */
    struct LightTreeNode {
        core::f32 mPhi{};
        core::u32 mChildOrLight{};  /**< kLightTreeLeafBit | payload, or the second child's index */
        core::u32 mDirection{};     /**< octahedral, 16 bits per coordinate */
        core::u32 mCosines{};       /**< cos theta_o ( bits 0-14 ), cos theta_e ( 15-29 ), two-sided ( 30 ) */
        core::u32 mBounds[3]{};     /**< 16-bit minimum and maximum per axis, relative to the tree's bounds */
        core::u32 mPadding{};
    };

    /** Mirrors LightTreeHeader in pbrt/LightSampler.slang; the nodes follow it. */
    struct LightTreeHeader {
        core::float3 mMinimum{};
        core::u32 mNodeCount{};
        core::float3 mMaximum{};
        core::u32 mPadding{};
    };

    inline constexpr core::u32 kLightTreeLeafBit{ 1u << 31 };

    /**
     * The path tracer's leaf payloads: an emissive triangle's EmitterRecord index with this bit, a
     * point or spot light's LightRecord index without it ( pbrt/LightSampler.slang ).
     */
    inline constexpr core::u32 kLightTreeEmitterBit{ 1u << 30 };

    /** Bit trails record the child taken at each level in one bit, so a tree is at most this deep. */
    inline constexpr core::u32 kMaxLightTreeDepth{ 32 };

    /** A tree over the lights, so that a path picks those that matter where it is. */
    struct LightTree {
        LightTreeHeader mHeader{};
        eastl::vector<LightTreeNode> mNodes{};
        eastl::vector<core::u32> mBitTrails{}; /**< per input light, in input order */
    };

    /** Builds PBRT's light BVH ( BVHLightSampler, 12.6.3 ) over lights with positive power. A leaf
     *  stores the light's payload ( below kLightTreeLeafBit ). A light's bit trail holds, from the
     *  root down, a one wherever it lies under the second child. */
    MKT_NODISCARD auto BuildLightTree( eastl::span<const LightBounds> lights, eastl::span<const core::u32> payloads ) -> LightTree;

    // =================================================
    // Opacity of triangles
    // =================================================

    /**
     * What decides an alpha-tested surface's coverage in the path tracer ( IntersectSurface in
     * PathTracing_Surface ): geometry_opacity times the base colour's alpha and the vertex colour's,
     * rejected below the cutoff ( mask ) or stochastically ( blend ).
     */
    struct OpacityMicromapInputs {
        // The triangles.
        eastl::span<const core::float2> mUvs{};   /**< Per vertex: the base colour's UV set, untransformed. */
        eastl::span<const core::float4> mColors{}; /**< Per vertex: alpha scales coverage. Empty: one. */
        eastl::span<const core::u32> mIndices{};  /**< Triangles, in the bottom level's order. */

        // The alpha to test.
        const asset::Image *mImage{};             /**< The base colour's image ( mip zero ); null: untextured. */
        core::float4 mUvTransform{ 1.0f, 1.0f, 0.0f, 0.0f }; /**< The material's: uv * xy + zw. */
        eastl::array<core::float4, 2> mTextureTransform{ core::float4{ 1.0f, 0.0f, 0.0f, 0.0f }, core::float4{ 0.0f, 1.0f, 0.0f, 0.0f } };

        core::f32 mOpacity{ 1.0f };
        core::f32 mCutoff{};
        bool mBlend{}; /**< Blend rejects only where coverage is zero; mask below the cutoff. */
    };

    /**
     * A two-state micromap that marks transparent only the micro-triangles no hit can be
     * accepted on: every texel a bilinear lookup inside them could read, widened by a margin for
     * the coarser mips ray cones sample, stays rejected. Everything else is opaque, as the
     * triangle was without a micromap, so the image does not change; traversal only skips the
     * transparent parts instead of retracing them.
     *
     * Micro-triangles follow the bird curve of VK_EXT_opacity_micromap and DXR 1.2. Empty when no
     * triangle has a transparent part, or the image cannot be read on the CPU.
     */
    MKT_NODISCARD auto BakeOpacityMicromap( const OpacityMicromapInputs &inputs ) -> eastl::optional<rhi::OpacityMicromapCreateDescription>;

    // =================================================
    // Its making in the background
    // =================================================

    /** A cut-out surface to bake. Holds copies, so its mesh and material may go meanwhile. */
    struct OpacityMicromapRequest {
        core::u64 mKey{};
        filesystem::Path mImagePath{}; /**< The base colour's image; empty: untextured. */

        eastl::vector<core::float2> mUvs{};
        eastl::vector<core::float4> mColors{};
        eastl::vector<core::u32> mIndices{};

        OpacityMicromapInputs mInputs{}; /**< Everything but the arrays and the image. */
    };

    /** What a bake found: empty when the surface has nothing transparent, or its image cannot be read. */
    struct OpacityMicromapResult {
        core::u64 mKey{};
        eastl::optional<rhi::OpacityMicromapCreateDescription> mMicromap{};
    };

    /**
     * Bakes opacity micromaps on the workers.
     *
     * Surfaces that share an image are baked by one job, which decodes it once and lets it go
     * again. Used from one thread.
     */
    class OpacityMicromapQueue final {
    public:
        /** Takes a surface. Nothing starts before Submit. */
        auto Add( OpacityMicromapRequest request ) -> void;

        /** Starts what was added. */
        auto Submit() -> void;

        /** Returns the results once every bake is done, and forgets them; nothing before that. */
        MKT_NODISCARD auto TakeResults() -> eastl::vector<OpacityMicromapResult>;

    private:
        // [Internal types]
        struct Batch;

    private:
        eastl::unordered_map<eastl::string, eastl::vector<OpacityMicromapRequest>> mAdded{};

        // Shared with the jobs, which may outlive the world.
        eastl::shared_ptr<Batch> mRunning{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_RAY_TRACING_HH
