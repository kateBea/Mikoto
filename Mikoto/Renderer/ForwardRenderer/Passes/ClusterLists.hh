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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_CLUSTER_LISTS_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_CLUSTER_LISTS_HH

#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>

namespace mikoto::renderer {

    /**
     * How a view of this size is cut into clusters: tiles of 64 pixels, and slices in depth.
     * @return Clusters across, down and in depth, and all of them.
     */
    MKT_NODISCARD auto GetClusterGrid( core::uint2 viewSize ) -> core::uint4;

    /** What a frame's lists turned out to hold, a few frames late ( kClusterStatistic* in base/ClusterLists_Helpers.slang ). */
    struct ClusterListStatistics {
        core::u32 mNeeded{};       /**< entries of all lists together */
        core::u32 mMostInCluster{};
        core::u32 mCapacity{};     /**< entries there is room for */
    };

    /** How one kind of item gets into the clusters. */
    struct ClusterBinningDescription {
        /** Calls BinClusterItem for each item and slice. */
        core::cstr mShader{};

        /** Whether pixels need the items of a cluster in ascending order. */
        bool mIsSorted{};

        /** Declares what the shader reads besides the clusters and the camera. */
        eastl::function<void( FGTask & )> mReads{};

        /** The buffer the shader finds its items with ( ClusterListParameters::mItems ). */
        FGBufferHandle mItems{};
        eastl::function<core::u32()> mItemCount{};

        /** Without work the lists keep their last contents; empty means always. */
        FGTask::WorkCondition mRunsWhen{};
    };

    /**
     * For each cluster of a view the items that reach it: lights or decals. The lists share one pool that
     * follows the scene: it grows to half more than the last frames needed, and until then lists that
     * found no room are cut short. The passes are in base/ClusterLists_Helpers.slang.
     */
    class ClusterLists final {
    public:
        auto CreateResources( FrameGraph &graph, eastl::string_view name, eastl::string_view group ) -> void;

        /** The task that calls Resize declares it here. */
        auto DeclareResize( FGTask &task ) const -> void;

        /** Makes room for every cluster and for what is expected; before anything takes the buffers' addresses. */
        auto Resize( TransferContext &context, core::u32 clusterCount ) -> void;

        /** Builds the lists, once the clusters' bounds and the items are there. */
        auto RegisterBinning( FrameGraph &graph, const ClusterBinningDescription &description ) -> void;

        /** Declares that a task looks items up. */
        auto DeclareReads( FGTask &task ) const -> void;

        MKT_NODISCARD auto GetLists() const -> FGBufferHandle;
        MKT_NODISCARD auto GetIndices() const -> FGBufferHandle;
        MKT_NODISCARD auto GetCapacity() const -> core::u32;
        MKT_NODISCARD auto GetStatistics() const -> const ClusterListStatistics &;

    private:
        // [Internal types]
        enum class Stage : core::u32 {
            eClear,
            eCount,
            eAllocate,
            eFill,
            eSort,
        };

    private:
        // [Internal usage]
        auto RegisterStage( FrameGraph &graph, Stage stage, const ClusterBinningDescription &description ) -> void;

    private:
        eastl::string mName{};
        eastl::string mPassGroup{};

        FGBufferHandle mLists{};   /**< first entry and count per cluster */
        FGBufferHandle mIndices{}; /**< the pool */
        FGBufferHandle mStatisticsBuffer{};
        FGBufferHandle mReadback{};

        core::u32 mCapacity{};
        ClusterListStatistics mStatistics{};
    };
}

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_CLUSTER_LISTS_HH
