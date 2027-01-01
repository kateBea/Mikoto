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

#ifndef MIKOTO_GRAPHICS_SHADOW_MAPPING_MODULE_HH
#define MIKOTO_GRAPHICS_SHADOW_MAPPING_MODULE_HH

#include <array>

#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Modules/Geometry/GeometryModule.hh>
#include <Graphics/Modules/Lighting/KeptShadows.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::graphics {

    class HairModule;
    struct LightParameters;
    struct PrepassModuleInfo;
    class RayTracingModule;
    struct RenderGraphKey;
    struct ViewFrame;

    // =================================================
    // Shadow maps
    // =================================================

    /** Suns that cast shadows, in the order the scene stores them. */
    constexpr core::u32 kMaxShadowSuns{ 5 };
    constexpr core::u32 kDirectionalCascades{ 4 };
    /** A record for each sun, then one for each lamp. */
    constexpr core::u32 kMaxShadowRecords{ kMaxShadowSuns + kMaxShadowLamps };
    /** Matrices that a record has room for. The levels of the sun's virtual shadow map take records behind those of the lights. */
    constexpr core::u32 kShadowRecordFaces{ 6 };
    constexpr core::u32 kShadowPageRecords{ ( kShadowPageLevels + kShadowRecordFaces - 1 ) / kShadowRecordFaces };

    /** The first sun keeps what stands still in all of its cascades ( KeptCascade ). */
    constexpr core::u32 kKeptCascades{ kDirectionalCascades };

    /** Maps and parts of maps that a frame draws at most. */
    constexpr core::usize kMaxShadowViews{ kMaxShadowSuns * kDirectionalCascades + kKeptCascades * KeptCascade::kMostAreas + kMostLampFaces };

    /** Suns whose visibility is worked out for the whole picture before it is shaded ( SunShadowModule ). */
    constexpr core::u32 kSunLayers{ 2 };

    /** Whether more than @p slot lights of this type may cast shadows. Known before the graph runs
     * ( PrepassModule::PrepareWorld ), so passes can ask it in FGTask::RunsWhen. */
    MKT_NODISCARD auto HasShadowLight( const scene::World *world, LightType type, core::u32 slot = 0 ) -> bool;

    /** Whether a point, spot or area light may. */
    MKT_NODISCARD auto HasLampShadows( const scene::World *world ) -> bool;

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

    /** How large shadow maps are, and from High on whether shadows get softer the farther they fall. */
    enum class ShadowMapQuality {
        eLow,
        eMedium,
        eHigh,
        eUltra,
        eCount,
    };

    /** Whether the filter is as wide as a light's size makes the edge. */
    MKT_NODISCARD auto HasSoftShadows( ShadowMapQuality quality ) -> bool;

    /** Where the sun's shadows of meshes come from. */
    enum class ShadowMethod : core::u32 {
        eConventional, /**< a few maps that cover the view, each with one size of texel */
        eVirtual,      /**< pages as detailed as the picture, kept until something changes ( ShadowPages ) */
        eCount,
    };

    /** How many shadow maps a view drew, and how many it could keep. By type of light: suns, points, spots, areas. */
    struct ShadowDiagnostics {
        std::array<core::u32, 4> mActiveLights{};
        std::array<core::u32, 4> mMappedLights{};
        core::u32 mSubmittedMaps{};
        core::u32 mCasterBatches{};
        core::u32 mSubmittedBatches{};
        core::u32 mKeptMaps{}; /**< faces of lamps and cascades that hold what they held before */
        ShadowPagesStatistics mPages{};

        eastl::array<core::f32, kDirectionalCascades> mCascadeEnds{};   /**< meters from the camera; 0 without a sun */
        eastl::array<core::f32, kDirectionalCascades> mCascadeTexels{}; /**< how large a texel is there, in meters */
    };

    /** A lamp's face that is drawn this frame, for passes that add casters to it. */
    struct LocalShadowView {
        ShadowTile mTile{};
        core::u32 mRecord{};
        core::u32 mFace{};

        core::float4x4 mViewProjection{};
        core::float4 mPositionRange{};
    };

    /** The shadow maps in the graph. */
    struct ShadowMapInfo {
        core::u32 mRecordCount{};
        core::u32 mDirectionalSize{};
        core::u32 mDirectionalCascadeCount{};
        FGBufferHandle mRecordsBuffer{};

        /** The suns' visibility at every pixel, and what blades of grass add to it; written by SunShadowModule. */
        eastl::array<FGTextureHandle, kSunLayers> mSunLayers{};
        eastl::array<FGTextureHandle, kSunLayers> mGrassLayers{};

        /** Every map is a view of this batch: casters are culled per map on the GPU. */
        const GeometryViewBatch *mViews{};
        ShadowCasterPipelines mPipelines{};
        ShadowClusterPipelines mClusterPipelines{};

        /** Everything receivers look up: the suns' cascades and the lamps' atlas. */
        eastl::fixed_vector<FGTextureHandle, kMaxShadowSuns * kDirectionalCascades + 1, false> mMaps{};
        eastl::array<eastl::array<FGTextureHandle, kDirectionalCascades>, kMaxShadowSuns> mDirectional{};
        FGTextureHandle mAtlas{};
        eastl::array<FGTextureHandle, kKeptCascades> mKept{}; /**< what stands still in the first sun's cascades */

        eastl::array<core::u32, kMaxShadowSuns> mDirectionalRecords{};
        eastl::array<core::float3, kMaxShadowSuns> mDirectionalToLight{};
        eastl::array<core::f32, kMaxShadowSuns> mDirectionalTangents{}; /**< of half the angle that the sun takes in the sky */

        /** This frame's faces of lamps. */
        eastl::vector<LocalShadowView> mLocalViews{};

        ShadowPagesInfo mPages{}; /**< empty without a virtual shadow map */
        bool mHasPages{};         /**< they hold a sun this frame */
    };

    /** For a task that looks up shadows. */
    auto ReadShadowMaps( FGTask &task, const ShadowMapInfo &shadows ) -> void;
    /** The same for one that shades what the picture shows, and may take the suns' layers. */
    auto ReadSunLayers( FGTask &task, const ShadowMapInfo &shadows ) -> void;

    /** Draws shadow maps for the lights of a view. */
    class ShadowMappingModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Shadows" };

        explicit ShadowMappingModule( ShadowMapQuality quality = ShadowMapQuality::eMedium );

        auto Prepare( const ViewFrame &frame, const HairModule &hair ) -> void;

        /** Sets the maximum rigid-caster simplification error in shadow texels.
         * @param texels Error budget; zero keeps full-resolution geometry.
         */
        auto SetShadowLodMaxError( core::f32 texels ) -> void;

        /** Configure before graph registration, just like the renderer's resolution. */
        auto RegisterUploadPass( FrameGraph& graph ) -> void;
        auto RegisterShadowMaps( FrameGraph& graph, core::uint2 resolution ) -> void;

        /** Gives the maps of this frame's lights their full size. Maps no light has needed yet stay empty. */
        auto PrepareMaps( FGResourcePreparationContext &context, const ShadowMapInfo &info ) const -> void;

        /** What stays for the graph's life; before the passes are registered. */
        auto Configure( const RenderGraphKey &key ) -> void;

        /** Gets the shadow-space simplification budget.
         * @return Maximum projected position error in texels.
         */
        MKT_NODISCARD auto GetShadowLodMaxError() const -> core::f32;

        MKT_NODISCARD auto GetDiagnostics() const -> const ShadowDiagnostics&;
        MKT_NODISCARD auto GetCascadeCount() const -> core::u32;

    private:
        auto SetQuality( ShadowMapQuality quality ) -> void;
        // [Internal types]

        // One map or a part of one; its index is its view in the caster batch.
        struct View {
            FGTextureHandle mTarget{};
            core::u32 mRecord{};
            core::u32 mFace{};

            core::u32 mSize{}; /**< texels across the light's whole view */
            KeptCascade::Pieces mPieces{}; /**< where they lie in the target */
            core::float4x4 mArea{ 1.0f };  /**< what of it is drawn, for culling */

            core::u32 mCasters{}; /**< kGeometryCullStillBit or kGeometryCullMovingBit, or everything */
            core::u32 mLeftOutObject{};
            core::u32 mKept{ ~core::u32{} }; /**< the kept map that this one starts from */
            bool mIsSun{};
            bool mHasMeshes{ true }; /**< the sun's meshes may be in its pages instead */
        };

        struct DirectionalCascadeData {
            eastl::array<core::float4x4, kDirectionalCascades> matrices{};
            eastl::array<CascadeFit, kDirectionalCascades> fits{};
            core::float4 splits{};
        };

    private:
        // [Internal usage]
        auto SafeLightDirection( core::float3 direction ) -> core::float3;
        auto LightView( core::float3 position, core::float3 direction ) -> core::float4x4;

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

        /** Draws the views into kept maps, or all others. */
        auto RenderShadowMaps( RasterContext& ctx, core::Blackboard& b, bool isKept ) -> void;
        auto AddSun( TransferContext &context, ShadowMapInfo &shadows, const LightParameters &light ) -> void;
        auto AddLamps( TransferContext &context, ShadowMapInfo &shadows, const PrepassModuleInfo &lights ) -> void;
        MKT_NODISCARD auto KeepsCascades() const -> bool;
        auto ForgetMaps() -> void;
        MKT_NODISCARD auto HasShadows() const -> bool;

        auto UploadShadowMaps( TransferContext& ctx, core::Blackboard& b ) -> void;
        auto BuildCasterViews( eastl::vector<GeometryCullView> &views ) const -> void;

    private:
        // Matches ShadowRecord in base/ShadowMap_Helpers.slang.
        struct alignas( 16 ) ShadowMapParameters {
            core::float4x4 mViewProjection[kShadowRecordFaces]{};
            core::float4 mCascadeSplits{};
            core::float4 mPositionRange{};
            core::u32 mTextureIDs[6]{};
            core::u32 mFaceCount{};
            core::i32 mLightType{};

            // Constant/slope offsets: meters for directional lights, normalized
            // radial distance for local lights. The shader converts per cascade.
            // Then the light's size, and how far a lamp's shadow has faded in.
            core::float4 mBias{};

            core::u64 mPages{}; /**< ShadowPagesFrame of the sun; 0 without */
            core::u32 mAtlas{};
            core::u32 mFlags{};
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
        ShadowMapQuality mQuality{ ShadowMapQuality::eMedium };
        core::u32 mDirectionalSize{ 2048 };
        bool mAreCascadesEnabled{ true };
        core::f32 mCascadesDistance{ 120 };
        core::f32 mShadowLodMaxError{ .5f };

        eastl::array<KeptCascade, kKeptCascades> mKeptCascades{};
        LampShadows mLamps{};
        FGPipelineHandle mCopyPipeline{};
        core::u32 mFrameIndex{};

        bool mIsAveraged{};
        bool mAreMeshesVisible{ true };
        ShadowDiagnostics mDiagnostics{};
    };

    // =================================================
    // Shadows of the sun
    // =================================================

    /** Meters that small shadows from the picture itself reach at most. */
    inline constexpr core::f32 kMaximumContactShadow{ 1.0f };

    /** The images of one sun; SunShadowModule. */
    struct SunShadowImages {
        FGTextureHandle mVisibility{}; /**< from the maps or from rays, with the width of the shadow's edge */

        // With rays, which are averaged over frames.
        FGTextureHandle mAccumulated{};
        FGTextureHandle mHistory{};
    };

    /** What the traced shadows of the suns share. */
    struct SunShadowInfo {
        eastl::array<SunShadowImages, kSunLayers> mSuns{};
        FGBufferHandle mRayFrame{}; /**< SunShadowRayFrame of base/SunShadowRays.slang */
    };

    /**
     * Works out how much of the sun every pixel sees, once, before anything is shaded: from the shadow maps or from
     * rays, smoothed as wide as the shadow's edge is there, with small shadows that maps are too coarse for from a short
     * walk through the depth buffer. Shading reads the result ( ShadowMapInfo::mSunLayers ); glass, water and the
     * samples of a pixel that show something else look up the maps themselves.
     */
    class SunShadowModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Shadows" };

        explicit SunShadowModule( core::uint2 size );

        auto Prepare( const ViewFrame &frame ) -> void;

        /** What stays for the graph's life; before the passes are registered. */
        auto Configure( const RenderGraphKey &key ) -> void;

        /** The next frame has nothing to average with. */
        auto ResetHistory() -> void;

        /** Before the shadow records, which name the layers. After grass, whose blades get one of their own. */
        auto CreateLayers( FrameGraph &graph, bool usesRays ) -> void;
        /** After everything that casts into the maps. @p rays Traces the shadows if there is one, and after its scene is built. */
        auto RegisterPasses( FrameGraph &graph, RayTracingModule *rays ) -> void;

        /** Gives the images of this frame's suns their full size. */
        auto PrepareImages( FGResourcePreparationContext &context, const core::Blackboard &blackboard ) const -> void;

    private:
        // [Internal usage]
        MKT_NODISCARD auto HasSun( core::u32 sun ) const -> bool;
        MKT_NODISCARD auto HasGround() const -> bool;

        auto RegisterRays( FrameGraph &graph, RayTracingModule &rays ) -> void;
        auto RegisterEvaluation( FrameGraph &graph, core::u32 sun ) -> void;
        auto RegisterAccumulation( FrameGraph &graph, core::u32 sun ) -> void;
        auto RegisterFinish( FrameGraph &graph, core::u32 sun ) -> void;

    private:
        core::uint2 mSize{};
        const scene::World *mScene{};
        const RayTracingModule *mRays{};

        bool mIsSoft{};
        bool mIsAveraged{};
        core::f32 mContactLength{ 0.2f };
        core::u32 mFrame{};

        eastl::array<bool, kSunLayers> mHasHistory{};

        FGPipelineHandle mEvaluatePipeline{};
        FGPipelineHandle mAccumulatePipeline{};
        FGPipelineHandle mFinishPipeline{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_SHADOW_MAPPING_MODULE_HH
