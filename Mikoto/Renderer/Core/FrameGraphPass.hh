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

#ifndef MIKOTO_RENDERER_CORE_FRAME_GRAPH_PASS_HH
#define MIKOTO_RENDERER_CORE_FRAME_GRAPH_PASS_HH

#include <source_location>

#include <EASTL/string.h>
#include <EASTL/functional.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Blackboard.hh>

#include <Renderer/Rhi/CommandList.hh>
#include <Renderer/Core/FrameGraphTypes.hh>

namespace mikoto::renderer {
    class FGNodeBuilder;
    class FGPassRecording;

    using FGFrameResourceSetup = eastl::function<void( FGNodeBuilder &, core::Blackboard & )>;

    /** A pass as the graph stores it. */
    struct FrameGraphPass {
        eastl::string mName{};
        eastl::string mGroup{}; /**< What it is part of ( FGTask::Raster ). */
        eastl::string mDebugLabel{};
        std::source_location mSourceLocation{};
        FGPassType mType{ FGPassType::eGraphics };
        rhi::CommandListHandle mCommandList{};

        bool mIsAlive{ true };

        /**
         * Dead-pass culling (FrameGraph::SetPassCullingEnabled). mIsAlive stays the
         * user-facing enable switch; culling never changes it. A kept-alive pass is
         * treated as a graph output, e.g. a debug view inspected in a capture.
         */
        bool mIsCulled{};
        bool mKeepAlive{};

        /** Asked once per frame, before the frame is planned ( FGTask::RunsWhen ); empty runs always. */
        eastl::function<bool()> mRunsWhen{};
        bool mHasWork{ true }; /**< This frame's answer. */
        bool mHasRecorded{};   /**< In this frame. */

        FGExecutionPolicy mExecutionPolicy{ FGExecutionPolicy::ePerFrame };

        /**
         * Preferred queue. Video passes always run on their own queue; compute-tagged
         * passes leave graphics only while async compute is enabled and they qualify.
         */
        rhi::QueueType mQueue{ rhi::QueueType::eGraphics };

        /** Wraps the task's typed callback (FGTask::Executes). */
        eastl::function<void( FGPassRecording &, core::Blackboard & )> mExecuteCallback{};

        static constexpr core::u32 kMaxDependencies{ 32 };
        static constexpr core::u32 kMaxSuccessors{ 32 };
        static constexpr core::u32 kMaxResources{ 32 };

        eastl::fixed_vector<FGResourceHandle, kMaxResources> mReadResources{};
        eastl::fixed_vector<FGResourceHandle, kMaxResources> mWriteResources{};

        /** Colour targets the pass also samples or copies while it records ( FGTask::SwitchableTarget ). */
        eastl::fixed_vector<FGResourceHandle, kMaxResources> mSwitchableTargets{};

        ankerl::unordered_dense::set<eastl::string> mDependsOn{};
        eastl::fixed_vector<eastl::string, kMaxSuccessors> mSuccessors{};

        ankerl::unordered_dense::map<FGResourceHandle, FGResourceTrack> mResourceUsages{};
        /**
         * Registered once and evaluated in order before recording. Feature modules
         * append declarations without replacing the pass's own frame setup.
         */
        eastl::vector<FGFrameResourceSetup> mFrameResourceSetups{};
        ankerl::unordered_dense::map<FGResourceHandle, FGResourceTrack> mFrameResourceUsages{};
        ankerl::unordered_dense::map<FGResourceHandle, FGResourceTrack> mPreviousFrameResourceUsages{};

        /**
         * This frame's read groups ( FrameGraph::PlanReadGroups ): for each resource the pass
         * reads, the scope of the whole run of reads the read belongs to. Rebuilt every Execute().
         */
        eastl::vector<eastl::pair<FGResourceHandle, FGBarrierHistory>> mReadGroups{};

        /**
         * Resources this pass bound (descriptor or device address) without declaring
         * them. Recorded by FGPassRecording; culling treats them as reads, so a
         * bindless consumer can never lose its producer.
         */
        ankerl::unordered_dense::set<FGResourceHandle> mUndeclaredUses{};

        /** The graph's pipelines that it bound when it recorded last, for whoever looks at the graph ( FGSnapshotPass::mShaders ). */
        eastl::vector<FGResourceHandle> mPipelines{};

        core::u32 mInDegree{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_FRAME_GRAPH_PASS_HH
