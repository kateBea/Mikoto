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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_CLOUDS_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_CLOUDS_MODULE_HH

#include <EASTL/array.h>
#include <EASTL/hash_map.h>
#include <EASTL/vector.h>

#include <Renderer/Clouds/CloudLighting.hh>
#include <Renderer/Clouds/Clouds.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/MaterialGraphPayload.hh>
#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    class GeometryModule;

    /** Per-cloud textures: the voxel field, the sun and sky light cache, and the local-light cache. */
    struct CloudVolumeTextures {
        FGTextureHandle mField{};
        FGTextureHandle mLighting{};
        FGTextureHandle mLocalLighting{};
    };

    /** The clouds' resources in the graph. */
    struct CloudsModuleInfo {
        // Scene data, uploaded each frame.
        FGBufferHandle mFrame{};
        FGBufferHandle mModels{}; /**< Header, records, then the authored grids. */

        // Things that move or light the clouds.
        FGBufferHandle mInteractions{};
        FGBufferHandle mHullPlanes{};
        FGBufferHandle mLocalLights{};
        FGBufferHandle mMeshShadows{};
        FGBufferHandle mBolts{};
        FGBufferHandle mAmbient{};

        FGBufferHandle mPaths{};
        FGBufferHandle mBlueNoise{};
        bool mHasBlueNoise{}; /**< False when its file is missing. */

        // Baked once: noise and weather.
        FGTextureHandle mDetailNoise{};
        FGTextureHandle mShapeNoise{};
        FGTextureHandle mWeatherMap{};

        // Per cloud: fields, light caches and skip distances.
        eastl::vector<CloudVolumeTextures> mVolumes{};
        FGBufferHandle mDistanceFields{};
        FGBufferHandle mDistanceScratchA{};
        FGBufferHandle mDistanceScratchB{};

        // Mesh shadow maps for the clouds.
        eastl::array<FGTextureHandle, kMaxCloudVolumes> mSunMaps{};
        eastl::array<eastl::array<FGTextureHandle, kCloudCubeFaces>, kMaxCloudLocalLights> mLocalMaps{};

        // The cloud shadow map for receivers.
        FGTextureHandle mShadowOpticalDepth{};
        FGTextureHandle mShadowDepth{};

        /** The view: raw trace, filtered result and its history, and the composite. */
        FGTextureHandle mRawRadiance{};
        FGTextureHandle mRawTransmittance{};

        FGTextureHandle mRadiance{};
        FGTextureHandle mTransmittance{};
        FGTextureHandle mRadianceHistory{};
        FGTextureHandle mTransmittanceHistory{};

        /** The near layer's own set, when it is traced apart. */
        FGTextureHandle mNearRawRadiance{};
        FGTextureHandle mNearRawTransmittance{};

        FGTextureHandle mNearRadiance{};
        FGTextureHandle mNearTransmittance{};
        FGTextureHandle mNearRadianceHistory{};
        FGTextureHandle mNearTransmittanceHistory{};

        FGTextureHandle mSceneCopy{};
        FGTextureHandle mComposite{};

        FGSamplerHandle mClampSampler{};
        FGSamplerHandle mRepeatSampler{};
    };

    /** Declares what a pass reading cloud shadows through Clouds_Shadow.slang needs: the frame
     * record ( through CameraInfo::mClouds ) and the shadow map.
     */
    template<typename Task>
    auto DeclareCloudShadowReads( Task &task, const CloudsModuleInfo &clouds ) -> Task & {
        task.Reads( clouds.mFrame )
            .Reads( clouds.mShadowOpticalDepth )
            .Reads( clouds.mShadowDepth );

        return task;
    }

    /** Calls @p read with every resource that evaluating cloud density through Clouds_Density.slang
     * reads: the frame, the records and grids, the interaction shapes, the paths, the skip distances,
     * the noise and every cloud's field. The cloud passes and the path tracer declare them alike. */
    template<typename Read>
    auto ForEachCloudDensityResource( const CloudsModuleInfo &clouds, Read &&read ) -> void {
        for ( const auto handle: { clouds.mFrame, clouds.mModels, clouds.mInteractions, clouds.mHullPlanes, clouds.mPaths, clouds.mDistanceFields } ) {
            read( handle );
        }

        for ( const auto handle: { clouds.mDetailNoise, clouds.mShapeNoise, clouds.mWeatherMap } ) {
            read( handle );
        }

        for ( const auto &volume: clouds.mVolumes ) {
            read( volume.mField );
        }
    }

    /**
     * Volumetric clouds after Nubis³: per-cloud voxel fields with distance-guided marching and
     * cached lighting, plus weather-map cloudscapes for sky layers. Uses Mikoto's RHI and frame
     * graph, the atmosphere, scene depth and the light shadow maps; no hardware ray tracing.
     * https://www.guerrilla-games.com/read/nubis-cubed
     *
     * Cumulus and Frostnova are references for an independent implementation:
     * https://github.com/rubenaryo/Cumulus
     * https://github.com/YueZhang1027/CIS5650-Final-Project-Frostnova
     */
    class CloudsModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Clouds" };

        explicit CloudsModule( rhi::RenderResolution resolution );

        auto SetSettings( const CloudsSettings &settings ) -> void;
        auto SetGeometryManager( GeometryModule &geometry ) -> void;

        /** Scene buffers, noise, per-cloud textures, view targets and the upload passes. */
        auto RegisterResources( FrameGraph &graph, core::u32 volumeCapacity ) -> void;

        /** Noise bakes, voxel fields and their distance transforms; work runs only when dirty. */
        auto RegisterModelPasses( FrameGraph &graph ) -> void;

        /** Mesh shadow maps for the clouds, then the local-light caches. */
        auto RegisterMeshLighting( FrameGraph &graph ) -> void;

        /** Light caches, the ambient light and the cloud shadow map for receivers. */
        auto RegisterLightingPasses( FrameGraph &graph ) -> void;

        /** Trace, temporal filter, composite and lightning bolts. */
        auto RegisterViewPasses( FrameGraph &graph ) -> void;

        /** Drops the reprojection history: the next frame starts over ( an origin shift ). */
        auto ResetHistory() -> void;

        auto Prepare( const scene::World *scene, const scene::Camera *camera, const AtmosphereData *atmosphere ) -> void;

        MKT_NODISCARD auto GetSettings() const -> const CloudsSettings &;

        MKT_NODISCARD auto GetCloudCount() const -> core::u32;

        /** Whether this frame's cloud density differs from the last frame's. The path tracer reads it
         * as a medium, so a change restarts its accumulation. */
        MKT_NODISCARD auto HasDensityChanged() const -> bool;

    private:
        // [Internal types]
        struct CloudHull;

        struct ShadowView {
            FGTextureHandle mTarget{};
            core::u32 mRecord{};
            core::u32 mFace{};
            core::u32 mSize{};
            core::u32 mView{};// The caster cull view, when redrawn.
            bool mRender{ true };// False while the map still holds this view's depth.
        };

        // The last drawn state of one mesh-shadow face. A map is reused while its matrix and the
        // caster set are unchanged, and redrawn every few frames so moving casters update.
        struct ShadowCacheEntry {
            core::float4x4 mViewProjection{};
            core::u64 mCasterRevision{};
            core::u32 mAge{};
            bool mValid{};
        };

        // A convex hull for a hull interaction, cached per entity until its mesh changes.
        struct CloudHull {
            const void *mSource{};
            core::usize mVertexCount{};
            core::float3 mMinimum{};
            core::float3 mMaximum{};
            eastl::vector<core::float4> mPlanes{};// Unit normal and offset, in mesh space.
        };

        // A cloud's authored grid, borrowed from its material for the frame.
        struct SourceGrid {
            const eastl::vector<core::f32> *mDensity{};
            const eastl::vector<CloudVoxel> *mVoxels{};
        };

        // Everything gathered for one cloud.
        struct CloudSource {
            CloudRecord mRecord{};
            material::VolumeMaterialHandle mMaterial{};
            SourceGrid mGrid{};
            CloudLightningSettings mLightning{};
            CloudLightningState mFlash{};
        };

        struct ChangeHashes {
            core::u64 mHistory{};     // Anything that invalidates the reprojected history.
            core::u64 mGrid{};        // Authored grids and their layout in the model buffer.
            core::u64 mGraphDensity{};// Graphs that shape density, for the light caches.
        };

    private:
        // [Internal usage]

        // Scene gathering ( CloudsModule.cc ).
        auto GatherClouds() -> void;
        auto GatherCloud( entt::entity entity ) -> void;
        auto GatherGrids() -> void;
        auto RegisterViewTargets( FrameGraph &graph ) -> void;
        auto PrepareFrame( const AtmosphereData *atmosphere ) -> void;
        auto PrepareHistory() -> void;
        auto Upload( TransferContext &ctx, core::Blackboard &blackboard ) -> void;

        // Lights, interactions and mesh shadows ( CloudLighting.cc ).
        auto PrepareLocalLighting() -> void;
        auto PrepareInteractions() -> void;
        auto GetHull( entt::entity entity, core::u64 guid ) -> const CloudHull *;
        auto UploadMeshLighting( TransferContext &ctx, core::Blackboard &blackboard ) -> void;
        auto RegisterLocalLighting( FrameGraph &graph ) -> void;
        auto RegisterBolts( FrameGraph &graph ) -> void;

        // Passes ( CloudsPasses.cc ).
        auto RegisterNoise( FrameGraph &graph ) -> void;
        auto RegisterFields( FrameGraph &graph ) -> void;
        auto RegisterDistances( FrameGraph &graph ) -> void;
        auto RegisterLightCaches( FrameGraph &graph ) -> void;
        auto RegisterAmbient( FrameGraph &graph ) -> void;
        auto RegisterTrace( FrameGraph &graph ) -> void;
        auto RegisterNearTrace( FrameGraph &graph ) -> void;
        auto RegisterTemporal( FrameGraph &graph ) -> void;
        auto RegisterUpscale( FrameGraph &graph ) -> void;
        auto RegisterComposite( FrameGraph &graph ) -> void;

        // The cloud shadow map ( CloudShadowMap.cc ).
        auto RegisterShadowMap( FrameGraph &graph ) -> void;
        auto PrepareShadowMap() -> void;

        auto UpdateDensityHash() -> void;

        MKT_NODISCARD auto HasField( core::u32 index ) const -> bool;
        MKT_NODISCARD auto HasNearLayer() const -> bool;

    private:
        rhi::RenderResolution mResolution{};
        CloudsSettings mSettings{};
        CloudsFrameData mFrame{};

        const scene::World *mScene{};
        const scene::Camera *mCamera{};
        GeometryModule *mGeometry{};

        eastl::vector<CloudSource> mClouds{};
        core::u32 mCapacity{};

        // Model buffer: header, records, then authored grids.
        eastl::vector<core::ubyte> mModelData{};
        eastl::vector<core::u32> mGridOffsets{};
        MaterialGraphPayload mGraphPayload{};
        bool mGridsDirty{ true };

        // Change tracking: a changed hash rebuilds the field, distances, lighting or history.
        eastl::vector<core::u64> mFieldHashes{};
        eastl::vector<bool> mFieldDirty{};
        eastl::vector<bool> mDistanceDirty{};

        // What the last frame was made from.
        ChangeHashes mHashes{};  // Last frame's.
        ChangeHashes mGathered{};// This frame's, while gathering.
        core::u64 mTerrainHash{};
        core::u64 mLocalLightHash{};
        core::u64 mInteractionHash{};
        core::u64 mDensityHash{};// What the density reads ( UpdateDensityHash ).

        // What has to be rebuilt.
        bool mDensityChanged{};
        bool mLightingRegistered{};// The graph has the light caches and the shadow map.
        core::u64 mCasterRevision{};

        bool mNoiseDirty{ true };
        bool mHistoryValid{};
        bool mResetLighting{ true };

        // View history.
        core::float4x4 mViewProjection{ 1.0f };
        core::float3 mViewDirection{ 0.0f, 0.0f, -1.0f };

        // Lights, interactions, bolts and mesh shadows.
        eastl::vector<CloudLocalLight> mLocalLights{};
        eastl::vector<CloudInteractionRecord> mInteractions{};

        // Meshes that carve the clouds.
        eastl::vector<core::float4> mHullPlanes{};
        eastl::vector<core::float4> mPathPoints{};
        eastl::hash_map<core::u64, CloudHull> mHulls{};

        eastl::vector<CloudBoltSegment> mBolts{};

        // Shadows meshes cast into the clouds.
        eastl::vector<CloudMeshShadow> mMeshShadows{};
        eastl::vector<ShadowView> mShadowViews{};
        eastl::vector<ShadowCacheEntry> mShadowCache{};
        GeometryViewBatch mCasters{};
        eastl::vector<GeometryCullView> mCasterViews{};

        // The cloud shadow map: cascade centres stay put until the camera moves a quarter of the
        // cascade away, and one cascade refreshes per frame in turn, plus any that moved.
        eastl::array<core::float3, kCloudShadowCascades> mShadowCenters{};
        core::float3 mShadowSun{};
        core::u32 mShadowCascade{};
        core::u32 mShadowUpdates{};// Bit per cascade to write this frame.
        bool mShadowReset{ true };
    };

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_CLOUDS_MODULE_HH
