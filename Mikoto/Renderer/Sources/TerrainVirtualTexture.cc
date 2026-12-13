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

#include <cmath>

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/ForwardRenderer/Passes/TerrainVirtualTexture.hh>

#include <Scene/Components/EnvironmentComponents.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;

    static constexpr u32 kBakeGroupSize{ 8 };       // TerrainVirtual_Bake_Comp.
    static constexpr u32 kFeedbackGroupSize{ 64 };  // TerrainVirtual_Feedback_Comp.
    static constexpr u32 kRequestBits{ 32 };
    static constexpr u32 kRequestWords{ TerrainVirtualTexture::kPoolEntries / kRequestBits };
    static constexpr u32 kAtlasTexels{ TerrainVirtualTexture::kAtlasSlots * TerrainVirtualTexture::kSlotTexels };
    static constexpr u32 kFeedbackWords{ 1 + TerrainVirtualTexture::kMaxFeedback };
    static constexpr u32 kBlockMask{ ( 1u << TerrainVirtualTexture::kLevelShift ) - 1u };

    // Mirrors TerrainVirtualRecord in base/TerrainVirtual_Helpers.slang.
    struct TerrainVirtualRecord {
        float2 mExtent{};
        uint2 mSectors{};
        u32 mGlobalMips{};
        u32 mAlbedo{};
        u32 mNormal{};
        u32 mSampler{};
        u32 mFrame{};
        f32 mBias{};
        u32 mPadding[2]{};
        SPointer mSectorTable{};
        SPointer mTable{};
        SPointer mRequests{};
        eastl::array<u32, TerrainVirtualTexture::kMaxGlobalMips> mGlobalOffsets{};
    };

    // Mirrors TerrainVirtualBake in base/TerrainVirtual_Helpers.slang.
    struct TerrainVirtualBake {
        float4x4 mWorld{};
        float2 mUvOrigin{};
        float2 mUvSize{};
        u32 mSlot{};
        u32 mSurface{};
        u32 mFirstVertex{};
        u32 mColumns{};
        u32 mRows{};
        uint3 mPadding{};
    };

    MKT_NODISCARD static auto CreateBuffer( FrameGraph &graph, cstr name, usize bytes, rhi::HeapType heap = rhi::HeapType::eDeviceLocal ) -> FGBufferHandle {
        const auto usage{ heap == rhi::HeapType::eReadback ? rhi::BufferUsageFlags{ rhi::BufferUsageFlagsBits::CopyDest } :
            rhi::BufferUsageFlags{ rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest | rhi::BufferUsageFlagsBits::CopySource } };

        return graph.Create( FGBufferDescription{}
            .SetName( name )
            .SetSizeBytes( bytes )
            .SetUsage( usage )
            .SetHeapType( heap ) );
    }

    MKT_NODISCARD static auto CreateAtlas( FrameGraph &graph, cstr name, rhi::Format format ) -> FGTextureHandle {
        return graph.Create( FGTextureDescription{}
            .SetName( name )
            .SetWidth( kAtlasTexels )
            .SetHeight( kAtlasTexels )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetFormat( format )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) );
    }

    MKT_NODISCARD static auto CreateComputePipeline( FrameGraph &graph, cstr name, cstr shader ) -> FGPipelineHandle {
        return graph.Create( FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( shader, FGStageType::eCompute ) );
    }

    auto TerrainVirtualTexture::IsRequired( const scene::World *scene ) -> bool {
        if ( !scene ) {
            return false;
        }

        for ( const auto &[entity, landscape]: scene->GetRegistry().view<scene::LandscapeComponent>().each() ) {
            if ( landscape.GetSurfaceSettings().mVirtualTexture ) {
                return true;
            }
        }

        return false;
    }

    auto TerrainVirtualTexture::RegisterResources( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<TerrainVirtualInfo>() };

        info.mAlbedo = CreateAtlas( graph, "TerrainVirtual_Albedo", rhi::Format::eRGBA8_UNORM );
        info.mNormal = CreateAtlas( graph, "TerrainVirtual_Normal", rhi::Format::eRG16_UNORM );
        info.mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "TerrainVirtual_Sampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );

        // The sector table grows with the landscapes ( Upload ); the rest is fixed.
        info.mSectorTable = CreateBuffer( graph, "TerrainVirtual_Sectors", sizeof( u32 ) );
        info.mTable = CreateBuffer( graph, "TerrainVirtual_Table", kPoolEntries * sizeof( u32 ) );
        info.mRequests = CreateBuffer( graph, "TerrainVirtual_Requests", kRequestWords * sizeof( u32 ) );
        info.mRecords = CreateBuffer( graph, "TerrainVirtual_Records", kMaxLandscapes * sizeof( TerrainVirtualRecord ) );
        info.mBakes = CreateBuffer( graph, "TerrainVirtual_Bakes", kMaxBakesPerFrame * sizeof( TerrainVirtualBake ) );
        info.mFeedback = CreateBuffer( graph, "TerrainVirtual_Feedback", kFeedbackWords * sizeof( u32 ) );
        info.mFeedbackReadback = CreateBuffer( graph, "TerrainVirtual_FeedbackReadback", kFeedbackWords * sizeof( u32 ), rhi::HeapType::eReadback );

        info.mBakePipeline = CreateComputePipeline( graph, "TerrainVirtual_BakePipeline", "TerrainVirtual_Bake_Comp.slang" );
        info.mFeedbackPipeline = CreateComputePipeline( graph, "TerrainVirtual_FeedbackPipeline", "TerrainVirtual_Feedback_Comp.slang" );

        mInfo = info;

        // A new graph starts with empty resources.
        Reset();
    }

    auto TerrainVirtualTexture::DeclareUpload( FGTask &task ) const -> void {
        task.CopyDestination( mInfo.mSectorTable )
            .CopyDestination( mInfo.mTable )
            .CopyDestination( mInfo.mRequests )
            .CopyDestination( mInfo.mRecords )
            .CopyDestination( mInfo.mBakes )
            .CopyDestination( mInfo.mFeedback );
    }

    auto TerrainVirtualTexture::RegisterBake( FrameGraph &graph, FGBufferHandle surfaces, FGBufferHandle vertices, FGBufferHandle weights ) -> void {
        graph.AddTask( FGTask::Compute( "TerrainVirtual_Bake" )
            .Reads( mInfo.mBakes )
            .Reads( surfaces )
            .Reads( vertices )
            .Reads( weights )
            .Writes( mInfo.mAlbedo )
            .Writes( mInfo.mNormal )
            .Executes( [this, surfaces, vertices]( ComputeContext &ctx, Blackboard &b ) {
                Bake( ctx, b, surfaces, vertices );
            } ) );
    }

    auto TerrainVirtualTexture::DeclareSampling( FGTask &task ) const -> void {
        task.Reads( mInfo.mAlbedo )
            .Reads( mInfo.mNormal )
            .Reads( mInfo.mSectorTable )
            .Reads( mInfo.mTable )
            .Reads( mInfo.mRecords )
            .Writes( FGPipelineStage::ePixelShader, mInfo.mRequests );
    }

    auto TerrainVirtualTexture::RegisterFeedback( FrameGraph &graph ) -> void {
        graph.AddTask( FGTask::Compute( "TerrainVirtual_Feedback" )
            .ReadsWrites( mInfo.mRequests )
            .ReadsWrites( mInfo.mFeedback )
            .Executes( [this]( ComputeContext &ctx, Blackboard &b ) {
                if ( mSectorCount == 0 ) {
                    return;
                }

                const auto &info{ b.Get<TerrainVirtualInfo>() };

                struct Parameters {
                    SPointer mRequests{};
                    SPointer mFeedback{};
                    u32 mWords{};
                } parameters{
                    .mRequests = ctx.GetAddress( info.mRequests ),
                    .mFeedback = ctx.GetAddress( info.mFeedback ),
                    .mWords = kRequestWords,
                };

                ctx.Bind( info.mFeedbackPipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( ( kRequestWords + kFeedbackGroupSize - 1 ) / kFeedbackGroupSize, 1, 1 );
            } ) );

        graph.AddTask( FGTask::Transfer( "TerrainVirtual_FeedbackCopy" )
            .CopySource( mInfo.mFeedback )
            .CopyDestination( mInfo.mFeedbackReadback )
            .Executes( []( TransferContext &ctx, Blackboard &b ) {
                const auto &info{ b.Get<TerrainVirtualInfo>() };
                ctx.CopyBuffer( info.mFeedback, info.mFeedbackReadback );
            } ) );

        graph.RegisterReadback( [this]( Blackboard &blackboard, const FGResourceManager &manager ) {
            const auto *words{ static_cast<const u32 *>( manager.GetBufferMappedAddress( blackboard.Get<TerrainVirtualInfo>().mFeedbackReadback ) ) };

            if ( !words ) {
                return;
            }

            const u32 count{ glm::min( words[0], kMaxFeedback ) };
            std::scoped_lock lock{ mFeedbackMutex };
            mFeedback.assign( words + 1, words + 1 + count );
        }, true );
    }

    auto TerrainVirtualTexture::SetLandscapes( eastl::vector<Landscape> &&landscapes, const View &view ) -> void {
        eastl::vector<Layout> layouts( landscapes.size() );
        u32 poolEnd{};
        u32 sectorCount{};

        for ( usize index{}; index < landscapes.size(); ++index ) {
            const auto &landscape{ landscapes[index] };
            auto &layout{ layouts[index] };
            layout.mContent = landscape.mContent;
            layout.mEnabled = landscape.mEnabled && index < kMaxLandscapes;

            if ( !layout.mEnabled ) {
                continue;
            }

            layout.mSectors = glm::max( uint2{ glm::ceil( landscape.mExtent / kSectorMetres ) }, uint2{ 1 } );
            const u32 largest{ glm::max( layout.mSectors.x, layout.mSectors.y ) };
            layout.mGlobalMips = 1;

            while ( layout.mGlobalMips < kMaxGlobalMips && ( 1u << ( layout.mGlobalMips - 1 ) ) < largest ) {
                ++layout.mGlobalMips;
            }

            layout.mGlobalFirst = poolEnd;

            for ( u32 mip{}; mip < layout.mGlobalMips; ++mip ) {
                const auto pages{ GetGlobalPages( layout, mip ) };
                layout.mGlobalOffsets[mip] = poolEnd;
                poolEnd += pages.x * pages.y;
            }

            layout.mGlobalCount = poolEnd - layout.mGlobalFirst;
            layout.mFirstSector = sectorCount;
            sectorCount += layout.mSectors.x * layout.mSectors.y;
            layout.mSectorLevels.assign( layout.mSectors.x * layout.mSectors.y, Sector{} );
        }

        mLandscapes = eastl::move( landscapes );
        mView = view;

        bool same{ layouts.size() == mLayouts.size() && poolEnd == mGlobalEnd };
        for ( usize index{}; same && index < layouts.size(); ++index ) {
            same = layouts[index].SameShape( mLayouts[index] );
        }

        if ( !same ) {
            mLayouts = eastl::move( layouts );
            mGlobalEnd = poolEnd;
            mSectorCount = sectorCount;
            Reset();
            return;
        }

        for ( u32 index{}; index < mLayouts.size(); ++index ) {
            if ( mLayouts[index].mContent != layouts[index].mContent ) {
                mLayouts[index].mContent = layouts[index].mContent;
                Flush( index );
            }
        }
    }

    auto TerrainVirtualTexture::GetRecordAddress( PassContext &context, u32 landscape ) const -> u64 {
        if ( landscape >= mLayouts.size() || !mLayouts[landscape].mEnabled || mGlobalEnd > kPoolEntries ) {
            return 0;
        }

        return context.GetAddress( mInfo.mRecords ) + landscape * sizeof( TerrainVirtualRecord );
    }

    // Pool entries of a level-L sector block, its mips 0 .. L - 1: sum_{m < L} 4^( L - m ) = ( 4^( L + 1 ) - 4 ) / 3.
    auto TerrainVirtualTexture::GetBlockSize( u32 level ) -> u32 {
        return level == 0 ? 0 : ( ( 1u << ( 2 * ( level + 1 ) ) ) - 4u ) / 3u;
    }

    auto TerrainVirtualTexture::GetSectorMipOffset( u32 level, u32 mip ) -> u32 {
        return ( ( 1u << ( 2 * ( level + 1 ) ) ) - ( 1u << ( 2 * ( level - mip + 1 ) ) ) ) / 3u;
    }

    auto TerrainVirtualTexture::GetGlobalPages( const Layout &layout, u32 mip ) -> uint2 {
        return glm::max( ( layout.mSectors + ( 1u << mip ) - 1u ) >> mip, uint2{ 1 } );
    }

    auto TerrainVirtualTexture::Decode( u32 entry, Page &page ) const -> bool {
        if ( entry < mGlobalEnd ) {
            for ( u32 landscape{}; landscape < mLayouts.size(); ++landscape ) {
                const auto &layout{ mLayouts[landscape] };

                if ( !layout.mEnabled || entry < layout.mGlobalFirst || entry >= layout.mGlobalFirst + layout.mGlobalCount ) {
                    continue;
                }

                u32 mip{ layout.mGlobalMips - 1 };
                while ( entry < layout.mGlobalOffsets[mip] ) {
                    --mip;
                }

                const auto pages{ GetGlobalPages( layout, mip ) };
                const u32 local{ entry - layout.mGlobalOffsets[mip] };
                page = { .mLandscape = landscape, .mMip = mip, .mCoordinates = { local % pages.x, local / pages.x } };
                return true;
            }

            return false;
        }

        auto owner{ mBlockOwners.upper_bound( entry ) };
        if ( owner == mBlockOwners.begin() ) {
            return false;
        }

        --owner;
        const auto &sector{ mLayouts[owner->second.mLandscape].mSectorLevels[owner->second.mSector] };

        if ( sector.mBlock != owner->first || entry >= owner->first + GetBlockSize( sector.mLevel ) ) {
            return false;
        }

        const u32 local{ entry - owner->first };
        u32 mip{ sector.mLevel - 1 };
        while ( local < GetSectorMipOffset( sector.mLevel, mip ) ) {
            --mip;
        }

        const u32 side{ 1u << ( sector.mLevel - mip ) };
        const u32 index{ local - GetSectorMipOffset( sector.mLevel, mip ) };
        page = {
            .mLandscape = owner->second.mLandscape,
            .mSector = owner->second.mSector,
            .mLevel = sector.mLevel,
            .mMip = mip,
            .mCoordinates = { index % side, index / side },
        };
        return true;
    }

    auto TerrainVirtualTexture::Encode( const Page &page ) const -> u32 {
        const auto &layout{ mLayouts[page.mLandscape] };

        if ( page.mSector == kInvalid ) {
            return layout.mGlobalOffsets[page.mMip] + page.mCoordinates.y * GetGlobalPages( layout, page.mMip ).x + page.mCoordinates.x;
        }

        const u32 side{ 1u << ( page.mLevel - page.mMip ) };
        return layout.mSectorLevels[page.mSector].mBlock + GetSectorMipOffset( page.mLevel, page.mMip ) + page.mCoordinates.y * side + page.mCoordinates.x;
    }

    // The level whose finest texels match the pixel footprint at the sector's nearest point:
    //
    //   t = d theta,   L = ceil( log2( S / ( P t ) ) ),
    //
    // with d the local distance from the camera to the sector's box ( scaled by margin when testing
    // a downgrade ), theta the pixel angle, S kSectorMetres and P kPageTexels.
    auto TerrainVirtualTexture::GetTargetLevel( u32 landscape, u32 sector, f32 margin ) const -> u32 {
        static constexpr f32 kMinimumDistance{ .01f };

        if ( mView.mPixelAngle <= 0.0f ) {
            return 0;
        }

        const auto &layout{ mLayouts[landscape] };
        const auto &source{ mLandscapes[landscape] };
        const auto camera{ float3{ glm::inverse( source.mWorld ) * float4{ mView.mPosition, 1.0f } } };

        const float2 lower{ source.mOrigin + float2{ sector % layout.mSectors.x, sector / layout.mSectors.x } * kSectorMetres };
        const float2 nearest{ glm::clamp( float2{ camera.x, camera.z }, lower, lower + kSectorMetres ) };
        const f32 below{ glm::max( 0.0f, source.mHeights.x - camera.y ) };
        const f32 above{ glm::max( 0.0f, camera.y - source.mHeights.y ) };
        const f32 distance{ glm::max( glm::length( float3{ nearest.x - camera.x, below + above, nearest.y - camera.z } ) * margin, kMinimumDistance ) };

        const f32 texel{ distance * mView.mPixelAngle };
        const f32 level{ std::ceil( std::log2( kSectorMetres / ( kPageTexels * texel ) ) ) };
        return as<u32>( glm::clamp( level, 0.0f, as<f32>( kMaxSectorLevel ) ) );
    }

    auto TerrainVirtualTexture::Reset() -> void {
        mSlots.fill( Slot{} );
        mResident.clear();
        mPinned.clear();
        mTableWrites.clear();
        mSectorWrites.clear();
        mBlockUploads.clear();
        mBlockOwners.clear();

        for ( auto &list: mFreeBlocks ) {
            list.clear();
        }

        mPoolTop = mGlobalEnd;
        mTableReset = true;
        mBias = 0.0f;

        for ( u32 landscape{}; landscape < mLayouts.size(); ++landscape ) {
            for ( auto &sector: mLayouts[landscape].mSectorLevels ) {
                sector = Sector{};
            }

            Pin( landscape );
        }
    }

    auto TerrainVirtualTexture::Flush( u32 landscape ) -> void {
        // Back to level 0: the sector blocks go, with their pages.
        auto &layout{ mLayouts[landscape] };
        for ( u32 sector{}; sector < layout.mSectorLevels.size(); ++sector ) {
            if ( layout.mSectorLevels[sector].mLevel != 0 ) {
                [[maybe_unused]] const bool changed{ ChangeLevel( landscape, sector, 0 ) };
            }
        }

        for ( u32 slot{}; slot < kSlotCount; ++slot ) {
            Page page{};

            if ( mSlots[slot].mEntry != kInvalid && Decode( mSlots[slot].mEntry, page ) && page.mLandscape == landscape ) {
                Release( slot );
            }
        }

        eastl::erase_if( mPinned, [&]( u32 entry ) {
            Page page{};
            return Decode( entry, page ) && page.mLandscape == landscape;
        } );

        Pin( landscape );
    }

    auto TerrainVirtualTexture::Pin( u32 landscape ) -> void {
        const auto &layout{ mLayouts[landscape] };

        if ( !layout.mEnabled ) {
            return;
        }

        // Allocation pops from the back, so the coarsest mip goes last.
        const u32 first{ layout.mGlobalMips > kPinnedGlobalMips ? layout.mGlobalMips - kPinnedGlobalMips : 0 };
        for ( u32 mip{ first }; mip < layout.mGlobalMips; ++mip ) {
            const auto pages{ GetGlobalPages( layout, mip ) };

            for ( u32 page{}; page < pages.x * pages.y; ++page ) {
                mPinned.push_back( layout.mGlobalOffsets[mip] + page );
            }
        }
    }

    auto TerrainVirtualTexture::Release( u32 slot ) -> void {
        if ( mSlots[slot].mEntry != kInvalid ) {
            mTableWrites.push_back( { mSlots[slot].mEntry, kInvalid } );
        }

        Drop( slot );
    }

    auto TerrainVirtualTexture::Drop( u32 slot ) -> void {
        mResident.erase( mSlots[slot].mEntry );
        mSlots[slot] = Slot{};
    }

    auto TerrainVirtualTexture::AllocateBlock( u32 level ) -> u32 {
        auto &free{ mFreeBlocks[level] };

        if ( !free.empty() ) {
            const u32 block{ free.back() };
            free.pop_back();
            return block;
        }

        if ( mPoolTop + GetBlockSize( level ) > kPoolEntries ) {
            return kInvalid;
        }

        const u32 block{ mPoolTop };
        mPoolTop += GetBlockSize( level );
        return block;
    }

    auto TerrainVirtualTexture::FreeBlock( u32 level, u32 block ) -> void {
        mBlockOwners.erase( block );
        mFreeBlocks[level].push_back( block );
    }

    // A page of sector mip m at level L covers the same ground at the same texel size as mip
    // m + ( L' - L ) at level L', so a level change moves resident pages to their new entries
    // instead of baking them again; pages the new level has no mip for are dropped.
    auto TerrainVirtualTexture::ChangeLevel( u32 landscape, u32 sector, u32 level ) -> bool {
        auto &layout{ mLayouts[landscape] };
        const auto previous{ layout.mSectorLevels[sector] };
        const u32 block{ level == 0 ? 0 : AllocateBlock( level ) };

        if ( block == kInvalid ) {
            return false;
        }

        eastl::vector<u32> contents( GetBlockSize( level ), kInvalid );

        if ( previous.mLevel != 0 ) {
            const u32 end{ previous.mBlock + GetBlockSize( previous.mLevel ) };

            for ( u32 slot{}; slot < kSlotCount; ++slot ) {
                const u32 entry{ mSlots[slot].mEntry };

                if ( entry == kInvalid || entry < previous.mBlock || entry >= end ) {
                    continue;
                }

                Page page{};
                if ( !Decode( entry, page ) ) {
                    continue;
                }

                const i32 mip{ as<i32>( page.mMip ) + as<i32>( level ) - as<i32>( previous.mLevel ) };
                mResident.erase( entry );

                if ( mip < 0 || mip >= as<i32>( level ) ) {
                    mSlots[slot] = Slot{};
                    continue;
                }

                const u32 side{ 1u << ( level - as<u32>( mip ) ) };
                const u32 local{ GetSectorMipOffset( level, as<u32>( mip ) ) + page.mCoordinates.y * side + page.mCoordinates.x };
                contents[local] = slot;
                mSlots[slot].mEntry = block + local;
                mResident[block + local] = slot;
            }

            FreeBlock( previous.mLevel, previous.mBlock );
        }

        layout.mSectorLevels[sector] = { .mLevel = level, .mBlock = block };
        mSectorWrites.push_back( { layout.mFirstSector + sector, ( level << kLevelShift ) | block } );

        if ( level != 0 ) {
            mBlockOwners[block] = { .mLandscape = landscape, .mSector = sector };
            mBlockUploads.push_back( block );
            mBlockUploads.push_back( as<u32>( contents.size() ) );
            mBlockUploads.insert( mBlockUploads.end(), contents.begin(), contents.end() );
        }

        return true;
    }

    // Downgrades first, as they free pool space; then upgrades, the sharpest first.
    auto TerrainVirtualTexture::UpdateSectors() -> void {
        struct Change {
            u32 mLandscape{};
            u32 mSector{};
            u32 mLevel{};
            bool mDowngrade{};
        };

        eastl::vector<Change> changes{};

        for ( u32 landscape{}; landscape < mLayouts.size(); ++landscape ) {
            const auto &layout{ mLayouts[landscape] };

            if ( !layout.mEnabled ) {
                continue;
            }

            for ( u32 sector{}; sector < layout.mSectorLevels.size(); ++sector ) {
                const u32 current{ layout.mSectorLevels[sector].mLevel };
                const u32 target{ GetTargetLevel( landscape, sector, 1.0f ) };

                if ( target > current ) {
                    changes.push_back( { landscape, sector, target, false } );
                }
                else if ( const u32 lower{ GetTargetLevel( landscape, sector, kDowngradeMargin ) }; lower < current ) {
                    changes.push_back( { landscape, sector, lower, true } );
                }
            }
        }

        eastl::sort( changes.begin(), changes.end(), []( const Change &a, const Change &b ) {
            return a.mDowngrade != b.mDowngrade ? a.mDowngrade : a.mLevel > b.mLevel;
        } );

        const auto count{ glm::min<usize>( changes.size(), kMaxSectorChangesPerFrame ) };
        for ( usize index{}; index < count; ++index ) {
            const auto &change{ changes[index] };

            if ( !ChangeLevel( change.mLandscape, change.mSector, change.mLevel ) && !change.mDowngrade ) {
                break;
            }
        }
    }

    auto TerrainVirtualTexture::Allocate( u32 entry, bool pinned ) -> bool {
        u32 chosen{ kInvalid };

        for ( u32 slot{}; slot < kSlotCount; ++slot ) {
            if ( mSlots[slot].mEntry == kInvalid ) {
                chosen = slot;
                break;
            }
        }

        // Otherwise the least recently requested page, unless it was requested lately.
        const bool full{ chosen == kInvalid };
        for ( u32 slot{}; full && slot < kSlotCount; ++slot ) {
            const auto &state{ mSlots[slot] };
            const bool evictable{ !state.mPinned && state.mUsed + kKeepFrames < mFrame };

            if ( evictable && ( chosen == kInvalid || state.mUsed < mSlots[chosen].mUsed ) ) {
                chosen = slot;
            }
        }

        if ( chosen == kInvalid ) {
            return false;
        }

        Release( chosen );
        mSlots[chosen] = { .mEntry = entry, .mUsed = mFrame, .mPinned = pinned };
        mResident[entry] = chosen;
        mTableWrites.push_back( { entry, chosen } );
        mBakes.push_back( { .mEntry = entry, .mSlot = chosen } );
        return true;
    }

    auto TerrainVirtualTexture::Upload( TransferContext &ctx, Blackboard &b ) -> void {
        const auto &info{ b.Get<TerrainVirtualInfo>() };

        mBakes.clear();
        ctx.UploadValue( info.mFeedback, 0, 0u );

        if ( mSectorCount == 0 || mGlobalEnd > kPoolEntries ) {
            return;
        }

        ++mFrame;

        // A new layout starts with every sector at level 0 and an empty pool.
        if ( mTableReset ) {
            const eastl::vector<u32> sectors( mSectorCount, 0u );
            const eastl::vector<u32> table( kPoolEntries, kInvalid );
            const eastl::vector<u32> requests( kRequestWords, 0u );

            ctx.EnsureBufferCapacity( info.mSectorTable, sectors.size() * sizeof( u32 ) );
            ctx.UploadArray( info.mSectorTable, 0, sectors );
            ctx.UploadArray( info.mTable, 0, table );
            ctx.UploadArray( info.mRequests, 0, requests );
            mTableReset = false;
        }

        UpdateSectors();

        eastl::vector<u32> feedback{};
        {
            std::scoped_lock lock{ mFeedbackMutex };
            feedback.swap( mFeedback );
        }

        // Requested pages: resident ones stay, missing ones are baked coarse first, as a coarse page
        // stands in for every finer one under it.
        struct Missing {
            f32 mPageMetres{};
            u32 mEntry{};
        };

        eastl::vector<Missing> missing{};
        for ( const auto entry: feedback ) {
            Page page{};

            if ( !Decode( entry, page ) ) {
                continue;
            }

            if ( const auto resident{ mResident.find( entry ) }; resident != mResident.end() ) {
                mSlots[resident->second].mUsed = mFrame;
                continue;
            }

            const f32 metres{ page.mSector == kInvalid ? kSectorMetres * as<f32>( 1u << page.mMip ) :
                kSectorMetres / as<f32>( 1u << ( page.mLevel - page.mMip ) ) };
            missing.push_back( { metres, entry } );
        }

        eastl::sort( missing.begin(), missing.end(), []( const Missing &a, const Missing &c ) {
            return a.mPageMetres != c.mPageMetres ? a.mPageMetres > c.mPageMetres : a.mEntry < c.mEntry;
        } );

        while ( !mPinned.empty() && mBakes.size() < kMaxBakesPerFrame && Allocate( mPinned.back(), true ) ) {
            mPinned.pop_back();
        }

        u32 previous{ kInvalid };
        bool starved{};
        for ( const auto &request: missing ) {
            if ( request.mEntry == previous ) {
                continue;
            }

            previous = request.mEntry;

            if ( mBakes.size() >= kMaxBakesPerFrame ) {
                break;
            }

            if ( !Allocate( request.mEntry, false ) ) {
                starved = true;
                break;
            }
        }

        // Cache pressure: every slot holds a page seen lately and requests are still unmet, so ask
        // for coarser pages; relax once enough slots are free again.
        const auto freeSlots{ eastl::count_if( mSlots.begin(), mSlots.end(), []( const Slot &slot ) {
            return slot.mEntry == kInvalid;
        } ) };

        if ( starved ) {
            mBias = glm::min( mBias + kBiasRaise, kMaxBias );
        }
        else if ( as<u32>( freeSlots ) > kSlotCount / kRelaxFreeFraction ) {
            mBias = glm::max( mBias - kBiasRelax, 0.0f );
        }

        // New sector blocks first: page allocations this frame may land in them.
        for ( usize index{}; index < mBlockUploads.size(); ) {
            const u32 block{ mBlockUploads[index] };
            const u32 count{ mBlockUploads[index + 1] };
            ctx.Upload( info.mTable, block * sizeof( u32 ), mBlockUploads.data() + index + 2, count * sizeof( u32 ) );
            index += 2 + count;
        }

        for ( const auto &write: mTableWrites ) {
            ctx.UploadValue( info.mTable, write.x * sizeof( u32 ), write.y );
        }

        for ( const auto &write: mSectorWrites ) {
            ctx.UploadValue( info.mSectorTable, write.x * sizeof( u32 ), write.y );
        }

        mBlockUploads.clear();
        mTableWrites.clear();
        mSectorWrites.clear();

        eastl::vector<TerrainVirtualRecord> records( glm::min<usize>( mLayouts.size(), kMaxLandscapes ) );
        for ( usize index{}; index < records.size(); ++index ) {
            const auto &layout{ mLayouts[index] };

            records[index] = {
                .mExtent = mLandscapes[index].mExtent,
                .mSectors = layout.mSectors,
                .mGlobalMips = layout.mGlobalMips,
                .mAlbedo = ctx.GetSRV( info.mAlbedo ),
                .mNormal = ctx.GetSRV( info.mNormal ),
                .mSampler = ctx.GetSampler( info.mSampler ),
                .mFrame = as<u32>( mFrame ),
                .mBias = mBias,
                .mSectorTable = ctx.GetAddress( info.mSectorTable ) + layout.mFirstSector * sizeof( u32 ),
                .mTable = ctx.GetAddress( info.mTable ),
                .mRequests = ctx.GetAddress( info.mRequests ),
                .mGlobalOffsets = layout.mGlobalOffsets,
            };
        }

        if ( !records.empty() ) {
            ctx.UploadArray( info.mRecords, 0, records );
        }

        eastl::fixed_vector<TerrainVirtualBake, kMaxBakesPerFrame, false> bakes{};
        for ( const auto &bake: mBakes ) {
            Page page{};

            if ( !Decode( bake.mEntry, page ) ) {
                continue;
            }

            const auto &layout{ mLayouts[page.mLandscape] };
            const auto &landscape{ mLandscapes[page.mLandscape] };
            float2 origin{};
            f32 metres{};

            if ( page.mSector == kInvalid ) {
                metres = kSectorMetres * as<f32>( 1u << page.mMip );
                origin = float2{ page.mCoordinates } * metres;
            }
            else {
                metres = kSectorMetres / as<f32>( 1u << ( page.mLevel - page.mMip ) );
                const uint2 sector{ page.mSector % layout.mSectors.x, page.mSector / layout.mSectors.x };
                origin = float2{ sector } * kSectorMetres + float2{ page.mCoordinates } * metres;
            }

            bakes.push_back( {
                .mWorld = landscape.mWorld,
                .mUvOrigin = origin / landscape.mExtent,
                .mUvSize = float2{ metres } / landscape.mExtent,
                .mSlot = bake.mSlot,
                .mSurface = page.mLandscape,
                .mFirstVertex = landscape.mFirstVertex,
                .mColumns = landscape.mGrid.x,
                .mRows = landscape.mGrid.y,
            } );
        }

        if ( !bakes.empty() ) {
            ctx.UploadArray( info.mBakes, 0, bakes );
        }

        mBakes.resize( bakes.size() );
    }

    auto TerrainVirtualTexture::Bake( ComputeContext &ctx, Blackboard &b, FGBufferHandle surfaces, FGBufferHandle vertices ) -> void {
        if ( mBakes.empty() ) {
            return;
        }

        const auto &info{ b.Get<TerrainVirtualInfo>() };

        struct Parameters {
            SPointer mBakes{};
            SPointer mSurfaces{};
            SPointer mVertices{};
            u32 mAlbedo{};
            u32 mNormal{};
        } parameters{
            .mBakes = ctx.GetAddress( info.mBakes ),
            .mSurfaces = ctx.GetAddress( surfaces ),
            .mVertices = ctx.GetAddress( vertices ),
            .mAlbedo = ctx.GetUAV( info.mAlbedo ),
            .mNormal = ctx.GetUAV( info.mNormal ),
        };

        constexpr u32 groups{ kSlotTexels / kBakeGroupSize };

        ctx.Bind( info.mBakePipeline );
        ctx.SetParameters( parameters );
        ctx.Dispatch( groups, groups, as<u32>( mBakes.size() ) );
    }

}// namespace mikoto::renderer
