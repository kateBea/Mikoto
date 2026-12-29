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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_RAY_TRACING_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_RAY_TRACING_MODULE_HH

#include <limits>

#include <ankerl/unordered_dense.h>
#include <entt/entity/entity.hpp>

#include <EASTL/array.h>
#include <EASTL/hash_map.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/ReferenceCounted.hh>
#include <Core/Types.hh>

#include <Material/SurfaceMaterial.hh>
#include <Renderer/Core/MaterialGraphPayload.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/TextureRequestModule.hh>
#include <Renderer/ForwardRenderer/Passes/OpenPbrTablesModule.hh>
#include <Renderer/ForwardRenderer/Passes/ReferenceCaptureModule.hh>
#include <Renderer/ForwardRenderer/Passes/SpectrumModule.hh>
#include <Renderer/Denoising/Denoiser.hh>
#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/RayTracing/LightTree.hh>
#include <Renderer/RayTracing/OpacityMicromapQueue.hh>
#include <Renderer/RayTracing/RayTracing.hh>

#include <Scene/Camera.hh>
#include <Scene/Components/EnvironmentComponents.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    /** The radiance cache's buffers, for whoever looks into it ( base/RadianceCache.slang ). */
    struct RadianceCacheBuffers {
        FGBufferHandle mFrame{};
        FGBufferHandle mKeys{};
        FGBufferHandle mEntries{};
    };

    /** What ray tracing made in the graph. */
    struct RayTracingInfo {
        // The denoisers' frame ( DenoiserModule ); empty handles without a denoiser.
        DenoiserSignals mSignals{};
        DenoiserGuides mGuides{};
        FGTextureHandle mLightChange{}; /**< where light changed; empty without ray queries */

        /** Each pixel's first surface; empty handles unless the trace pass writes them ( TracePassOptions::mAovs ). */
        PathAovs mAovs{};

        // Results.
        FGTextureHandle mDirect{};
        FGTextureHandle mIndirect{};
        FGTextureHandle mTracedIndirect{}; /**< the same before it is spread over every pixel ( RegisterUpscalePass ) */
        FGTextureHandle mAmbientOcclusion{};
        RadianceCacheBuffers mRadianceCache{}; /**< empty handles without a cache */

        // Which effects run.
        bool mAmbientOcclusionEnabled{};
        bool mShadowsEnabled{};
        bool mIsDirectWithoutSuns{}; /**< mDirect holds lamps alone; the suns' shadows are traced apart ( SunShadowModule ) */
        bool mAreLampsSampled{};      /**< the light of lamps is part of mIndirect, and direct light is empty */
        bool mReflectionsEnabled{};
        bool mGlobalIlluminationEnabled{};
        bool mTraceOutputsReady{};

        // What rays meet.
        VirtualRayStatistics mClusters{};          /**< zeros while they meet none */
        RayScenePartitionStatistics mPartitions{}; /**< zeros while the scene is built as a whole */
    };

    /** The size of ray-traced indirect light over a picture of the given size. */
    MKT_NODISCARD auto GetIndirectDimensions( core::uint2 dimensions, bool halfResolution ) -> core::uint2;

    class GeometryModule;
    class TerrainModule;
    class WaterSimulationModule;
    class GrassModule;
    class HairModule;
    class WorldRenderState;
    struct ProbeVolumeBake;
    struct SunShadowInfo;

    /** Current world tracing geometry. Previous rendered poses and camera-dependent
     * histories remain in RayTracingModule, so skipped views retain their own history.
     */
    struct WorldRayTracingData {
        WorldRayTracingData();

        /**
         * One TLAS instance. Mirrors InstanceRecord in PathTracing_Common.slang.
         * Shading transforms the shape's object-space vertices with these rows,
         * so moving an object rewrites this record and the TLAS, not its vertices.
         * The streams live in the raster arena (kRayInstanceArenaBit) or in the
         * shape buffers packed here; either way indices are shape-local.
         */
        struct Instance {
            eastl::array<core::float4, 3> mObjectToWorld{}; /**< row-major 3x4 */
            eastl::array<core::float4, 3> mWorldToObject{}; /**< row-major 3x4 */

            core::u32 mMaterial{};

            // Its geometry.
            core::u32 mTriangleOffset{}; /**< global id of primitive 0 (the TLAS InstanceID) */
            core::u32 mFirstIndex{};    /**< shape's first index in its index buffer */
            core::u32 mFlags{};
            eastl::array<core::u32, kRayStreamCount> mStreams{}; /**< byte offset of each stream */

            core::u32 mHistoryVertex{}; /**< first previous-position slot of a packed shape */

            core::u32 mSurface{};      /**< surface kind and record ( kRaySurfaceKindShift ), for surface instances; drawn faces: raster's instance + 1 */
            core::u32 mDecalLayers{};  /**< the decal layers it receives ( scene::kDecalLayer* ) */
        };

        /**
         * A shape the CPU has to deform (skinning, wind, displacement) or build (emitter
         * quads), packed once and shared by every instance with the same shape revision.
         * mStreams are byte offsets into mAttributes; indices are 0-based.
         */
        struct CachedMeshGeometry {
            core::u64 mHash{};

            // Streams.
            eastl::vector<core::ubyte> mAttributes{};
            eastl::array<core::u32, kRayStreamCount> mStreams{};
            eastl::vector<core::u32> mIndices{};

            core::u32 mVertexCount{};

            core::float3 mMinimum{};
            core::float3 mMaximum{};
        };

        /**
         * A packed shape's position stream, in packing order. Previous-pose history
         * keeps one float4 per packed vertex in the same order.
         */
        struct PackedShape {
            core::u32 mPositionOffset{};
            core::u32 mVertexCount{};
        };

        /**
         * An instance deformed on the GPU from the raster scene ( skinning, displacement, wind ).
         * Its region of the deformed buffer holds, per vertex, float4 rows of
         *
         *   [ current object-space positions ][ normals ][ previous positions ]
         *
         * RayTracing_Deform rewrites it when the slot's inputs change; the previous rows keep
         * the pose before, so motion history needs no CPU copy.
         */
        struct DeformedShape {
            core::u32 mSlot{};       /**< raster instance slot */

            // Its vertices.
            core::u32 mRegion{};     /**< first float4 of the region */
            core::u32 mVertexCount{};
            core::u32 mMesh{};       /**< index into GeometryData::mMeshes ( its BLAS ) */

            core::u64 mRevision{};   /**< BLAS identity of the current contents */
            core::u64 mInputs{};     /**< deformation revision and transform last written */

            bool mFoliage{};         /**< wind moves it every frame */
            bool mSettle{};          /**< rewritten last frame: one more pass brings the previous rows level */

            MKT_NODISCARD auto SameRegion( const DeformedShape &other ) const -> bool {
                return mSlot == other.mSlot && mRegion == other.mRegion && mVertexCount == other.mVertexCount;
            }
        };

        /**
         * A traced surface's region of the deformed buffer: kRaySurfaceBlocks float4 blocks of
         * mColumns x mRows vertices, written by RayTracing_Surfaces from the surface's source.
         */
        struct SurfaceShape {
            core::u32 mEntity{};
            core::u32 mRecord{}; /**< its record in the kind's buffer ( SurfaceInstance::mRecord ) */

            // Its vertices, a grid of rows and columns.
            core::u32 mRegion{}; /**< first float4 of the region */
            core::u32 mColumns{};
            core::u32 mRows{};
            core::u32 mMesh{};  /**< index into GeometryData::mMeshes ( its BLAS ) */

            RaySurfaceKind mKind{};
            bool mIsTubes{}; /**< hair: a row per strand and a column per point, with its radius */

            core::u64 mRevision{}; /**< BLAS identity of the current contents */
            core::u64 mInputs{};  /**< source revision last written */

            bool mSettle{};       /**< rewritten last frame: one more pass brings the previous rows level */

            MKT_NODISCARD auto SameRegion( const SurfaceShape &other ) const -> bool {
                return mEntity == other.mEntity && mRecord == other.mRecord && mKind == other.mKind && mRegion == other.mRegion &&
                       mColumns == other.mColumns && mRows == other.mRows && mIsTubes == other.mIsTubes;
            }

            MKT_NODISCARD auto GetVertexCount() const -> core::u32 {
                return mColumns * mRows;
            }
        };

        /** An instance made of a virtual mesh's clusters. */
        struct ClusterInstance {
            core::u32 mMesh{}; /**< index into GeometryData::mMeshes */
            core::u32 mVirtualMesh{};
            core::u64 mSerial{};

            // How much detail it needs.
            core::float3 mCenter{};
            core::f32 mRadius{};
            core::f32 mScale{ 1.0f }; /**< its largest */
        };

        /** A world's meshes as rays see them. */
        struct GeometryData {
            // Shapes whose vertices never change.
            eastl::vector<core::ubyte> mAttributes{};
            eastl::vector<core::u32> mIndices{};
            eastl::vector<PackedShape> mPackedShapes{};
            core::u32 mPackedVertexCount{};

            // Shapes rewritten when they move.
            eastl::vector<DeformedShape> mDeformedShapes{};
            eastl::vector<SurfaceShape> mSurfaceShapes{};
            eastl::vector<ClusterInstance> mClusterInstances{};
            core::u32 mDeformedFloat4s{};

            eastl::vector<Instance> mInstances{};

            eastl::vector<core::ubyte> mSceneData{};
            eastl::vector<material::MaterialGraphProgram> mGraphPrograms{};
            eastl::vector<rhi::TextureHandle> mTextures{};
            eastl::vector<material::SurfaceMaterialHandle> mMaterialSources{}; /**< of the scene's first materials, the meshes' */

            eastl::vector<FGAccelerationGeometry> mMeshes{};

            core::float3 mWorldMinimum{ std::numeric_limits<core::f32>::max() };
            core::float3 mWorldMaximum{ std::numeric_limits<core::f32>::lowest() };

            core::u32 mTriangleCount{}; /**< global triangle ids handed out so far */
            core::u32 mLightTree{}; /**< byte offset of the LightTreeHeader in mSceneData; zero without bounded lights */
            core::u32 mLightCount{};
            core::u32 mPathFeatures{}; /**< kPathFeature* its materials and surfaces use */
            bool mHasLamps{};          /**< point or spot lights */
        };

        // Mirrors EmitterRecord; padded to 32 bytes to keep the following records aligned.
        struct Emitter {
            core::u32 mTriangle{};// global triangle id (instance triangle offset + primitive)
            core::f32 mArea{};
            core::u32 mInstance{};
            core::u32 mBitTrail{};// the emitter's path through the light tree
            core::u32 mPadding[4]{};
        };

        /** Lamps, and the triangles that give light, as a path picks from them. */
        struct LightSources {
            core::u64 mHash{};
            eastl::vector<Emitter> mEmitters{};
            LightTree mTree{};
        };

        GeometryData mPackedScene{};
        eastl::hash_map<core::u64, CachedMeshGeometry> mPackedMeshCache{};

        // Sorting a glowing character's triangles takes longer than a frame, so they stay while other things move.
        LightSources mLightSources{};
        bool mAreEmittersSampled{}; /**< a view's rays pick glowing triangles; kept once needed */

        /**
         * Alpha-tested instances' micromaps by GetOpacityMicromapKey; an empty handle while the bake
         * runs, and where it found nothing to drop, so it is not baked again.
         */
        eastl::hash_map<core::u64, rhi::OpacityMicromapHandle> mOpacityMicromaps{};
        OpacityMicromapQueue mOpacityMicromapQueue{};

        // What each step was last done for.
        core::u64 mPackedSceneHash{};
        core::u64 mGeometryRevision{};
        core::u64 mUploadedRevision{};
        core::u64 mBuiltRevision{};

        // Deformed shapes.
        core::u64 mDeformedRevisions{}; /**< hands out BLAS identities for rewritten deformed shapes */
        core::u32 mDeformSettle{};     /**< runs after the last change, so previous rows catch up */
        bool mDeformedValid{};         /**< the deformed buffer holds the current packed layout */
        bool mSurfacesValid{};         /**< its surface regions do too */

        core::u64 mClusterRevision{}; /**< VirtualRayGeometry::GetRevision that the scene was built with */
        core::u64 mClusterChanges{};  /**< counts the builds that put other clusters into the scene */
        bool mHasPartitions{};        /**< how the scene was built */

        // Storage, shared by the world's views.
        eastl::shared_ptr<FGSharedBufferStorage> mAttributes{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mDeformed{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mIndices{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedAccelerationStorage> mAcceleration{ eastl::make_shared<FGSharedAccelerationStorage>() };
    };

    /** Lays a shape's streams out as the raster arena does, so shaders read both the same way. */
    auto BuildShapeStreams( WorldRayTracingData::CachedMeshGeometry &shape, eastl::span<const core::float3> positions,
        eastl::span<const core::float3> normals, eastl::span<const core::float4> colors,
        eastl::span<const core::float2> uv0, eastl::span<const core::float2> uv1 ) -> void;

    // Shared transport for hybrid lighting and the full path-tracing view.
    // GPU resources and descriptor ownership belong to the frame graph.
    /** What shape the trace pass takes; each choice builds other pipelines, so it is part of the graph key. */
    struct TracePassOptions {
        bool mPathTracing{};
        bool mAtmosphere{ true };
        bool mRayQueryCompute{}; /**< compute with inline ray queries ( PathTracing_RayGen.slang, MKT_PATH_COMPUTE ) */
        bool mOpenPbrOracle{};  /**< Adobe's BSDF in place of Mikoto's ( pbrt/OpenPbrOracle.slang ) */
        bool mAovs{};           /**< writes each pixel's first surface, for reference renders ( RenderPathAovs ) */
        bool mAdaptiveSampling{}; /**< path tracing keeps per-pixel statistics and stops converged pixels */
        bool mOcclusion{};        /**< ambient occlusion is traced beside the light */
        core::u32 mFeatures{ kPathFeaturesAll }; /**< kPathFeature* that are compiled */
    };

    /** How many samples per pixel a picture that builds up over frames has. */
    struct SampleProgress {
        core::u32 mSamples{}; /**< zero when it does not build up */
        core::u32 mLimit{};   /**< it is finished with this many */
        core::u64 mRevision{}; /**< changes whenever it starts over */
    };

    /** Keeps the ray-tracing scene up to date, and traces shadows, reflections, light and occlusion. */
    class RayTracingModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Ray tracing" };

        explicit RayTracingModule( rhi::RenderResolution resolution = rhi::RenderResolution::e1080P );
        explicit RayTracingModule( core::uint2 dimensions );

        /** Register in this order so trace consumers see uploaded scene data and a built TLAS. */
        auto RegisterUploadPass( FrameGraph &graph ) -> void;
        auto RegisterBuildPass( FrameGraph &graph ) -> void;
        auto RegisterFramePass( FrameGraph &graph ) -> void;
        auto RegisterTracePass( FrameGraph &graph, const TracePassOptions &options = {} ) -> void;
        auto RegisterHistoryPass( FrameGraph &graph ) -> void;
        /** Spreads half-resolution indirect light over the picture, after the denoiser. */
        auto RegisterUpscalePass( FrameGraph &graph ) -> void;

        /** Refresh view constants and invalidate the packed scene only when its inputs change. */
        auto Prepare( const scene::World *scene, const scene::Camera *camera, const RayTracingConfiguration &settings,
            rhi::TextureHandle environment, float environmentScale ) -> void;

        auto SetMeshesVisible( bool visible ) -> void;

        /** Builds the scene for other passes that trace it, also when this module traces nothing. */
        auto SetSceneRequired( bool required ) -> void { mIsSceneRequired = required; }
        /** Static meshes are traced from this module's arenas instead of a CPU copy. */
        auto SetGeometryManager( GeometryModule &geometry ) -> void;
        /** Terrains are traced from the grid this module generates on the GPU. */
        auto SetTerrain( const TerrainModule *terrain ) -> void;
        /** Finite water planes are traced from the surfaces this module simulates. */
        auto SetWater( const WaterSimulationModule *water ) -> void;
        /** Near grass blades are traced from the blades this module generates each frame. */
        auto SetGrass( const GrassModule *grass ) -> void;
        /** Whether hair can be made of tubes on this device. */
        MKT_NODISCARD static auto CanTraceTubes() -> bool;

        /** Strand hair is traced from the world's simulated strands ( HairWorld ). */
        auto SetHair( const HairModule *hair ) -> void;
        auto SetAmbientOcclusionDebug( bool enabled ) -> void;
        auto SetBackground( SceneBackgroundType type, core::f32 blur ) -> void;
        auto SetEnvironmentFaces( const eastl::array<rhi::TextureHandle, 6> &textures ) -> void;
        auto SetAtmosphere( const AtmosphereData *data, const eastl::array<rhi::TextureHandle, 3> &textures ) -> void;

        /** This frame's fog and cloud volumes ( VolumeModule ), a feature of the specialized path tracer. */
        auto SetVolumeCount( core::u32 count ) -> void;

        /** ReSTIR DI, GI and PT for the real-time mode ( RenderGraphKey ), set before the frame pass registers. */
        auto SetRestirEnabled( bool direct, bool indirect, bool paths ) -> void;

        /** Hybrid reflections and global illumination take one pixel of four. Set before the frame pass registers. */
        auto SetHalfResolutionIndirect( bool enabled ) -> void;

        /** The radiance cache ( RenderGraphKey::mRadianceCache ), set before the frame pass registers. */
        auto SetRadianceCacheEnabled( bool enabled ) -> void;

        /** Path guiding for reference accumulation ( RenderGraphKey::mPathGuiding ), set before the frame pass registers. */
        auto SetPathGuidingEnabled( bool enabled ) -> void;

        /** Fills the volume of light around the camera ( AmbientLightModule ). Needs ray queries and the radiance cache;
         *  set before the frame pass registers. */
        auto SetAmbientVolumeEnabled( bool enabled ) -> void;

        /** Bakes the probes of the world's volumes ( ProbeVolumeWorld ). Needs ray queries; set before the frame pass
         *  registers. */
        auto SetProbeBakeEnabled( bool enabled ) -> void;

        /** Finds where light changed, for denoisers with a memory. Needs ray queries; set before the frame pass registers. */
        auto SetLightChangeEnabled( bool enabled ) -> void;

        /** Camera motion blur ( ViewInputs::mShutterOpen ): the camera where the shutter opens, or
         *  null. Read by the next PrepareView; the camera is not kept. */
        auto SetShutterOpen( const scene::Camera *camera ) -> void;

        /** The distance in focus this frame ( CameraFocusTracker ), for the path tracer's lens. */
        auto SetFocusDistance( core::f32 meters ) -> void;

        /** What the picture is multiplied by before tone mapping: unlit surfaces follow it. */
        auto SetExposure( core::f32 exposure ) -> void;

        /** Where the raster surfaces that rays start from lie on the film ( TemporalModule::GetFilmShiftMatrix ). */
        auto SetFilmShift( const core::float4x4 &shift ) -> void;

        /** The GPU time of a finished frame ( GpuQuerySnapshot ), which an automatic path sample budget
         *  fills. @p submission tells a new measurement from one already used. */
        auto SetMeasuredFrameTime( core::f64 milliseconds, core::u64 submission ) -> void;

        auto ResetAccumulation() -> void;

        /** The scene got finer, but is no other: a path-traced picture keeps a little of what it has, so it doesn't start over from noise. */
        auto RefineAccumulation() -> void;

        /** Whether this frame's rays are traced: not once the picture has all its samples. */
        MKT_NODISCARD auto IsTracing() const -> bool;
        MKT_NODISCARD auto GetShadowSamples() const -> core::u32;

        /** Traces the suns' shadows into the images of @p info while @p condition holds; the lighting pass then leaves the suns out.
         * After the frame pass. */
        auto RegisterSunShadowPass( FrameGraph &graph, const SunShadowInfo &info, core::uint2 size, eastl::function<bool()> condition ) -> void;
        /** Use on scene replacement or camera cuts: nothing of the last frame is where it was. */
        auto ForgetLastFrame() -> void;
        auto SetDenoiserSettings( const DenoiserSettings &settings ) -> void;

        MKT_NODISCARD auto GetTraceFrameIndex() const -> core::u32 {
            return mTraceFrameIndex;
        }
        MKT_NODISCARD auto GetLightingRevision() const -> core::u64 {
            return mLightingRevision;
        }
        MKT_NODISCARD auto GetTopologyRevision() const -> core::u64 {
            return mTopologyRevision;
        }
        MKT_NODISCARD auto GetDenoiserRayData() const -> const DenoiserRayData &;

        /** This frame's share of all samples gathered since the view last changed; zero once the picture is finished. */
        MKT_NODISCARD auto GetAccumulationWeight() const -> core::f32;

        /** True after frame preparation, until a ray tracing pass reports a failure. */
        MKT_NODISCARD auto IsReady() const -> bool;
        MKT_NODISCARD auto GetSampleCount() const -> core::u32;

        /** How far the picture has come once this frame is traced. */
        MKT_NODISCARD auto GetSampleProgress() const -> SampleProgress;

        /** Where in the pixel this frame's camera rays go through for denoisers that expect it to
         *  move, from its center and in pixels. The matrices stay unjittered. */
        MKT_NODISCARD auto GetFilmJitter() const -> core::float2;

        /** The running mean of every path sample per pixel: RGBA32F at the trace size, scene-linear. */
        MKT_NODISCARD auto GetAccumulation() const -> FGTextureHandle {
            return mAccumulatedLightingOutput;
        }

        MKT_NODISCARD auto GetAovs() const -> const PathAovs & {
            return mAovs;
        }

        /** What rays meet; after RegisterBuildPass. */
        MKT_NODISCARD auto GetSceneAccelerationStructure() const -> FGAccelerationStructureHandle { return mSceneAccelerationStructure; }

        /** Latest ray tracing exception message, cleared by successful frame preparation. */
        MKT_NODISCARD auto GetError() const -> const eastl::string &;

        /** The kPathFeature* that the scene prepared last needs, but for the weather's. */
        MKT_NODISCARD auto GetPathFeatures() const -> core::u32;

        /** The kPathFeature* a material needs. */
        MKT_NODISCARD static auto GetMaterialFeatures( const MeshMaterialInfo &material ) -> core::u32;

        ~RayTracingModule();

    private:
        // [Internal types]

        // GPU records mirror the declarations in PathTracing_Common.slang.
        struct FrameConstants {
            // The camera.
            core::float4x4 mInverseViewProjection{ 1.0f };
            core::float4 mCamera{};
            core::float4x4 mShutterInverseViewProjection{ 1.0f };// the camera where the shutter opens
            core::float4 mShutter{};                             // xyz its position, w nonzero for motion blur

            glm::uvec4 mFrame{};
            core::u64 mScene{};// PassContext::GetRayScene

            core::u32 mOutput{};
            core::u32 mPadding{};
            glm::uvec4 mOptions{};

            // Scene buffers.
            core::u64 mAttributes{};
            core::u64 mIndices{};
            core::u64 mData{};
            core::u64 mViewEffects{};

            core::u32 mHistory{};
            core::u32 mAuxiliary{};

            core::u32 mMaterialSampler{};
            core::u32 mAtmosphereSampler{};
            eastl::array<core::u32, 3> mAtmosphereTextures{};

            core::u32 mLightTree{};

            core::u64 mArenaAttributes{};

            // Ambient occlusion.
            core::u32 mOcclusionOutput{};
            core::u32 mOcclusionHistory{};
            glm::uvec4 mOcclusion{};// Enabled, samples, accumulated samples, cosine sampling.
            core::f32 mOcclusionMaxDistance{};

            // OpenPBR's energy tables.
            eastl::array<core::u32, material::kOpenPbrTableCount> mOpenPbrTables{};// OpenPbrTableBindings
            core::u32 mOpenPbrSampler{};

            core::u64 mVolumes{};
            core::u64 mDenoiser{};               // DenoiserRayData, or zero

            core::u64 mArenaIndices{};
            core::u64 mDeformed{};
            core::u64 mTerrainSurfaces{};// TerrainSurfaceData records, or zero without terrain

            // Sky and spectral tables.
            core::u64 mEnvironmentDistribution{};// the sky's importance table
            core::u64 mRgbToSpectrumTable{};     // SpectrumModule's table
            core::u32 mSpectral{};               // nonzero: spectral path tracing

            core::f32 mUnlitLight{ 1.0f };       // the light of an unlit surface's white

            core::u64 mDecals{};                 // the view's decal frame ( DecalModule ), or zero

            core::uint2 mDispatchSize{};         // the traced image; compute groups round up past it

            glm::uvec4 mAovImages{};             // AOV images ( PathAovs order ); w nonzero when written
            glm::vec4 mSampling{};               // firefly cap, auto ratio, adaptive threshold, regularization
            glm::uvec4 mSamplingImages{};        // x adaptive sampling's statistics image, y mFadedSamples
            glm::vec4 mShadowCatcher{};          // x enabled, y plane height

            // Frames of the optional features.
            core::u64 mClouds{};                 // the clouds' frame record ( CloudsModule ), or zero
            core::u64 mWaterSurfaces{};// WaterSurface records, or zero without water
            core::u64 mRestir{};                 // the ReSTIR frame ( RestirFrame ), or zero
            core::u64 mRadianceCache{};          // the radiance cache's frame ( RadianceCacheFrame ), or zero
            core::u64 mPathGuiding{};            // path guiding's frame ( PathGuidingFrame ), or zero

            // Hybrid lighting ( PathTracing_Hybrid.slang ).
            core::uint2 mUpscaleGuides{};        // images: reflected share, normal
            core::u32 mRasterDistances{};        // how far away raster drew each pixel's mesh
            core::u32 mIndirectScale{ 1 };       // pixels per pixel of indirect light and axis

            core::u64 mTextureRequests{};        // how large hits want each material's textures ( TextureRequests )
            core::u64 mAmbientLight{};           // the light around the camera ( AmbientLightFrame ), or zero
            core::u64 mProbeBake{};              // the probes to bake ( ProbeBakeFrame ), or zero
            core::u64 mWeather{};                // rain, wet ground and snow ( WeatherModule ), or zero
            core::u64 mGeometry{};               // the view's GeometrySceneRecord, or zero without clusters
            core::float4 mClusterDetail{};       // GeometryModule::GetAllowedError
            core::u64 mSunShadow{};              // SunShadowRayFrame ( SunShadowModule ), or zero
            core::u64 mEndPadding{};
        };

        // Mirrors SceneRecord; 16-byte multiple so the records that follow stay aligned.
        struct SceneHeader {
            // How many, and where they start.
            core::u32 mMaterialCount{};
            core::u32 mLightCount{};
            core::u32 mEmitterCount{};
            core::u32 mLightOffset{};
            core::u32 mEmitterOffset{};

            // The environment.
            core::i32 mEnvironmentIndex{ kInvalidTextureIndex };
            core::u32 mFaceOffset{};
            core::u32 mHasFaces{};

            core::u32 mInstanceOffset{};
            core::u32 mInstanceCount{};
            core::u32 mDirectionalLightCount{};// lights are packed directional first
            core::u32 mPadding{};
        };

        using Emitter = WorldRayTracingData::Emitter;

        // Mirrors ThinLens ( base/PathTracing_Camera.slang ).
        struct Lens {
            core::float4 mRight{};   // camera right, aperture radius in meters ( zero is a pinhole )
            core::float4 mUp{};      // camera up, focus distance in meters
            core::float4 mForward{}; // camera forward
            core::float4 mAperture{};// blade count, blade curvature, blade rotation in radians
        };

        struct ViewEffects {
            AtmosphereData mAtmosphere{};
            core::float4 mControl{};   // atmosphere, reserved, near plane, far plane
            core::float4 mBackground{};// blur level, prefiltered mode, hidden, environment scale
            Lens mLens{};
        };

        using CachedMeshGeometry = WorldRayTracingData::CachedMeshGeometry;

        // Where one instance's shape lives: stream offsets, index range and BLAS identity.
        struct ShapeRange {
            eastl::array<core::u32, kRayStreamCount> mStreams{};

            core::u32 mFirstIndex{};
            core::u32 mIndexCount{};
            core::u32 mVertexCount{};
            core::u32 mHistoryVertex{};

            core::u32 mFlags{};
            core::u32 mSurface{};// InstanceRecord::mSurface

            core::u64 mRevision{};
            core::u64 mShape{};  // FGAccelerationGeometry::mShape
            rhi::AccelStructureUpdate mUpdate{ rhi::AccelStructureUpdate::eNever };

            core::float3 mMinimum{};
            core::float3 mMaximum{};
        };

        // Remember the last traced pose separately from whether its bytes have
        // reached the GPU. Camera history can advance without copying this array.
        struct PositionHistory {
            eastl::vector<core::float4> mPositions{};
            core::u64 mGeometryRevision{};
            core::u64 mTopologyRevision{};
            bool mUploadPending{};
        };

        using GeometryData = WorldRayTracingData::GeometryData;

        // The world's meshes as rays see them, kept from frame to frame ( RayTracingMeshes.cc ).
        struct TracedMeshes {
            // What is kept beside a mesh's instance.
            struct Entry {
                entt::entity mEntity{ entt::null };
                const material::SurfaceMaterial *mMaterial{}; // in mMaterials
                MeshRenderDataHandle mFullMesh{};

                // Its part of the sums below.
                core::u64 mSceneHash{};
                core::u64 mContentHash{}; // as mSceneHash, without how fine its mesh and textures are now
                core::u64 mTopologyHash{};
                core::u64 mLightingHash{};

                bool mIsDue{};         // to be described this frame
                bool mIsEmpty{};       // nothing to trace yet
                bool mIsRestless{};    // changes without saying so: described every frame
                bool mIsScreen{};
                bool mCanBeClusters{};
            };

            struct MaterialRecord {
                material::SurfaceMaterialHandle mSource{};
                Material mRecord{};
                core::u64 mRevision{};
                core::u64 mGraphRevision{};
                core::u64 mTextures{}; // which ones it names
                core::u32 mUsers{};
                bool mIsChanged{};
            };

            // What all of it was described for.
            core::u64 mSetup{};
            core::u64 mClusterRevision{}; // VirtualRayGeometry::GetMeshRevision
            core::RevisionTracked::Revision mCursor{};
            bool mHasMeshLights{};

            eastl::vector<MeshInstance> mInstances{};
            eastl::vector<Entry> mEntries{};      // beside mInstances
            eastl::vector<core::u32> mPlaces{};   // by the actor's number
            eastl::vector<core::u32> mOrder{};    // places, by actor
            eastl::vector<entt::entity> mAgain{}; // changed last frame, before the raster scene took it in
            eastl::vector<entt::entity> mRestless{};

            ankerl::unordered_dense::map<const material::SurfaceMaterial *, MaterialRecord> mMaterials{};
            SceneInputs mTables{}; // the materials' textures and graphs

            // Of all, in their order.
            core::u64 mSceneHash{ kRevisionHashSeed };
            core::u64 mContentHash{ kRevisionHashSeed };
            core::u64 mTopologyHash{ kRevisionHashSeed };
            core::u64 mLightingHash{ kRevisionHashSeed };

            bool mIsReordered{};
            bool mIsChanged{ true };
            bool mAreMaterialsStale{};
            bool mHasScreens{};
        };

        // What the scene data buffer holds.
        struct SceneUpload {
            core::u64 mGeometryRevision{};
            core::u64 mAddress{};
            eastl::vector<core::u32> mTextures{}; // descriptors, in the packed scene's order
            bool mIsPending{};
        };

        // Device addresses of the surfaces' sources; zero where this graph has none.
        struct SurfaceSources {
            core::u64 mTerrainGrids{};

            // Water.
            core::u64 mWaterSurfaces{};
            core::u64 mWaterWaves{};
            core::u64 mWaterDisplacement{};

            // Grass.
            core::u64 mGrassDescriptions{};
            core::u64 mGrassBlades{};
            core::u64 mGrassArguments{};

            core::u64 mHairPositions{};
            core::u64 mHairPrevious{};
            core::u64 mHairLooks{};
        };

        struct TracedWaterMaterial {
            core::u64 mInputs{};// source material and water component revisions
            material::SurfaceMaterialHandle mMaterial{};
        };

        // ReSTIR's modes, as RestirFrame::mFlags carries them ( base/Restir_Surface.slang ).
        static constexpr core::u32 kRestirDirect{ 1u << 0 };
        static constexpr core::u32 kRestirIndirect{ 1u << 1 };
        static constexpr core::u32 kRestirPath{ 1u << 2 };
        static constexpr core::u32 kRestirDiffuse{ 1u << 3 };
        static constexpr core::u32 kRestirLamps{ 1u << 4 };

        // Mirrors RestirFrame ( base/Restir_Surface.slang ).
        struct RestirFrame {
            // Buffer addresses.
            core::u64 mSurfaces{};
            core::u64 mPreviousSurfaces{};
            core::u64 mReservoirs{};
            core::u64 mGiSamples{};
            core::u64 mGiReservoirs{};

            core::uint2 mDimensions{};
            core::u32 mFrameIndex{};
            core::u32 mHistoryValid{};

            core::u32 mColorImage{};
            core::u32 mSamples{};

            core::u32 mLightCandidates{};
            core::u32 mFlags{};

            // Address of the path reservoirs.
            core::u64 mPtReservoirs{};

            // The picture's light in parts, or zero.
            core::u32 mDiffuseImage{};
            core::u32 mSpecularImage{};

            // Address of the paths moved to their partners.
            core::u64 mPtShifts{};
        };

        // Mirrors RadianceCacheFrame ( base/RadianceCache.slang ).
        struct RadianceCacheFrame {
            core::float4 mCamera{};

            // Buffer addresses.
            core::u64 mKeys{};
            core::u64 mSums{};
            core::u64 mEntries{};

            core::u32 mCapacity{};
            core::u32 mFrameIndex{};
            core::u32 mReset{};
            core::u32 mUpdateBlock{ 1 };
        };

        // Mirrors ProbeBakeFrame ( ProbeBake_Comp.slang ).
        struct ProbeBakeFrame {
            // Buffer addresses.
            core::u64 mPositions{};
            core::u64 mSums{};

            core::u32 mFirstProbe{};
            core::u32 mProbeCount{};
            core::u32 mRays{};
            core::u32 mRaysBefore{};
        };

        // How far a bake of probe volumes is.
        enum class ProbeBakeStage {
            eIdle,
            eUpload,
            eTrace,
            eCopy,
            eWait, // for the graphics card
        };

        // Mirrors PathGuidingFrame ( base/PathGuiding.slang ).
        struct PathGuidingFrame {
            core::float4 mCamera{};

            // Buffer addresses.
            core::u64 mKeys{};
            core::u64 mSums{};
            core::u64 mBins{};

            core::u32 mCapacity{};
            core::u32 mFrameIndex{};
            core::u32 mReset{};
            core::u32 mPadding{};
        };

    private:
        // [Internal usage]
        auto FindOpacityMicromap( const MeshInstance &instance, eastl::hash_map<core::u64, rhi::OpacityMicromapHandle> &used ) -> eastl::pair<core::u64, rhi::OpacityMicromapHandle>;

        /** Brings mTracedMeshes up to date with the world. */
        auto CollectMeshes( const scene::World &scene ) -> void;
        auto FindChangedMeshes( const scene::World &scene ) -> eastl::vector<entt::entity>;
        auto FollowMesh( const scene::World &scene, entt::entity entity ) -> void;
        auto FollowMeshClusters() -> void;
        auto PackMeshMaterials() -> void;
        auto DescribeMesh( const scene::World &scene, core::u32 place ) -> void;
        auto ForgetMesh( core::u32 place ) -> void;
        auto SumUpMeshes() -> void;
        MKT_NODISCARD auto FindMeshPlace( entt::entity entity ) const -> core::u32;
        MKT_NODISCARD static auto HashTextures( const material::SurfaceMaterial &source ) -> core::u64;
        MKT_NODISCARD static auto GetLastingRecord( const Material &record ) -> Material;
        MKT_NODISCARD auto HashMeshLights( const scene::World &scene ) const -> core::u64;

        // Not const: packing the module's own terrain material may resolve its textures.
        auto CollectSurfaces( const scene::World &scene, SceneInputs &inputs ) -> void;
        auto CollectLights( const scene::World &scene, SceneInputs &inputs ) const -> void;
        auto PrepareScene( const scene::World *scene, const rhi::TextureHandle &environment ) -> void;
        auto CollectEnvironment( const rhi::TextureHandle &environment, SceneInputs &inputs ) const -> void;
        auto PrepareView( const scene::Camera &camera, core::f32 environmentScale ) -> void;

        auto CreateTracePipeline( FrameGraph &graph ) -> void;
        auto CreateComputeTracePipeline( FrameGraph &graph ) -> void;
        // The trace pipelines' macros beyond their output and dispatch ( the oracle ).
        // Every pipeline that traces is compiled with the features of the graph.
        auto AddFeatureMacro( FGPipelineDescription &pipeline ) const -> void;
        auto AddTraceMacros( FGPipelineDescription &pipeline ) const -> void;

        // The trace work both kinds of pass share. dispatch( frame address ) binds the pipeline and launches it.
        template<typename Dispatch>
        auto TraceView( ShaderContext &context, Dispatch &&dispatch ) -> void;

        // Publishes RayTracingInfo around one trace( ), which may throw.
        template<typename TraceFunction>
        auto RecordTrace( core::Blackboard &blackboard, TraceFunction &&trace ) -> void;

        /** Rebuilds the sky's importance table each frame before tracing ( three dispatches of
         *  PathTracing_Environment_RayGen, one task each so the graph orders them ). */
        auto RegisterEnvironmentPass( FrameGraph &graph, bool atmosphere ) -> void;
        auto CreateTraceResources( FrameGraph &graph ) -> void;

        /** The reads of every pass that runs the path tracer's code ( the trace, ReSTIR ). */
        auto DeclareSceneReads( FGTask &task, FGPipelineStage stage, FrameGraph &graph, bool atmosphere, bool pathTracing ) -> void;

        // ReSTIR DI, GI and PT ( RayTracingRestir.cc ): their records and reservoirs, the frame upload,
        // and the resampling and shading passes after the trace.
        auto CreateRestirResources( FrameGraph &graph ) -> void;
        auto PrepareRestirUpload( TransferContext &context ) -> void;
        auto RegisterRestirPasses( FrameGraph &graph, bool atmosphere ) -> void;

        /** Fills the pixels that had no path in this frame, before anything reads the noisy picture. */
        auto RegisterSparsePathsPass( FrameGraph &graph ) -> void;

        /** The pattern of pixels without a path ( base/SparsePaths.slang ), zero for none. */
        MKT_NODISCARD auto GetSparsePattern() const -> core::u32;
        /** The ReSTIR buffers a pass touches: the surface records always, each mode's own when it runs. */
        auto DeclareRestirBuffers( FGTask &task, FGPipelineStage stage, bool tracePass ) -> void;

        // The radiance cache ( RayTracingRadianceCache.cc ): its hash grid, its frame upload, and the
        // update and resolve passes after the trace.
        auto CreateRadianceCacheResources( FrameGraph &graph ) -> void;
        auto PrepareRadianceCacheUpload( TransferContext &context ) -> void;
        auto RegisterRadianceCachePasses( FrameGraph &graph, bool atmosphere ) -> void;
        auto RegisterAmbientVolumePass( FrameGraph &graph, bool atmosphere ) -> void;

        // Baked probes ( RayTracingProbeBake.cc ).
        auto CreateProbeBakeResources( FrameGraph &graph ) -> void;
        auto RegisterProbeBakePasses( FrameGraph &graph, bool atmosphere ) -> void;
        auto PrepareProbeBake() -> void;
        auto PrepareProbeBakeUpload( TransferContext &context ) -> void;
        auto ReleaseProbeBake() -> void;
        MKT_NODISCARD auto FindProbeBake( WorldRenderState *world ) const -> ProbeVolumeBake *;
        /** The cache's buffers a pass touches: queries read them, the update and resolve passes write them. */
        auto DeclareRadianceCacheBuffers( FGTask &task, FGPipelineStage stage, bool writes ) -> void;

        // Path guiding ( RayTracingPathGuiding.cc ): its hash grid and histograms, its frame upload,
        // and the resolve after the trace, which trains and reads them.
        auto CreatePathGuidingResources( FrameGraph &graph ) -> void;
        auto PreparePathGuidingUpload( TransferContext &context ) -> void;
        auto RegisterPathGuidingPass( FrameGraph &graph ) -> void;
        auto DeclarePathGuidingBuffers( FGTask &task, FGPipelineStage stage ) -> void;

        // Where light changed ( RayTracingLightChange.cc ), for denoisers with a memory.
        auto CreateLightProbes( FrameGraph &graph ) -> void;
        auto CreateLightChangeImage( FrameGraph &graph ) -> void;
        auto RegisterLightChangePass( FrameGraph &graph, bool atmosphere ) -> void;

        auto RegisterFramePreparePass( FrameGraph &graph ) -> void;
        auto RegisterFrameTransferPass( FrameGraph &graph ) -> void;
        auto RegisterGeometryPreparePass( FrameGraph &graph ) -> void;
        auto RegisterGeometryTransferPass( FrameGraph &graph ) -> void;
        auto RegisterDeformPass( FrameGraph &graph ) -> void;

        /** Rewrites the deformed shapes whose inputs changed. @return True if any was rewritten. */
        auto DeformShapes( ComputeContext &context, const GeometrySceneInfo &scene ) -> bool;

        auto RegisterSurfacePass( FrameGraph &graph ) -> void;

        /** Writes the surfaces whose source changed ( water: every frame ) into the deformed buffer.
         * @return True if any surface was rewritten. */
        auto WriteSurfaces( ComputeContext &context, const SurfaceSources &sources ) -> bool;

        /** Puts the latest structures of clusters into the scene. @return True if any is another. */
        auto UpdateClusterInstances() -> bool;
        /** Has the clusters in memory that rays of this view need. */
        auto RequestClusters() -> void;
        MKT_NODISCARD auto UsesClusters() const -> bool;

        /** What hits on clusters read. */
        auto DeclareRasterSceneReads( FGTask &task, FGPipelineStage stage, FrameGraph &graph ) const -> void;

        auto PrepareFrameUpload( TransferContext &context ) -> void;
        /** Materials, lights and instances, when they or their textures' descriptors are others than last time. */
        auto PrepareSceneUpload( TransferContext &context ) -> void;
        auto PrepareGeometryUpload( TransferContext &context ) -> void;
        auto CapturePositionHistory( PositionHistory &history ) -> void;
        auto PrepareDenoiserUpload( TransferContext &context ) -> void;
        auto PreparePositionHistoryUpload( TransferContext &context, FGBufferHandle buffer, PositionHistory &history ) -> void;

        auto Trace( ComputeContext &context ) -> void;
        auto Trace( RayTracingContext &context ) -> void;
        auto UpdateHistory( TransferContext &context ) -> void;
        auto BindFrameResources( TransferContext &context ) -> void;

        auto RecordTraceError( const char *message ) -> void;

        auto PackSceneMeshes( GeometryData &next, eastl::span<const MeshInstance *const> instances,
            eastl::vector<Material> &materials, eastl::vector<const MeshRenderData *> &sources ) -> void;
        auto PackSceneSurfaces( GeometryData &next, eastl::span<const SurfaceInstance> surfaces,
            eastl::vector<Material> &materials, eastl::vector<const MeshRenderData *> &sources ) -> void;

        /** The material a terrain's grass is traced with: double-sided, the grass roughness; the
         * blades' colours arrive as the surface colour ( RayTracingGrassSurface_Comp ). */
        MKT_NODISCARD auto GetTracedGrassMaterial( core::u32 entity, const scene::LandscapeComponent &landscape ) -> material::SurfaceMaterial &;

        /** The material a groom is traced with: the Chiang hair BSDF in path tracing ( its optics
         * set on the packed record ), a rough double-sided surface of the hair's colour otherwise. */
        MKT_NODISCARD auto GetTracedHairMaterial( core::u32 entity, const scene::GroomComponent &groom ) -> material::SurfaceMaterial &;

        /** The material water is traced with: its own material as a dielectric whose interior
         * scatters like the water's appearance ( WaterAppearanceSettings::mScattering ). */
        MKT_NODISCARD auto GetTracedWaterMaterial( core::u32 entity, const scene::WaterRenderComponent &water,
            const material::SurfaceMaterial &source ) -> material::SurfaceMaterial &;

        MKT_NODISCARD auto IsOcclusionActive() const -> bool;

        /** The size of the denoisers' frame: hybrid lighting may gather indirect light in fewer pixels. */
        MKT_NODISCARD auto GetFrameDimensions() const -> core::uint2;

        /** Whether each pixel's direct light is traced. */
        MKT_NODISCARD auto TracesDirectLight( const RayTracingConfiguration &settings ) const -> bool;

        /** Whether the light of lamps is sampled with the indirect light instead ( RayTracingConfiguration::mSampledLampsEnabled ). */
        MKT_NODISCARD auto SamplesLamps() const -> bool;

        /** Whether anything needs a ray for each pixel. */
        MKT_NODISCARD auto TracesPixels( const RayTracingConfiguration &settings ) const -> bool;

        /** Whether glowing triangles are picked as lights. Shadows and occlusion only follow rays to a lamp, or nowhere. */
        MKT_NODISCARD auto SamplesEmitters( const RayTracingConfiguration &settings ) const -> bool;
        MKT_NODISCARD auto PackScene( SceneInputs &inputs ) -> GeometryData;
        /** The packed scene with descriptors in place of its textures' numbers. */
        MKT_NODISCARD auto ResolveSceneTextures( eastl::span<const core::u32> textures ) const -> eastl::vector<core::ubyte>;
        MKT_NODISCARD auto PackMaterial( material::SurfaceMaterial &source,
            SceneInputs &inputs ) const -> Material;

        /** For surfaces whose hits don't say how large they want their textures. */
        MKT_NODISCARD auto PackWholeMaterial( material::SurfaceMaterial &source, SceneInputs &inputs ) const -> Material;

        static auto HashBytes( core::u64 &hash, const void *data, core::usize bytes ) -> void;
        static auto AppendSceneBytes( eastl::vector<core::ubyte> &data, const void *source, core::usize size ) -> void;

        static auto PackShape( const MeshInstance &instance ) -> CachedMeshGeometry;
        static auto AppendPackedShape( GeometryData &next, const CachedMeshGeometry &shape ) -> ShapeRange;
        static auto AppendInstance( GeometryData &next, const core::float4x4 &transform, core::u32 material, const Material &surface,
            const ShapeRange &shape, core::u32 decalLayers = 0, const rhi::OpacityMicromapHandle &micromap = {}, core::u64 micromapKey = 0 ) -> void;

        // Opacity micromaps ( RayTracingScene.cc ): what identifies an instance's coverage ( zero when
        // it is not alpha-tested on the CPU's terms ), its baked micromap, and the cached lookup.
        static auto GetOpacityMicromapKey( const MeshInstance &instance ) -> core::u64;
        /** Puts finished bakes in place of the empty handles, and has the scene packed again. */
        auto TakeOpacityMicromaps() const -> void;
        auto RequestOpacityMicromap( const MeshInstance &instance, core::u64 key ) const -> void;
        static auto AppendRectangleEmitters( GeometryData &next, const SceneInputs &inputs,
            eastl::vector<Material> &materials, eastl::vector<const MeshRenderData *> &sources ) -> void;

        /** @param sources Per instance: the arena mesh it reads, or nullptr for a packed shape.
         *  @param bounds Receives each emitter's LightBounds, in emitter order. */
        static auto CollectTriangleEmitters( const GeometryData &next,
            eastl::span<const Material> materials,
            eastl::span<const MeshRenderData *const> sources,
            core::u32 triangleCount, core::f32 unlitLight,
            eastl::vector<LightBounds> &bounds ) -> eastl::vector<Emitter>;

        /** The light tree over point and spot lights and emissive triangles ( directional lights
         *  and the sky are sampled apart ). Writes each emitter's bit trail. */
        static auto BuildSceneLightTree( eastl::span<const Light> lights,
            eastl::span<Emitter> emitters,
            eastl::span<const LightBounds> emitterBounds ) -> LightTree;

        /** What the lamps and glowing triangles depend on. */
        MKT_NODISCARD static auto HashLightSources( const GeometryData &next, const SceneInputs &inputs, eastl::span<const Material> materials ) -> core::u64;

        static auto PackSceneData( GeometryData &next,
            const SceneInputs &inputs,
            eastl::span<Material> materials,
            eastl::span<const Emitter> emitters ) -> void;

        static auto AppendLightTree( GeometryData &next, const LightTree &tree ) -> void;

        template<typename T>
        static auto Hash( core::u64 &hash, const T &value ) -> void;

        /** Static UVs and indices for blades triangle strips of bladeVertices each ( grass surfaces ). */
        MKT_NODISCARD static auto AppendBladeStrips( GeometryData &next, core::u32 bladeVertices, core::u32 blades ) -> ShapeRange;

        /** Static UVs and indices for strands of hair as tubes, one from each point of a strand to the next. */
        MKT_NODISCARD static auto AppendTubes( GeometryData &next, core::u32 pointsPerStrand, core::u32 strands ) -> ShapeRange;

    private:
        // Frame graph resources for mesh data, frame constants, dispatch and history.
        DenoiserSettings mDenoiserSettings{};

        // The denoisers' frame.
        DenoiserSignals mSignals{};
        DenoiserGuides mGuides{};
        DenoiserRayData mDenoiserData{};
        FGBufferHandle mDenoiserDataBuffer{};
        FGBufferHandle mPreviousPositionsBuffer{};
        PositionHistory mPreviousPositions{};

        // The last traced frame, for motion.
        core::float4x4 mLastViewProjection{ 1.0f };
        core::float4 mLastViewDepth{};
        const scene::Camera *mLastCamera{};
        bool mWasOrthographic{};
        bool mHasLastFrame{};

        // Where light changed.
        FGPipelineHandle mLightChangePipeline{};
        FGTextureHandle mLightChange{};
        FGBufferHandle mLightProbes{};
        bool mHasLightProbes{};

        // Geometry this view's accumulation was made with.
        core::u64 mGeometryRevision{};
        core::u64 mContentHash{}; // of what is in the scene, however fine it is there
        core::u64 mTopologyHash{};
        core::u64 mTopologyRevision{};
        core::u64 mSeenDeformedRevision{};// shared deformed revision this view's accumulation reflects
        core::u64 mSeenClusterChanges{};  // and WorldRayTracingData::mClusterChanges
        const scene::World *mDenoiserScene{};

        // Geometry buffers.
        FGBufferHandle mAttributeBuffer{};
        FGBufferHandle mIndexBuffer{};
        FGBufferHandle mArenaAttributeBuffer{};
        FGBufferHandle mArenaIndexBuffer{};
        FGBufferHandle mDeformedBuffer{};
        FGBufferHandle mGeometrySceneBuffer{};

        FGPipelineHandle mDeformPipeline{};
        FGPipelineHandle mSurfacePipeline{};

        // Terrain.
        FGBufferHandle mTerrainGrids{};
        FGBufferHandle mTerrainHeights{};
        bool mHasTerrain{};

        // Water.
        FGPipelineHandle mWaterSurfacePipeline{};
        FGBufferHandle mWaterSurfaces{};
        FGBufferHandle mWaterWaves{};
        FGBufferHandle mWaterDisplacement{};
        bool mHasWater{};
        const WaterSimulationModule *mWater{};

        // Grass.
        FGPipelineHandle mGrassSurfacePipeline{};
        FGBufferHandle mGrassDescriptions{};
        FGBufferHandle mGrassBlades{};
        FGBufferHandle mGrassArguments{};
        bool mHasGrass{};
        const GrassModule *mGrass{};

        // Hair.
        FGPipelineHandle mHairSurfacePipeline{};
        FGBufferHandle mHairPositions{};
        FGBufferHandle mHairPrevious{};
        FGBufferHandle mHairLooks{};
        bool mHasHair{};
        const HairModule *mHair{};

        // Materials of surfaces that are not meshes, for hits.
        eastl::hash_map<core::u32, TracedWaterMaterial> mTracedWaterMaterials{};
        eastl::hash_map<core::u32, TracedWaterMaterial> mTracedGrassMaterials{};// keyed by terrain entity
        eastl::hash_map<core::u32, TracedWaterMaterial> mTracedHairMaterials{}; // keyed by groom entity

        GeometryModule *mGeometry{};
        const TerrainModule *mTerrain{};
        material::SurfaceMaterialHandle mTerrainMaterial{};

        TextureRequests mTextureRequests{};

        FGBufferHandle mSceneDataBuffer{};
        FGBufferHandle mViewEffectsBuffer{};
        FGBufferHandle mFrameConstantsBuffer{};

        // Lookup tables.
        OpenPbrTablesModule mOpenPbrTablesModule{};
        OpenPbrTablesInfo mOpenPbrTables{};
        SpectrumModule mSpectrumModule{};
        FGBufferHandle mRgbToSpectrumTable{};

        // Hybrid RGB holds averaged direct lighting; alpha holds its sample
        // count. Each ray-generation thread updates only its own persistent
        // texel, avoiding another history image and a full-resolution copy.
        // Path tracing continues to write final radiance with alpha one.
        FGTextureHandle mRadianceOutput{};
        FGTextureHandle mAccumulatedLightingOutput{};
        FGTextureHandle mLightingHistory{};

        // Half-resolution indirect light: what every pixel leaves for the upscale, and its result.
        FGTextureHandle mUpscaleAlbedos{};
        FGTextureHandle mUpscaleNormals{};
        FGTextureHandle mUpscaledIndirect{};
        FGTextureHandle mRasterDistances{};

        FGTextureHandle mOcclusionOutput{};
        FGTextureHandle mOcclusionHistory{};

        FGSamplerHandle mMaterialSampler{};
        FGSamplerHandle mAtmosphereSampler{};

        // Pipelines.
        FGPipelineHandle mTracePipeline{};
        FGShaderTableHandle mTraceShaderTable{};
        FGPipelineHandle mEnvironmentPipeline{};
        FGShaderTableHandle mEnvironmentShaderTable{};

        core::u32 mVolumeCount{};
        FGBufferHandle mEnvironmentDistributionBuffer{};

        FGAccelerationStructureHandle mSceneAccelerationStructure{};
        bool mIsSceneRequired{};

        BufferUploadBatch mGeometryUploads{};
        BufferUploadBatch mFrameUploads{};
        MaterialGraphPayload mGraphPayload{};
        core::usize mGraphParameterBytes{};

        // CPU scene snapshot, retained across frames until its inputs change.
        core::Ref<WorldRenderState> mWorldState{};
        WorldRayTracingData *mSharedRay{};
        TracedMeshes mTracedMeshes{};
        SceneUpload mSceneUpload{};

        FrameConstants mFrameConstants{};
        ViewEffects mViewEffects{};
        RayTracingConfiguration mConfiguration{};
        bool mMeshesVisible{ true };
        eastl::array<rhi::TextureHandle, 3> mAtmosphereTextures{};
        eastl::array<rhi::TextureHandle, 6> mEnvironmentFaces{};

        core::uint2 mDimensions{};

        // Scene changes can require a GPU upload. View changes only invalidate accumulation.
        core::u64 mAccumulationViewHash{};
        core::u64 mAccumulationRevision{};
        core::u32 mAccumulatedRadianceSamples{};
        core::u32 mFadedSamples{}; /**< taken, but no longer counted ( RefineAccumulation ) */
        core::u32 mActivePathSamples{ 1 };
        core::u32 mStillPathSamples{}; /**< of the denoisers' frame, since the view last changed */
        bool mIsPictureFinished{};

        // Auto SPP: the count the budget has reached, and the frame time it is scaled by.
        core::u32 mBudgetPathSamples{ 1 };
        core::f64 mMeasuredFrameMilliseconds{};
        core::u64 mMeasuredSubmission{};
        core::u64 mBudgetSubmission{};

        core::u64 mLightingRevision{};
        core::u32 mAccumulatedOcclusionSamples{};
        bool mHybridShadowHistoryValid{};
        bool mAmbientOcclusionDebugEnabled{};

        core::u32 mTraceFrameIndex{};

        // Keep the scene dirty until the acceleration structure build has been recorded.
        core::u64 mPreparedGeometryRevision{};

        bool mGeometryUploadPending{};
        bool mAccelerationBuildPending{};

        // What the trace pass was built with.
        bool mTracePassUsesPathTracing{};
        bool mTracePassUsesCompute{};
        bool mTracePassUsesOracle{};
        bool mTracePassUsesAovs{};
        bool mTracePassTracesOcclusion{};
        core::u32 mTracePassFeatures{ kPathFeaturesAll };
        bool mTracePassUsesHalfResolution{};
        bool mTracePassUsesAdaptiveSampling{};
        bool mTracePassWritesFrame{};     /**< the denoisers' frame instead of the running picture */
        bool mTracePassFindsLightChange{};
        bool mTracePassUsesRestir{};
        core::u32 mRestirFlags{};

        RestirFrame mRestirFrame{};
        eastl::array<FGBufferHandle, 2> mRestirSurfaces{};// this frame's and last frame's, alternating
        FGBufferHandle mRestirReservoirs{};
        FGBufferHandle mRestirGiSamples{};
        FGBufferHandle mRestirGiReservoirs{};
        FGBufferHandle mRestirPtReservoirs{};
        FGBufferHandle mRestirPtShifts{};

        // The light around the camera.
        bool mTracePassFillsAmbientVolume{};
        FGPipelineHandle mAmbientVolumePipeline{};

        // Rays to the suns, apart from everything else.
        FGPipelineHandle mSunShadowPipeline{};
        FGBufferHandle mSunShadowFrame{};

        // Baked probes.
        bool mTracePassBakesProbes{};
        ProbeBakeStage mBakeStage{ ProbeBakeStage::eIdle };
        ProbeBakeFrame mProbeBakeFrame{};
        core::u64 mBakedVolume{};
        core::usize mBakedProbeCount{};
        core::usize mMostBakedProbes{}; // the buffers' size
        FrameGraph *mProbeBakeGraph{};

        FGBufferHandle mProbeBakeFrameBuffer{};
        FGBufferHandle mProbeBakePositions{};
        FGBufferHandle mProbeBakeSums{};
        FGBufferHandle mProbeBakeReadback{};
        FGPipelineHandle mProbeBakePipeline{};

        // The radiance cache.
        bool mTracePassUsesRadianceCache{};
        RadianceCacheFrame mRadianceCacheFrame{};

        FGBufferHandle mRadianceCacheKeys{};
        FGBufferHandle mRadianceCacheSums{};
        FGBufferHandle mRadianceCacheEntries{};
        FGBufferHandle mRadianceCacheFrameBuffer{};

        FGPipelineHandle mRadianceCacheUpdatePipeline{};
        FGPipelineHandle mRadianceCacheResolvePipeline{};

        core::u32 mRadianceCacheFrameCount{};
        const WorldRayTracingData *mRadianceCacheWorld{};

        // Path guiding.
        bool mTracePassUsesPathGuiding{};
        PathGuidingFrame mPathGuidingFrame{};

        FGBufferHandle mPathGuidingKeys{};
        FGBufferHandle mPathGuidingSums{};
        FGBufferHandle mPathGuidingBins{};
        FGBufferHandle mPathGuidingFrameBuffer{};

        FGPipelineHandle mPathGuidingPipeline{};

        core::u32 mPathGuidingFrameCount{};

        // The shutter's opening for camera motion blur, from SetShutterOpen.
        bool mHasShutter{};
        core::float4x4 mShutterViewProjection{ 1.0f };
        core::float3 mShutterPosition{};
        core::f32 mFocusDistance{ scene::DepthOfFieldSettings{}.mFocusDistance };
        core::f32 mExposure{ 1.0f };
        core::float4x4 mFilmShift{ 1.0f };

        // ReSTIR.
        FGBufferHandle mRestirFrameBuffer{};
        FGPipelineHandle mRestirCandidatesPipeline{};
        FGPipelineHandle mRestirShadingPipeline{};
        eastl::array<FGPipelineHandle, 5> mRestirPtPipelines{};// initial, temporal, shift, spatial, shading
        core::u32 mRestirFrameCount{};
        core::u64 mRestirTopologyRevision{};
        core::u32 mRestirLightCount{};

        FGTextureHandle mSampleStatistics{};

        PathAovs mAovs{};

        bool mCanTraceFrame{};
        eastl::string mLastTraceError{};
    };

    /** Shared by the frame and scene translation units. */
    template<typename T>
    auto RayTracingModule::Hash( core::u64 &hash, const T &value ) -> void {
        HashBytes( hash, &value, sizeof( value ) );
    }
}// namespace mikoto::renderer
#endif// MIKOTO_RENDERER_FORWARD_RENDERER_RAY_TRACING_MODULE_HH
