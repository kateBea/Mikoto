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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_SHADOW_MAPPING_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_SHADOW_MAPPING_MODULE_HH

#include <array>

#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>

#include <Core/Types.hh>
#include <Core/Profiler.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowPages.hh>

#include <Scene/World.hh>
#include <Scene/Camera.hh>

namespace mikoto::renderer {

    /** Shared light budgets used when assigning shadow records and graph resources. */
    constexpr core::u32 kMaxShadowLightsPerType{ 5 };
    constexpr core::u32 kDirectionalCascades{ 4 };
    constexpr core::u32 kMaxShadowRecords{ kMaxShadowLightsPerType * 3 };
    /** Matrices that a record has room for. The levels of the sun's virtual shadow map take records behind those of the lights. */
    constexpr core::u32 kShadowRecordFaces{ 6 };
    constexpr core::u32 kShadowPageRecords{ ( kShadowPageLevels + kShadowRecordFaces - 1 ) / kShadowRecordFaces };
    constexpr core::usize kMaxShadowViews{ kMaxShadowLightsPerType * ( kDirectionalCascades + 6 + 1 ) };

    /**
     * Near cascades are redrawn every frame. Farther cascades alternate frames
     * and keep their previous projection, so receivers sample a matching map.
     */
    constexpr core::u32 kAlwaysRefreshedCascades{ 2 };

    /** Whether a light of this type has the shadow slot this frame. Known before the graph runs
     * ( PrepassModule::PrepareWorld ), so passes can ask it in FGTask::RunsWhen. */
    MKT_NODISCARD auto HasShadowLight( const scene::World *world, LightType type, core::u32 slot = 0 ) -> bool;

    /** Matches ShadowDrawParams ( base/ShadowMap_Helpers.slang ): every shadow-caster shader's push constants. */
    struct ShadowDrawParameters {
        // Buffer addresses.
        core::u64 mScene{};
        core::u64 mInstances{};
        core::u64 mPositions{}; /**< position-only paths: arena ( float3 ) or deformation cache ( float4 ) base; clusters: their list's head */
        core::u64 mRecords{};  /**< ShadowRecord-layout records */
        core::u64 mMaterials{};

        core::u32 mSampler{};
        core::u32 mRecord{};
        core::u32 mFace{};

        core::u32 mCapacity{}; /**< clusters: entries their list has room for */

        core::u64 mPages{}; /**< ShadowPagesFrame, for casters drawn into its pages */
        core::u32 mLevel{};
        core::u32 mPadding{};
    };

    /** One pipeline per light path, for maps of local lights ( radial depth through SV_Depth )
     * and of directional lights ( projected depth, so early depth testing stays on ). */
    struct ShadowCasterPipelines {
        eastl::array<FGPipelineHandle, kGeometryLightPathCount> mLocal{};
        eastl::array<FGPipelineHandle, kGeometryLightPathCount> mDirectional{};
    };

    /** The same for clusters: opaque, then alpha-tested. */
    struct ShadowClusterPipelines {
        eastl::array<FGPipelineHandle, 2> mLocal{};
        eastl::array<FGPipelineHandle, 2> mDirectional{};
    };

    MKT_NODISCARD auto CreateShadowCasterPipelines( FrameGraph &graph, const char *prefix ) -> ShadowCasterPipelines;

    /** Records every light path of one view of @p casters into the bound target, with a pipeline each.
     * @p parameters holds the records, materials, sampler, record and face; the rest is filled here.
     * @return Draws submitted. */
    auto DrawShadowCasters( RasterContext &context, const GeometrySceneInfo &scene, const GeometryViewBatch &casters, core::u32 view,
        const eastl::array<FGPipelineHandle, kGeometryLightPathCount> &pipelines, ShadowDrawParameters &parameters ) -> core::u32;

    /** The same for one view of @p clusters, opaque and alpha-tested. */
    auto DrawShadowClusters( RasterContext &context, const VirtualCulling &clusters, core::u32 view, const eastl::array<FGPipelineHandle, 2> &pipelines,
        ShadowDrawParameters &parameters ) -> void;

    /** Meters the sun's shadow maps can cover. */
    inline constexpr core::f32 kMinimumShadowDistance{ 20.0f };
    inline constexpr core::f32 kMaximumShadowDistance{ 1000.0f };

    /** How large shadow maps are. */
    enum class ShadowMapQuality {
        eLow,
        eMedium,
        eHigh,
    };

    /** Where the sun's shadows of meshes come from. */
    enum class ShadowMethod : core::u32 {
        eConventional, /**< a few maps that cover the view, each with one size of texel */
        eVirtual,      /**< pages as detailed as the picture, kept until something changes ( ShadowPages ) */
        eCount,
    };

    /** How many shadow maps a view drew, and how many it could reuse. */
    struct ShadowDiagnostics {
        std::array<core::u32, 3> mActiveLights{};
        std::array<core::u32, 3> mMappedLights{};
        core::u32 mSubmittedMaps{};
        core::u32 mCasterBatches{};
        core::u32 mSubmittedBatches{};
        core::u32 mReusedCascades{};
        ShadowPagesStatistics mPages{};
    };

    /** A point or spot light's map drawn this frame, for passes that add casters to it. */
    struct LocalShadowView {
        FGTextureHandle mTarget{};

        core::u32 mRecord{};
        core::u32 mFace{};
        core::u32 mSize{};

        core::float4x4 mViewProjection{};
        core::float4 mPositionRange{};
    };

    /** The shadow maps in the graph. */
    struct ShadowMapInfo {
        core::u32 mRecordCount{};
        core::u32 mDirectionalSize{};
        core::u32 mDirectionalCascadeCount{};
        eastl::array<FGTextureHandle, kMaxShadowLightsPerType> mGrassReceiverData{};
        FGBufferHandle mRecordsBuffer{};
        /** Every map is a view of this batch: casters are culled per map on the GPU. */
        const GeometryViewBatch *mViews{};
        ShadowCasterPipelines mPipelines{};
        ShadowClusterPipelines mClusterPipelines{};
        eastl::array<FGTextureHandle, kMaxShadowLightsPerType> mSpot{};

        eastl::fixed_vector<FGTextureHandle, kMaxShadowViews, false> mMaps{};

        eastl::array<eastl::array<FGTextureHandle, 6>, kMaxShadowLightsPerType> mPoint{};
        eastl::array<eastl::array<FGTextureHandle, kDirectionalCascades>, kMaxShadowLightsPerType> mDirectional{};

        eastl::array<core::u32, kMaxShadowLightsPerType> mDirectionalRecords{};
        /**
         * Bit N set: cascade N of that directional slot is redrawn this frame.
         * Passes that add casters into cascades (grass) must skip reused ones.
         */
        eastl::array<core::u32, kMaxShadowLightsPerType> mDirectionalRefreshMasks{};
        eastl::array<core::float3, kMaxShadowLightsPerType> mDirectionalToLight{};

        /** This frame's point and spot maps. */
        eastl::vector<LocalShadowView> mLocalViews{};

        ShadowPagesInfo mPages{}; /**< empty without a virtual shadow map */
        bool mHasPages{};         /**< they hold a sun this frame */
    };

    /** For a task that looks up shadows. */
    auto ReadShadowMaps( FGTask &task, const ShadowMapInfo &shadows ) -> void;

    /** Draws shadow maps for the lights of a view. */
    class ShadowMappingModule final {
    public:
        explicit ShadowMappingModule( ShadowMapQuality quality = ShadowMapQuality::eMedium );

        auto SetScene( const scene::World* scene ) -> void;
        auto SetCamera( const scene::Camera* camera ) -> void;

        auto SetShadowMappDistance( core::f32 distance ) -> void;
        /** Sets the maximum rigid-caster simplification error in shadow texels.
         * @param texels Error budget; zero keeps full-resolution geometry.
         */
        auto SetShadowLodMaxError( core::f32 texels ) -> void;

        /** Configure before graph registration, just like the renderer's resolution. */
        auto RegisterUploadPass( FrameGraph& graph ) -> void;
        auto RegisterShadowMaps( FrameGraph& graph, core::uint2 resolution ) -> void;

        /** Gives the maps of this frame's lights their full size. Maps no light has needed yet stay empty. */
        auto PrepareMaps( FGResourcePreparationContext &context, const ShadowMapInfo &info ) const -> void;

        auto SetCascadedShadowsEnabled( bool enabled ) -> void;

        /** Whether meshes that have clusters cast shadows from them. */
        auto SetVirtualGeometryEnabled( bool enabled, bool withPlants ) -> void;
        auto SetShadowMapsQuality( ShadowMapQuality quality ) -> void;
        auto SetShadowMethod( ShadowMethod method ) -> void;

        /** Whether something averages the picture over frames, which then hides noise. */
        auto SetAveraged( bool enabled ) -> void;

        /** Alternates the far directional cascades between frames.
         * @param enabled When false, every cascade is redrawn every frame.
         */
        auto SetCascadeRotationEnabled( bool enabled ) -> void;

        /** Gets the shadow-space simplification budget.
         * @return Maximum projected position error in texels.
         */
        MKT_NODISCARD auto GetShadowLodMaxError() const -> core::f32;

        MKT_NODISCARD auto GetDiagnostics() const -> const ShadowDiagnostics&;

    private:
        // [Internal types]

        // One map; its index is its view in the caster batch.
        struct View {
            FGTextureHandle mTarget{};

            core::u32 mRecord{};
            core::u32 mFace{};
            core::u32 mSize{};
            bool mHasMeshes{ true }; /**< the sun's meshes may be in its pages instead */
        };

        struct DirectionalCascadeData {
            eastl::array<core::float4x4, kDirectionalCascades> matrices{};
            core::float4 splits{};
        };

        // Projection each directional cascade map was last rendered with.
        struct DirectionalCascadeCache {
            eastl::array<core::float4x4, kDirectionalCascades> mMatrices{};
            core::float3 mDirection{};
            core::f32 mDistance{};
            core::u32 mRecord{};
            bool mIsValid{};
        };

    private:
        // [Internal usage]
        auto SafeLightDirection( core::float3 direction ) -> core::float3;
        auto LightView( core::float3 position, core::float3 direction ) -> core::float4x4;
        auto PointShadowMatrices( core::float3 position, core::f32 radius, core::u32 size ) -> eastl::array<core::float4x4, 6>;
        auto SpotShadowMatrix( core::float3 position, core::float3 direction, core::f32 outerCosine, core::f32 radius ) -> core::float4x4;

        // Tardif: sphere-fit each frustum slice, keep a square orthographic footprint,
        // and snap its light-space center to the final projection's texel grid.
        // Fit in camera space so camera translation cannot change the radius through
        // world-coordinate cancellation. Overlap supports transitions between cascades.
        // https://alextardif.com/shadowmapping.html
        auto BuildDirectionalCascades(
            const core::float4x4& inverseProjection,
            const core::float4x4& inverseView,
            core::f32 nearPlane, core::f32 farPlane,
            core::float3 direction, core::u32 resolution,
            core::f32 distance ) -> DirectionalCascadeData;

        auto RenderShadowMaps( RasterContext& ctx, core::Blackboard& b ) -> void;
        MKT_NODISCARD auto HasShadows() const -> bool;

        auto UploadShadowMaps( TransferContext& ctx, core::Blackboard& b ) -> void;
        auto BuildCasterViews( eastl::vector<GeometryCullView> &views ) const -> void;

    private:
        struct alignas( 16 ) ShadowMapParameters {
            core::float4x4 mViewProjection[kShadowRecordFaces]{};
            core::float4 mCascadeSplits{};
            core::float4 mPositionRange{};
            core::u32 mTextureIDs[6]{};
            core::u32 mFaceCount{};
            core::i32 mLightType{};

            // Constant/slope offsets: meters for directional lights, normalized
            // radial distance for local lights. The shader converts per cascade.
            core::float4 mBias{};

            core::u64 mPages{}; /**< ShadowPagesFrame of the sun; 0 without */
            core::u64 mPadding{};
        };

        const scene::World* mScene{};
        const scene::Camera* mCamera{};

        eastl::vector<View> mViews{};
        GeometryViewBatch mCasters{};
        VirtualCulling mClusters{}; /**< the same views */
        bool mVirtualGeometryEnabled{};
        bool mPlantClustersEnabled{}; /**< what sways in the wind, too */
        ShadowPages mPages{};
        ShadowMethod mMethod{};

        eastl::array<ShadowMapParameters, kMaxShadowRecords + kShadowPageRecords> mRecords{};

        core::uint2 mResolution{};
        core::u32 mDirectionalSize{ 2048 };
        core::u32 mDirectionalCascadeCount{ kDirectionalCascades };
        core::u32 mSpotSize{ 1024 };
        core::u32 mPointSize{ 512 };
        core::f32 mCascadesDistance{ 120 };
        core::f32 mShadowLodMaxError{ .5f };

        eastl::array<DirectionalCascadeCache, kMaxShadowLightsPerType> mCascadeCache{};
        core::u64 mFrameIndex{};

        bool mCascadeRotationEnabled{ true };
        bool mRegistered{};
        ShadowDiagnostics mDiagnostics{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_SHADOW_MAPPING_MODULE_HH
