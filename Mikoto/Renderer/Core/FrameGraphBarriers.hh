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

#include <Renderer/Core/FrameGraphCompiler.hh>
#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Rhi/CommandList.hh>

namespace mikoto::renderer {

    /** A resource and the use a pass declared for it. */
    using FGPassBarrier = eastl::pair<FGResource *, FGBarrier>;

    /** Synchronization scope of one declared use: its layout, stages and accesses. */
    MKT_NODISCARD auto GetUseScope( FGResourceType type, const FGResourceTrack &usage ) -> FGBarrierHistory;

    /**
     * Records the transitions a pass needs before it runs. Each starts from the most
     * recent scope known for the resource (this list's own recorded use, else the
     * graph's history) and ends at the declared use. Read-after-read barriers already
     * covered by the history are skipped. Histories advance only for recorded barriers.
     */
    auto RecordPassBarriers( rhi::ICommandList &commands, eastl::span<const FGPassBarrier> barriers ) -> void;
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_FRAME_GRAPH_BARRIERS_HH
