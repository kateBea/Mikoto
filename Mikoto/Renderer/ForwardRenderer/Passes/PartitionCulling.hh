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


#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_PARTITION_CULLING_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_PARTITION_CULLING_HH

#include <EASTL/functional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>

namespace mikoto::renderer {

    class ComputeContext;
    class PassContext;
    class TransferContext;

    struct PartitionCullingDescription {
        FGBufferHandle mViews{};       /**< what each view is, beginning with a GeometryCullView */
        core::u32 mViewOffset{};       /**< bytes before the first */
        core::u32 mViewStride{};

        // With occlusion: the pyramid that GeometryCullView::mHiZFrame describes, and that record.
        FGTextureHandle mPyramid{};
        FGBufferHandle mPyramidRecord{};

        FGBufferHandle mStatistics{};  /**< camera culling counters that count what is left out; optional */
        eastl::span<const FGBufferHandle> mReads{}; /**< buffers that the views name */
        eastl::function<bool()> mCondition{};       /**< whether to cull at all; optional */
    };

    /**
     * Lists the partitions of a world's instances ( InstancePartitions ) that a group of views may see. The pass that tests
     * instances then runs over that list, a group for each entry ( LoadPartitionSlot in base/Geometry_Types.slang ).
     *
     * Create; Prepare in the pass that uploads the views; Register after it; then Use and Dispatch in the pass that tests.
     */
    class PartitionCulling final {
    public:
        auto Create( FrameGraph &graph, eastl::string_view name, eastl::string_view group ) -> void;

        /** Declares what Prepare needs. */
        auto UsePrepare( FGTask &task ) const -> void;
        auto Prepare( TransferContext &context, core::u32 partitions, core::u32 views ) -> void;

        auto Register( FrameGraph &graph, const PartitionCullingDescription &description ) -> void;

        /** Declares what Dispatch and the shader need. */
        auto Use( FGTask &task ) const -> void;
        /** A group for each entry; the pipeline and its parameters are set. */
        auto Dispatch( ComputeContext &context ) const -> void;
        MKT_NODISCARD auto GetList( PassContext &context ) const -> core::u64;

    private:
        eastl::string mName{};
        eastl::string mPassGroup{};
        PartitionCullingDescription mDescription{};
        FGBufferHandle mList{};
        FGBufferHandle mPartitions{};
        FGBufferHandle mPartitionSlots{};
        FGPipelineHandle mPipeline{};

        // This frame.
        core::u32 mPartitionCount{};
        core::u32 mViewCount{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_PARTITION_CULLING_HH
