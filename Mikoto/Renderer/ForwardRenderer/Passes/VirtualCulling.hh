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


#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_VIRTUAL_CULLING_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_VIRTUAL_CULLING_HH

#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/functional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/GeometryTypes.hh>
#include <Renderer/Core/VirtualGeometryTypes.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryArena.hh>
#include <Renderer/ForwardRenderer/Passes/PartitionCulling.hh>
#include <Renderer/VirtualGeometry/VirtualGeometryWorld.hh>

namespace mikoto::renderer {

    class GeometryWorld;

    /** What a view's clusters are tested against besides its frustum. */
    enum class VirtualPhase : core::u32 {
        eFirst, /**< the depth of the last frame */
        eSecond, /**< the depth that the first phase drew, for what the last frame's hid */
    };

    /** The lists that a view's clusters are sorted into. */
    enum class VirtualList : core::u32 {
        eOpaque,
        eMask,
        eSmall, /**< opaque ones for VirtualRaster_Comp, when asked for */
    };

    struct VirtualCullingDescription {
        eastl::string_view mName{};
        eastl::string_view mPassGroup{};
        core::u32 mMaximumViews{ 1 };
        bool mHasOcclusion{};    /**< two phases instead of one */
        bool mListsSmall{};      /**< sorts out what a compute shader draws faster ( VirtualList::eSmall ) */
        bool mIsLight{};         /**< views of lights, which also see what only casts a shadow */
        FGBufferHandle mAfter{}; /**< written by the pass that prepares the views */
    };

    /** A finished frame's clusters, read back a frame or two late. */
    struct VirtualCullCounts {
        core::u32 mClusters{};
        core::u32 mTriangles{};
    };

    /**
     * Finds the clusters that a group of views draws, on the GPU ( base/VirtualCulling.slang ), and lists them for mesh
     * shaders, a list for each phase, view and class. It also tells the world which groups the views would like to have.
     *
     * Register, then RegisterPhase for each phase before what draws it, then RegisterReadback.
     */
    class VirtualCulling final {
    public:
        /** Fills this frame's views at upload time, after CPU frame preparation. */
        using ViewSource = eastl::function<void( eastl::vector<GeometryCullView> & )>;

        /** The pyramid of the last frame, whose picture is still there; disabled when it doesn't fit this one. */
        using HistorySource = eastl::function<GeometryHiZFrame( TransferContext & )>;

        /** Null while there is none. Views of one culling belong to one world. */
        auto SetWorld( GeometryWorld *world ) -> void;
        auto SetViewSource( ViewSource source ) -> void;

        /** Asked before every frame, when set: whether to cull at all. */
        auto SetCondition( eastl::function<bool()> condition ) -> void;
        /** Buffers that the views name and culling reads ( GeometryCullView::mShadowPages ). Before Register. */
        auto SetReads( eastl::span<const FGBufferHandle> buffers ) -> void;
        /**
         * Culls only chosen instances, also those that are far enough for a card or only cast shadows. Before Register.
         * @param marks How many slots follow, then a number for each instance slot, above 0 for the chosen ones.
         */
        auto SetMarks( FGBufferHandle marks ) -> void;

        /** Occlusion only: @p pyramid is what each phase tests against, described by @p source in the first and @p record in the second. */
        auto SetOcclusion( FGTextureHandle pyramid, FGBufferHandle record, HistorySource source ) -> void;

        /** Clusters that face away are left out; not for views that are looked at from elsewhere. */
        auto SetSkipsTurned( bool enabled ) -> void;

        auto Register( FrameGraph &graph, const VirtualCullingDescription &description ) -> void;
        auto RegisterPhase( FrameGraph &graph, VirtualPhase phase ) -> void;
        auto RegisterReadback( FrameGraph &graph ) -> void;

        /** Declares what Draw needs, for the stage that reads the lists. */
        auto Use( FGTask &task, FGPipelineStage stage ) const -> void;

        /** Draws a list with a group for each entry; the pipeline and its parameters are set. */
        auto Draw( RasterContext &context, VirtualPhase phase, core::u32 view, VirtualList list ) const -> void;
        auto Draw( ComputeContext &context, VirtualPhase phase, core::u32 view, VirtualList list ) const -> void;

        /** Whether anything is culled this frame. Known once the world is prepared. */
        MKT_NODISCARD auto IsActive() const -> bool;
        MKT_NODISCARD auto ListsSmall() const -> bool;

        // A list, for the parameters of its shader. Entries count from the first of all lists, which share a buffer.
        MKT_NODISCARD auto GetClusters( PassContext &context, VirtualPhase phase, core::u32 view, VirtualList list ) const -> core::u64;
        MKT_NODISCARD auto GetHead( PassContext &context, VirtualPhase phase, core::u32 view, VirtualList list ) const -> core::u64;
        MKT_NODISCARD auto GetFirstEntry( VirtualPhase phase, core::u32 view, VirtualList list ) const -> core::u32;
        MKT_NODISCARD auto GetAllClusters() const -> FGBufferHandle;
        MKT_NODISCARD auto GetCapacity() const -> core::u32;

        MKT_NODISCARD auto GetCounts() const -> const VirtualCullCounts &;
        MKT_NODISCARD auto GetWorldStatistics() const -> VirtualGeometryStatistics;
        /** Of the world's meshes themselves, beside their clusters. */
        MKT_NODISCARD auto GetMeshMemory() const -> GeometryArenaMemory;

    private:
        // [Internal types]

        /** Room in the lists. It follows what the last frames wanted. */
        struct Capacities {
            core::u32 mNodes{ 1u << 14 };
            core::u32 mGroups{ 1u << 15 };
            core::u32 mClusters{ 1u << 16 };
            core::u32 mLater{ 1u << 16 };
        };

    private:
        // [Internal usage]
        auto Upload( TransferContext &context, core::Blackboard &blackboard ) -> void;
        auto Traverse( ComputeContext &context, VirtualPhase phase ) const -> void;
        auto Dispatch( ComputeContext &context, FGPipelineHandle pipeline, VirtualPhase phase, core::u32 round, const core::uint3 &groups ) const -> void;
        auto ReadBack( const FGResourceManager &manager ) -> void;

        MKT_NODISCARD auto GetPhaseCount() const -> core::u32;
        MKT_NODISCARD auto GetListsPerView() const -> core::u32;
        MKT_NODISCARD auto GetList( VirtualPhase phase, core::u32 view, VirtualList list ) const -> core::u32;
        MKT_NODISCARD auto GetArguments( VirtualPhase phase, core::u32 view, VirtualList list ) const -> core::u32;

    private:
        GeometryWorld *mWorld{};
        ViewSource mSource{};
        HistorySource mHistory{};
        eastl::function<bool()> mCondition{};
        eastl::fixed_vector<FGBufferHandle, 2> mReads{};
        FGBufferHandle mMarks{};
        bool mSkipsTurned{ true };

        // As registered.
        eastl::string mName{};
        eastl::string mPassGroup{};
        core::u32 mMaximumViews{};
        bool mHasOcclusion{};
        bool mListsSmall{};
        bool mIsLight{};

        // This frame.
        eastl::vector<GeometryCullView> mViews{};
        core::u32 mGroupCount{};
        Capacities mCapacities{};
        Capacities mWantedCapacities{}; /**< from the next frame on */

        PartitionCulling mPartitions{};
        FGTextureHandle mPyramid{};
        FGBufferHandle mPyramidRecord{}; /**< GeometryHiZFrame */
        FGBufferHandle mFrame{};         /**< VirtualCullFrame, the last frame's pyramid, then the views */
        FGBufferHandle mNodes{};
        FGBufferHandle mGroups{};
        FGBufferHandle mClusters{};
        FGBufferHandle mHeads{};
        FGBufferHandle mDraws{};
        FGBufferHandle mWanted{};

        // Copies the CPU reads.
        FGBufferHandle mHeadsReadback{};
        FGBufferHandle mDrawsReadback{};
        FGBufferHandle mWantedReadback{};
        bool mIsFirst{ true };
        VirtualCullCounts mCounts{};

        FGPipelineHandle mResetPipeline{};
        FGPipelineHandle mInstancePipeline{};
        FGPipelineHandle mNodePipeline{};
        FGPipelineHandle mClusterPipeline{};
        FGPipelineHandle mLaterPipeline{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_VIRTUAL_CULLING_HH
