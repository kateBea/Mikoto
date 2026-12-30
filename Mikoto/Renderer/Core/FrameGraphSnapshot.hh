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

#ifndef MIKOTO_RENDERER_CORE_FRAME_GRAPH_SNAPSHOT_HH
#define MIKOTO_RENDERER_CORE_FRAME_GRAPH_SNAPSHOT_HH

#include <mutex>

#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Rhi/CommandList.hh>
#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer {
    class FrameGraph;

    /** Why a pass is part of a frame, or isn't. */
    enum class FGPassState : core::u8 {
        eRan,
        eIdle,     /**< It had no work ( FGTask::RunsWhen ). */
        eUnused,   /**< Nothing reads what it writes. */
        eDisabled,
    };

    /** A resource from one write to the next. Every write makes another one. */
    struct FGSnapshotResource {
        static constexpr core::u32 kNone{ ~core::u32{} };

        eastl::string mName{};
        FGResourceHandle mHandle{}; /**< The same for all that share their storage, one write after another. */
        FGResourceType mType{ FGResourceType::eInvalid };

        core::uint3 mSize{}; /**< Of a texture; the depth also counts layers. */
        core::u32 mMipCount{};
        rhi::Format mFormat{ rhi::Format::eUnknown };
        core::u64 mBytes{};

        // By the places of passes and resources in the snapshot.
        core::u32 mWriter{ kNone };   /**< None for contents from outside, or from the frame before. */
        core::u32 mPrevious{ kNone }; /**< What was in the same storage before this write. */
        eastl::vector<core::u32> mReaders{};

        bool mIsOutput{};   /**< It leaves the graph. */
        bool mIsImported{};
        bool mIsTransient{};

        // Where a transient one lies in the memory that they share, and during which passes.
        core::u32 mBlock{ kNone };
        core::u64 mOffset{};
        core::u32 mFirstPass{};
        core::u32 mLastPass{};
    };

    /** A shader of a pass. */
    struct FGSnapshotShader {
        filesystem::Path mPath{};
        FGStageType mStage{ FGStageType::eCount };
        eastl::string mEntryPoint{};
    };

    /** A pass, and what it reads and writes as places in FrameGraphSnapshot::mResources. */
    struct FGSnapshotPass {
        eastl::string mName{};
        eastl::string mGroup{};
        FGPassType mType{ FGPassType::eGeneric };
        FGPassState mState{ FGPassState::eRan };
        FGExecutionPolicy mPolicy{ FGExecutionPolicy::ePerFrame };
        rhi::QueueType mQueue{ rhi::QueueType::eGraphics }; /**< Where it ran, not where it may. */

        core::uint2 mOutputSize{};
        eastl::vector<core::u32> mReads{};
        eastl::vector<core::u32> mWrites{};

        // Where each of them is used: a bit for every FGPipelineStage.
        eastl::vector<core::u32> mReadStages{};
        eastl::vector<core::u32> mWriteStages{};

        // The code that declares it, where the engine was built, and what it ran the last time.
        core::cstr mFile{};
        core::u32 mLine{};
        eastl::vector<FGSnapshotShader> mShaders{};
    };

    /** A frame of a graph as plain values, which stay when the graph changes. Its passes are in the order they ran in. */
    struct FrameGraphSnapshot {
        eastl::vector<FGSnapshotPass> mPasses{};
        eastl::vector<FGSnapshotResource> mResources{};

        // Memory of the transient textures: what they need, and what they take because they share it.
        core::u64 mRequestedBytes{};
        core::u64 mCommittedBytes{};
        core::u64 mKeptBytes{}; /**< Of the graph's other textures and buffers, which stay from frame to frame. */
        eastl::vector<core::u64> mBlockSizes{};
    };

    /** Looks at textures right after a pass wrote them: later ones may use the same memory for something else. */
    class IFrameGraphObserver {
    public:
        virtual ~IFrameGraphObserver() = default;

        /** Whether to show what @p pass wrote into @p texture, which is FGSnapshotResource::mHandle. */
        MKT_NODISCARD virtual auto Wants( eastl::string_view pass, FGResourceHandle texture ) const -> bool = 0;

        /**
         * Records into the frame, on the graphics queue and outside of any pass. Compute shaders can read the texture
         * until this returns.
         */
        virtual auto OnWritten( rhi::ICommandList *commands, eastl::string_view pass, FGResourceHandle texture, const rhi::TextureHandle &image ) -> void = 0;
    };

    /** Every graph there is. Graphs enter and leave by themselves, on any thread. */
    class FrameGraphList final : public core::INonCopyable {
    public:
        auto Add( const FrameGraph &graph ) -> void;
        auto Remove( const FrameGraph &graph ) -> void;

        /** For each graph that drew at least once. None can go away until this returns. */
        auto ForEach( const eastl::function<void( const FrameGraph & )> &visit ) const -> void;

        /** One graph at a time is looked at, from its next frame on; null for none. The observer has to stop before it goes. */
        auto Observe( const FrameGraph *graph, IFrameGraphObserver *observer ) -> void;

        MKT_NODISCARD auto GetObserver( const FrameGraph &graph ) const -> IFrameGraphObserver *;

    private:
        mutable std::mutex mMutex{};
        eastl::vector<const FrameGraph *> mGraphs{};

        const FrameGraph *mObserved{}; /**< Only to compare with: it may be gone already. */
        IFrameGraphObserver *mObserver{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_FRAME_GRAPH_SNAPSHOT_HH
