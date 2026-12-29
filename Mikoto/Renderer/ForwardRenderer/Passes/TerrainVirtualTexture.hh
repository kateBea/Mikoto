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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_TERRAIN_VIRTUAL_TEXTURE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_TERRAIN_VIRTUAL_TEXTURE_HH

#include <mutex>

#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/hash_map.h>
#include <EASTL/map.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::renderer {

    /** Graph resources of the terrain virtual texture. */
    struct TerrainVirtualInfo {
        // Page cache.
        FGTextureHandle mAlbedo{};          /**< sqrt( albedo ), roughness. */
        FGTextureHandle mNormal{};          /**< Octahedral normal. */
        FGSamplerHandle mSampler{};

        // Page table.
        FGBufferHandle mSectorTable{};      /**< Level and pool block of every sector. */
        FGBufferHandle mTable{};            /**< The page-table pool: cache slot per page. */
        FGBufferHandle mRequests{};         /**< One bit per pool entry. */
        FGBufferHandle mRecords{};          /**< TerrainVirtualRecord per landscape. */

        FGBufferHandle mBakes{};            /**< This frame's TerrainVirtualBake jobs. */

        // Pages the last frames asked for.
        FGBufferHandle mFeedback{};         // [ count, entries ].
        FGBufferHandle mFeedbackReadback{};

        FGPipelineHandle mBakePipeline{};
        FGPipelineHandle mFeedbackPipeline{};
    };

    /**
     * Adaptive virtual texture for landscapes ( Chen, "Adaptive Virtual Texture Rendering in Far
     * Cry 4", GDC 2015 ): the blended terrain layers are baked into a cache of fixed-size pages
     * once, and each pixel reads one page instead of evaluating every layer.
     *
     * Each landscape is cut into kSectorMetres sectors. Every frame a sector gets a level L from
     * its distance d to the camera, so that its finest texels, kSectorMetres / ( kPageTexels 2^L ),
     * are about one pixel wide there ( t = d * the pixel angle ): from 0.5 m per texel far away
     * down to 3.9 mm at L = kMaxSectorLevel. A sector of level L owns a block of the page-table
     * pool holding its mips 0 .. L - 1; coarser pages are the landscape's global pyramid.
     *
     * Each frame:
     *   1. Sectors whose level changed get a new block ( at most kMaxSectorChangesPerFrame );
     *      resident pages keep their slot when the new level still has their mip.
     *   2. Requests read back from earlier frames claim cache slots ( free first, then the least
     *      recently requested ), coarse first, at most kMaxBakesPerFrame.
     *   3. TerrainVirtual_Bake_Comp fills the slots; the terrain draw samples resident pages and
     *      sets request bits; TerrainVirtual_Feedback_Comp compacts them for readback.
     *
     * The two coarsest global mips are pinned. Pages of a landscape are dropped when anything
     * that shaped them changes ( Landscape::mContent ). Shader side: base/TerrainVirtual_Helpers.slang.
     */
    class TerrainVirtualTexture {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Terrain" };

        // Page size, and the cache's.
        static constexpr core::u32 kPageTexels{ 128 };
        static constexpr core::u32 kBorderTexels{ 4 };
        static constexpr core::u32 kSlotTexels{ kPageTexels + 2 * kBorderTexels };
        static constexpr core::u32 kAtlasSlots{ 32 }; /**< Per atlas side ( base/TerrainVirtual_Helpers ): 1024 pages. */
        static constexpr core::u32 kSlotCount{ kAtlasSlots * kAtlasSlots };

        // Sectors and levels.
        static constexpr core::f32 kSectorMetres{ 64.0f };
        static constexpr core::u32 kMaxSectorLevel{ 7 }; /**< 64 m / ( 128 * 2^7 ) = 3.9 mm per texel. */
        static constexpr core::u32 kMaxGlobalMips{ 16 };
        static constexpr core::u32 kMaxLandscapes{ 16 };

        static constexpr core::u32 kPoolEntries{ 1u << 18 };

        // Budgets of a frame.
        static constexpr core::u32 kMaxBakesPerFrame{ 32 };
        static constexpr core::u32 kMaxSectorChangesPerFrame{ 8 };
        static constexpr core::u32 kMaxFeedback{ 4096 }; /**< Requests read back per frame ( TerrainVirtual_Feedback_Comp ). */

        static constexpr core::u32 kPinnedGlobalMips{ 2 };

        static constexpr core::f32 kDowngradeMargin{ 1.25f }; /**< A sector drops a level only this far past the switch. */
        static constexpr core::u64 kKeepFrames{ 30 }; /**< A requested page is not evicted for this long. */

        static constexpr core::u32 kLevelShift{ 28 };
        /**
         * Cache pressure feedback ( mBias, in mips ): raised while requests go unmet, relaxed while
         * more than 1 / kRelaxFreeFraction of the slots are free.
         */
        static constexpr core::f32 kBiasRaise{ .05f };
        static constexpr core::f32 kBiasRelax{ .01f };
        static constexpr core::f32 kMaxBias{ 3.0f };
        static constexpr core::u32 kRelaxFreeFraction{ 8 };
        static constexpr core::u32 kInvalid{ 0xffffffffu };

        /** One landscape as the terrain module draws it. */
        struct Landscape {
            core::float4x4 mWorld{};

            core::float2 mOrigin{}; /**< Local XZ of grid point ( 0, 0 ), where UV 0 is. */
            core::float2 mExtent{}; /**< Local size in metres. */
            core::float2 mHeights{}; /**< Local height range. */

            core::u64 mContent{};   /**< Changes whenever its baked pages would. */

            bool mEnabled{};
        };

        /** The view the levels are chosen for. */
        struct View {
            core::float3 mPosition{};
            core::f32 mPixelAngle{}; /**< Radians per pixel: 2 tan( fov / 2 ) / height. */
        };

        auto RegisterResources( FrameGraph &graph ) -> void;

        /** Resources the terrain surface upload writes for Upload(). */
        auto DeclareUpload( FGTask &task ) const -> void;

        /** Sector levels, page requests, tables, records and bake jobs. Runs in the terrain surface
         * upload, after SetLandscapes. */
        auto Upload( TransferContext &context, core::Blackboard &blackboard ) -> void;

        /** Bakes this frame's pages, before the terrain draw. Surfaces are TerrainSurfaceData, one per landscape. */
        auto RegisterBake( FrameGraph &graph, FGBufferHandle surfaces, FGBufferHandle grids, FGBufferHandle heights, FGBufferHandle weights ) -> void;

        /** The terrain draw reads the cache and writes requests. */
        auto DeclareSampling( FGTask &task ) const -> void;

        /** Compacts requests and reads them back, after the terrain draw. */
        auto RegisterFeedback( FrameGraph &graph ) -> void;

        /** The landscapes of this frame, in surface record order, and the view. */
        auto SetLandscapes( eastl::vector<Landscape> &&landscapes, const View &view ) -> void;

        /** Address of a landscape's TerrainVirtualRecord, or 0 where it has no virtual texture. */
        MKT_NODISCARD auto GetRecordAddress( PassContext &context, core::u32 landscape ) const -> core::u64;

        /** A scene landscape asks for a virtual texture ( TerrainSurfaceSettings::mVirtualTexture ). */
        MKT_NODISCARD static auto IsRequired( const scene::World *scene ) -> bool;

    private:
        // [Internal types]
        struct Sector {
            core::u32 mLevel{};
            core::u32 mBlock{};
        };

        struct Layout {
            core::uint2 mSectors{};

            // Pages that cover the whole landscape.
            core::u32 mGlobalMips{};
            core::u32 mGlobalFirst{};// Pool entry of global mip 0.
            core::u32 mGlobalCount{};

            // Sectors near the camera.
            core::u32 mFirstSector{};// In the sector table.
            eastl::array<core::u32, kMaxGlobalMips> mGlobalOffsets{};
            eastl::vector<Sector> mSectorLevels{};

            core::u64 mContent{};
            bool mEnabled{};

            MKT_NODISCARD auto SameShape( const Layout &other ) const -> bool {
                return mSectors == other.mSectors && mGlobalMips == other.mGlobalMips && mEnabled == other.mEnabled;
            }
        };

        // A page: its landscape, and either a global mip or a sector's mip.
        struct Page {
            core::u32 mLandscape{};
            core::u32 mSector{ kInvalid };// kInvalid: global.
            core::u32 mLevel{};
            core::u32 mMip{};
            core::uint2 mCoordinates{};
        };

        struct Slot {
            core::u32 mEntry{ kInvalid };
            core::u64 mUsed{};
            bool mPinned{};
        };

        struct BakeJob {
            core::u32 mEntry{};
            core::u32 mSlot{};
        };

        struct BlockOwner {
            core::u32 mLandscape{};
            core::u32 mSector{};
        };

    private:
        // [Internal usage]
        auto Bake( ComputeContext &context, core::Blackboard &blackboard, FGBufferHandle surfaces, FGBufferHandle grids ) -> void;

        auto Reset() -> void;
        auto UpdateSectors() -> void;
        auto Drop( core::u32 slot ) -> void;// Release without a table write: the slot's block is gone.
        auto Release( core::u32 slot ) -> void;
        auto Pin( core::u32 landscape ) -> void;
        auto Flush( core::u32 landscape ) -> void;
        auto FreeBlock( core::u32 level, core::u32 block ) -> void;
        auto ChangeLevel( core::u32 landscape, core::u32 sector, core::u32 level ) -> bool;

        MKT_NODISCARD auto Encode( const Page &page ) const -> core::u32;
        MKT_NODISCARD auto Decode( core::u32 entry, Page &page ) const -> bool;
        MKT_NODISCARD auto GetTargetLevel( core::u32 landscape, core::u32 sector, core::f32 margin ) const -> core::u32;

        MKT_NODISCARD auto AllocateBlock( core::u32 level ) -> core::u32;
        MKT_NODISCARD auto Allocate( core::u32 entry, bool pinned ) -> bool;

        MKT_NODISCARD static auto GetBlockSize( core::u32 level ) -> core::u32;
        MKT_NODISCARD static auto GetSectorMipOffset( core::u32 level, core::u32 mip ) -> core::u32;
        MKT_NODISCARD static auto GetGlobalPages( const Layout &layout, core::u32 mip ) -> core::uint2;

    private:
        TerrainVirtualInfo mInfo{};
        eastl::vector<Landscape> mLandscapes{};
        eastl::vector<Layout> mLayouts{};
        View mView{};
        core::u32 mSectorCount{};
        core::u32 mGlobalEnd{};// Pool entries of the global pyramids; sector blocks follow.

        // Page-table pool: global pyramids first, then sector blocks from a bump pointer with a
        // free list per level.
        core::u32 mPoolTop{};
        eastl::array<eastl::vector<core::u32>, kMaxSectorLevel + 1> mFreeBlocks{};
        eastl::map<core::u32, BlockOwner> mBlockOwners{};

        // The cache.
        eastl::array<Slot, kSlotCount> mSlots{};
        eastl::hash_map<core::u32, core::u32> mResident{};  // Entry to slot.
        eastl::vector<core::u32> mPinned{};                 // Pinned entries waiting for a slot.

        // Writes of this frame.
        eastl::vector<core::uint2> mTableWrites{};          // Entry, slot.
        eastl::vector<core::uint2> mSectorWrites{};         // Sector table index, word.
        eastl::vector<core::u32> mBlockUploads{};           // Entry, count, then count slots, repeated.
        eastl::fixed_vector<BakeJob, kMaxBakesPerFrame, false> mBakes{};

        bool mTableReset{ true };
        core::u64 mFrame{};

        core::f32 mBias{};

        std::mutex mFeedbackMutex{};
        eastl::vector<core::u32> mFeedback{};
    };

}// namespace mikoto::renderer

#endif//MIKOTO_RENDERER_FORWARD_RENDERER_TERRAIN_VIRTUAL_TEXTURE_HH
