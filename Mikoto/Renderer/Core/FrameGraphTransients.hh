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

// =================================================
// Transient (aliased) graph textures, after Daxa's TaskGraph:
// https://github.com/Ipotrick/Daxa/blob/master/src/utils/impl_task_graph.cpp
// https://ipotrick.github.io/site/blogs/practical-efficient-rendergraphs/
// =================================================

#ifndef MIKOTO_RENDERER_CORE_FRAME_GRAPH_TRANSIENTS_HH
#define MIKOTO_RENDERER_CORE_FRAME_GRAPH_TRANSIENTS_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/optional.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/GpuMemory.hh>
#include <Renderer/Rhi/Texture.hh>

namespace mikoto::renderer {

    /** Inclusive range of frame pass indices during which a transient holds contents. */
    struct FGTransientLifetime {
        core::u32 mFirst{ ~0u };
        core::u32 mLast{};

        auto Include( core::u32 passIndex ) -> void;
        auto Merge( const FGTransientLifetime& other ) -> void;

        MKT_NODISCARD auto IsValid() const -> bool;
        MKT_NODISCARD auto Contains( const FGTransientLifetime& other ) const -> bool;
        MKT_NODISCARD auto Overlaps( const FGTransientLifetime& other ) const -> bool;
    };

    /** Where a transient texture lies. */
    struct FGTransientPlacement {
        core::u32 mBlock{};
        core::usize mOffset{};
        core::usize mSize{};
        FGTransientLifetime mLifetime{};
    };

    /** How much memory transient resources asked for, and how much sharing left of it. */
    struct FGTransientStatistics {
        /** Sum of every transient's own size, i.e. memory without aliasing. */
        core::usize mRequestedBytes{};

        /** Memory actually committed to transient blocks or dedicated textures. */
        core::usize mCommittedBytes{};

        core::u32 mTextureCount{};
        core::u32 mBlockCount{};
        core::u32 mPlacementCount{};

        bool mIsAliasing{};
    };

    /**
     * Places transient textures into shared memory blocks.
     *
     * Textures whose lifetimes do not overlap share memory. Placement is
     * Daxa's: largest first, each at the lowest offset not used by an already
     * placed texture with an overlapping lifetime.
     *
     * Placed lifetimes grow at once to cover every frame, so a changing frame order
     * converges after at most a few re-placements. Lifetimes are positions in one frame
     * order, though: after the order is rebuilt, what an earlier order added only holds
     * memory. Each order therefore also collects its own lifetimes, and once it has stayed
     * for kSettleFrames frames they replace the placed ones if they are tighter.
     */
    class FGTransientAllocator final {
    public:
        /** Frames a frame order must stay before its own lifetimes replace the placed ones. */
        static constexpr core::u32 kSettleFrames{ 120 };

        explicit FGTransientAllocator( rhi::IGpuDevice* device );

        /** False keeps one dedicated allocation per transient (debugging aid). */
        auto SetAliasingEnabled( bool enabled ) -> void;

        auto Register( FGResourceHandle handle, const rhi::TextureCreateDescription& description ) -> void;

        /**
         * Grows placed lifetimes to cover @p lifetimes, re-placing every texture when any grew,
         * and settles on the lifetimes of a frame order that has stayed ( see the class ).
         * @param lifetimes Pass-index lifetimes observed in the current frame order.
         * @param orderVersion Changes whenever the frame order is rebuilt.
         * @returns Textures whose storage changed; the caller publishes them and retires the old ones.
         */
        MKT_NODISCARD auto Update( const ankerl::unordered_dense::map<FGResourceHandle, FGTransientLifetime>& lifetimes, core::u64 orderVersion )
            -> eastl::vector<eastl::pair<FGResourceHandle, rhi::TextureHandle>>;

        MKT_NODISCARD auto IsEmpty() const -> bool;
        MKT_NODISCARD auto IsAliasing() const -> bool;
        MKT_NODISCARD auto IsTransient( FGResourceHandle handle ) const -> bool;

        /** Bytes the transient takes in a block; 0 for anything else. */
        MKT_NODISCARD auto GetSize( FGResourceHandle handle ) const -> core::usize;
        MKT_NODISCARD auto GetStatistics() const -> const FGTransientStatistics&;

        /** Empty for anything that isn't transient. */
        MKT_NODISCARD auto GetPlacement( FGResourceHandle handle ) const -> eastl::optional<FGTransientPlacement>;

        /** Sizes of the shared blocks; empty when nothing shares memory. */
        MKT_NODISCARD auto GetBlockSizes() const -> eastl::vector<core::u64>;

    private:
        // [Internal types]
        struct Entry {
            FGResourceHandle mHandle{};
            rhi::TextureCreateDescription mDescription{};
            rhi::GpuMemoryRequirements mRequirements{};
            FGTransientLifetime mLifetime{};

            // What the current frame order has used so far.
            FGTransientLifetime mOrderLifetime{};

            core::usize mOffset{};
            core::u32 mGroup{};
        };

        struct Group {
            rhi::GpuMemoryClass mClass{ rhi::GpuMemoryClass::eTextures };
            core::u32 mMemoryTypeBits{ ~0u };

            core::usize mAlignment{ 1 };
            core::usize mSize{};
        };

    private:
        // [Internal usage]
        auto Place() -> void;

        MKT_NODISCARD auto CreateTextures() -> eastl::vector<eastl::pair<FGResourceHandle, rhi::TextureHandle>>;

    private:
        rhi::IGpuDevice* mDevice{};

        eastl::vector<Entry> mEntries{};
        eastl::vector<Group> mGroups{};
        ankerl::unordered_dense::map<FGResourceHandle, core::usize> mEntryIndices{};

        FGTransientStatistics mStatistics{};

        bool mAliasingEnabled{ true };
        bool mIsDirty{ true };

        // The frame order mOrderLifetime belongs to, and the frames it has stayed.
        core::u64 mOrderVersion{};
        core::u32 mOrderFrames{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_FRAME_GRAPH_TRANSIENTS_HH
