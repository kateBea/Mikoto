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


#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_SHADOW_PAGES_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_SHADOW_PAGES_HH

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/VirtualCulling.hh>

#include <Scene/Camera.hh>

namespace mikoto::renderer {

    enum class ShadowMapQuality;

    /** Each level is twice as wide as the last; as many as shadow records have room for. */
    inline constexpr core::u32 kShadowPageLevels{ 12 };

    /** What a finished frame did with its pages, a frame or two late. */
    struct ShadowPagesStatistics {
        core::u32 mCapacity{};
        core::u32 mWanted{}; /**< by the picture; more than there is room for means coarser shadows */
        core::u32 mDrawn{};
    };

    /** For whoever looks up shadows. */
    struct ShadowPagesInfo {
        FGBufferHandle mFrame{}; /**< ShadowPagesFrame of base/ShadowPages.slang */
        FGBufferHandle mTable{};
        FGBufferHandle mPool{};
    };

    /**
     * The sun's virtual shadow map ( base/ShadowPages.slang ): only pages that the picture looks up exist, at the detail it
     * sees, and only those whose casters changed are drawn again. It holds meshes; what else casts shadows stays in the
     * cascades, and receivers multiply the two.
     *
     * Everything is decided on the GPU. The CPU tells it where the camera and the sun are, and which casters changed.
     */
    class ShadowPages final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Shadows" };

        auto SetScene( const scene::World *scene ) -> void;

        /** Before registering. */
        auto SetQuality( ShadowMapQuality quality ) -> void;
        auto SetVirtualGeometryEnabled( bool enabled, bool withPlants ) -> void;

        /** Whether something averages the picture over frames, which then hides the noise of soft shadows. */
        auto SetAveraged( bool enabled ) -> void;

        /**
         * This frame's sun and camera, before Upload. The matrices of the levels, which @p matrices receives, belong into
         * the shadow records.
         */
        auto Prepare( const scene::Camera &camera, const core::float4x4 &lightView, core::f32 sunRadius, core::uint2 resolution,
            eastl::span<core::float4x4, kShadowPageLevels> matrices ) -> void;
        /** Without a sun that casts shadows. */
        auto Skip() -> void;

        /** After the G-buffer: far away the depth buffer is too coarse. @p records are the shadow records. */
        auto Register( FrameGraph &graph, FGBufferHandle records, core::uint2 resolution ) -> void;

        /** Whether this frame's passes run. Known before the graph runs, unlike IsActive. */
        MKT_NODISCARD auto IsPlanned() const -> bool;

        /** Whether this frame has a sun to draw, once Prepare or Skip was called. */
        MKT_NODISCARD auto IsActive() const -> bool;
        MKT_NODISCARD auto GetStatistics() const -> const ShadowPagesStatistics &;

    private:
        // [Internal types]

        /** ShadowPagesFrame of base/ShadowPages.slang. */
        struct alignas( 16 ) Frame {
            core::float4 mRight{};
            core::float4 mDown{};
            core::float4 mForward{};
            core::float4 mEye{};

            core::u64 mTable{};
            core::u64 mPool{};
            core::u64 mWanted{};
            core::u64 mOwners{};
            core::u64 mLists{};
            core::u64 mCounts{};
            core::u64 mStale{};
            core::u64 mDrawn{};

            core::u32 mLevels{ kShadowPageLevels };
            core::u32 mPoolPages{};
            core::f32 mBias{};
            core::u32 mFlags{};

            core::u32 mFrame{};
            core::u32 mNoise{};
            core::u32 mRays{};
            core::f32 mSunRadius{};

            eastl::array<glm::ivec4, 16> mOrigins{};
        };

    private:
        // [Internal usage]
        auto CreateResources( FrameGraph &graph ) -> void;
        auto RegisterUpdate( FrameGraph &graph, core::uint2 resolution ) -> void;
        auto RegisterCulling( FrameGraph &graph, FGBufferHandle records ) -> void;
        auto RegisterDraw( FrameGraph &graph, FGBufferHandle records ) -> void;

        auto Upload( TransferContext &context ) -> void;
        auto BuildViews( eastl::vector<GeometryCullView> &views ) const -> void;
        auto Draw( RasterContext &context, const GeometrySceneInfo &scene, FGBufferHandle records ) const -> void;
        auto ReadBack( const FGResourceManager &manager ) -> void;

    private:
        const scene::World *mScene{};
        GeometryWorld *mWorld{};
        GeometryViewBatch mCasters{};
        VirtualCulling mClusters{}; /**< the same views */

        // Settings.
        core::u32 mPoolPages{ 2048 };
        core::u32 mRays{ 8 };
        core::f32 mQualityBias{};
        bool mVirtualGeometryEnabled{};
        bool mPlantClustersEnabled{}; /**< what sways in the wind, too */
        bool mIsAveraged{};

        // This frame.
        Frame mFrame{};
        eastl::array<core::float4x4, kShadowPageLevels> mMatrices{};
        core::u64 mFrameAddress{};
        core::u32 mBoxCount{};
        bool mIsActive{};
        bool mIsReset{ true };

        // What the pages were drawn with.
        core::float3 mDirection{};
        core::f32 mDepthStart{};
        core::u64 mChangeFrame{};

        core::f32 mShortageBias{}; /**< coarser until the wanted pages fit */
        ShadowPagesStatistics mStatistics{};

        // Resources.
        ShadowPagesInfo mInfo{};
        FGBufferHandle mWanted{};
        FGBufferHandle mOwners{};
        FGBufferHandle mLists{};
        FGBufferHandle mCounts{};
        FGBufferHandle mStale{};
        FGBufferHandle mDrawn{};
        FGBufferHandle mBoxes{};
        FGBufferHandle mCountsReadback{};

        FGPipelineHandle mResetPipeline{};
        FGPipelineHandle mWantedPipeline{};
        FGPipelineHandle mStalePipeline{};
        FGPipelineHandle mUpdatePipeline{};
        FGPipelineHandle mTakePipeline{};
        FGPipelineHandle mMarksPipeline{};
        FGPipelineHandle mEmptyPipeline{};
        eastl::array<FGPipelineHandle, kGeometryLightPathCount> mCasterPipelines{};
        eastl::array<FGPipelineHandle, 2> mClusterPipelines{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_SHADOW_PAGES_HH
