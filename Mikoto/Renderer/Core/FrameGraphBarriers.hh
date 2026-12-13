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

#ifndef MIKOTO_RENDERER_CORE_FRAME_GRAPH_BARRIERS_HH
#define MIKOTO_RENDERER_CORE_FRAME_GRAPH_BARRIERS_HH

#include <EASTL/span.h>
#include <EASTL/utility.h>

#include <Core/Core.hh>

#include <Renderer/Core/FrameGraphPass.hh>
#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Rhi/CommandList.hh>

namespace mikoto::renderer {

    /** A resource and the scope its barrier must bring it to: the layout, stages and accesses of its next uses. */
    using FGPassBarrier = eastl::pair<FGResource *, FGBarrierHistory>;

    /** Synchronization scope of one declared use: its layout, stages and accesses. */
    MKT_NODISCARD auto GetUseScope( FGResourceType type, const FGResourceTrack &usage ) -> FGBarrierHistory;

    /** Whether two uses of one resource can stand behind the same barrier: both only read, or both
     * write concurrently ( FGResourceAccess::eWriteConcurrent ), in the same layout. */
    MKT_NODISCARD auto AreSharedReads( const FGBarrierHistory &first, const FGBarrierHistory &second ) -> bool;

    /** Visits the uses a pass's barriers come from, as ( handle, use ): a frame declaration replaces the static one. */
    template<typename Visitor>
    auto ForEachPassUse( const FrameGraphPass &pass, Visitor &&visit ) -> void {
        for ( const auto &[handle, usage]: pass.mResourceUsages ) {
            if ( !pass.mFrameResourceUsages.contains( handle ) ) {
                visit( handle, usage );
            }
        }

        for ( const auto &[handle, usage]: pass.mFrameResourceUsages ) {
            visit( handle, usage );
        }
    }

    /**
     * Records the given transitions in one call. Each starts from the most recent scope
     * known for the resource (this list's own recorded use, else the graph's history)
     * and ends at the given scope. With @p skipCoveredReads, read-after-read barriers
     * already covered by the history are skipped. Histories advance only for recorded barriers.
     */
    auto RecordPassBarriers( rhi::ICommandList &commands, eastl::span<const FGPassBarrier> barriers, bool skipCoveredReads ) -> void;
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_FRAME_GRAPH_BARRIERS_HH
