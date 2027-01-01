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

// Mesh residency: allocation, eviction and repacking of the shared geometry arenas,
// and the GPU mesh and level-of-detail tables that describe them.

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryArena.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>

namespace mikoto::renderer {
    using namespace core;

    // Meshes no view has drawn for this many scene preparations are evicted.
    static constexpr u64 kEvictionDelay{ 120 };

    // An arena of which less than half is in use, and more than this unused, is packed again.
    static constexpr usize kMostUnusedBytes{ 64ull * 1024 * 1024 };

    static constexpr u32 kTriangleCorners{ 3 };

    static auto GetUnits( const usize bytes, const usize alignment ) -> u32 {
        return as<u32>( ( bytes + alignment - 1 ) / alignment );
    }

    static auto Allocate( RangeAllocator &ranges, const u32 count ) -> u32 {
        if ( count == 0 ) {
            return 0;
        }

        auto first{ ranges.Allocate( count ) };

        if ( !first ) {
            ranges.Grow( ranges.GetCapacity() + count );
            first = ranges.Allocate( count );
        }

        return *first;
    }

    // The vertex streams, and the morph targets behind them.
    static auto GetAttributeUnits( const MeshRenderData &mesh ) -> u32 {
        const auto *morphs{ mesh.GetMorphTargets() };
        return GetUnits( mesh.GetAttributes().size(), kGeometryAttributeAlignment ) + ( morphs ? GetUnits( morphs->GetData().size(), kGeometryAttributeAlignment ) : 0 );
    }

    static auto IsWasteful( const RangeAllocator &ranges, const usize unitBytes ) -> bool {
        const auto unused{ ranges.GetCapacity() - ranges.GetUsed() };
        return unused > ranges.GetUsed() && unused * unitBytes > kMostUnusedBytes;
    }

    static auto GetArenaDescription( eastl::string_view name, usize bytes, rhi::BufferUsageFlags extra = rhi::BufferUsageFlagsBits::None,
        rhi::Format format = rhi::Format::eUnknown ) -> rhi::BufferCreateDescription {
        return rhi::BufferCreateDescription{}
            .SetName( name )
            .SetByteSize( bytes )
            .SetFormat( format )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource |
                rhi::BufferUsageFlagsBits::CopyDest | extra )
            .SetHeapType( rhi::HeapType::eDeviceLocal )
            .SetCpuAccessType( rhi::AccessType::eRead );
    }

    // Uploads [first, first + count) runs of sorted, unique indices.
    template<typename Visit>
    static auto ForEachRun( eastl::vector<u32> &indices, Visit &&visit ) -> void {
        eastl::sort( indices.begin(), indices.end() );
        indices.erase( eastl::unique( indices.begin(), indices.end() ), indices.end() );

        for ( usize first{}; first < indices.size(); ) {
            usize count{ 1 };

            while ( first + count < indices.size() && indices[first + count] == indices[first] + count ) {
                ++count;
            }

            visit( indices[first], as<u32>( count ) );
            first += count;
        }

        indices.clear();
    }

    GeometryArena::GeometryArena() {
        // Native buffers appear on first import; preparation grows them to the payload.
        constexpr usize initialBytes{ 1024 * 1024 };
        constexpr usize initialTableBytes{ 65'536 };

        mAttributes->mDescription = GetArenaDescription( "GeometryAttributeArena", initialBytes );
        mIndices->mDescription = GetArenaDescription( "GeometryIndexArena", initialBytes, rhi::BufferUsageFlagsBits::Index, rhi::Format::eR32_UINT );
        mMeshlets->mDescription = GetArenaDescription( "GeometryMeshletArena", initialTableBytes );
        mMeshTable->mDescription = GetArenaDescription( "GeometryMeshTable", initialTableBytes );
        mLodTable->mDescription = GetArenaDescription( "GeometryLodTable", initialTableBytes );
    }

    auto GeometryArena::Acquire( const MeshRenderDataHandle &mesh ) -> u32 {
        if ( const auto found{ mSlots.find( mesh.GetPtr() ) }; found != mSlots.end() ) {
            return found->second;
        }

        u32 slot{};

        if ( !mFreeSlots.empty() ) {
            slot = mFreeSlots.back();
            mFreeSlots.pop_back();
        }
        else {
            slot = as<u32>( mEntries.size() );

            if ( slot >= kGeometryMaxMeshes ) {
                MKT_THROW_RUNTIME_ERROR( "Scene geometry exceeds the resident mesh capacity." );
            }

            mEntries.emplace_back();
            mRecords.emplace_back();
        }

        mEntries[slot] = Entry{ .mSource = mesh, .mFullMesh = mesh };
        mEntries[slot].mAllocation.mSlot = slot;
        mSlots.emplace( mesh.GetPtr(), slot );

        Place( slot );
        ++mLayoutRevision;

        return slot;
    }

    auto GeometryArena::Find( const MeshRenderData *mesh ) const -> const GeometryMeshAllocation * {
        const auto found{ mSlots.find( mesh ) };

        return found != mSlots.end() ? &mEntries[found->second].mAllocation : nullptr;
    }

    auto GeometryArena::Get( u32 slot ) const -> const GeometryMeshAllocation & {
        return mEntries[slot].mAllocation;
    }

    auto GeometryArena::GetRecord( u32 slot ) const -> const GeometryMeshRecord & {
        return mRecords[slot];
    }

    auto GeometryArena::GetSource( u32 slot ) const -> const MeshRenderDataHandle & {
        return mEntries[slot].mSource;
    }

    auto GeometryArena::GetFullMesh( u32 slot ) const -> const MeshRenderDataHandle & {
        return mEntries[slot].mFullMesh;
    }

    auto GeometryArena::GetFirstLevel( u32 slot ) const -> u32 {
        return mEntries[slot].mFirstLevel;
    }

    auto GeometryArena::UseVersion( u32 slot, u32 level, const MeshRenderDataHandle &version ) -> void {
        auto &entry{ mEntries[slot] };

        if ( entry.mSource != entry.mFullMesh ) {
            mSlots.erase( entry.mSource.GetPtr() );
        }

        Release( slot );
        entry.mSource = version;
        entry.mFirstLevel = level;
        mSlots.insert_or_assign( version.GetPtr(), slot );
        Place( slot );
        ++mLayoutRevision;
    }

    auto GeometryArena::UseFullMesh( u32 slot ) -> bool {
        if ( mEntries[slot].mFirstLevel == 0 ) {
            return false;
        }

        UseVersion( slot, 0, MeshRenderDataHandle{ mEntries[slot].mFullMesh } );
        return true;
    }

    auto GeometryArena::GetSlotCount() const -> u32 {
        return as<u32>( mEntries.size() );
    }

    auto GeometryArena::GetMemory() const -> GeometryArenaMemory {
        const auto measure{ []( const MeshRenderData &mesh ) {
            return usize{ GetAttributeUnits( mesh ) } * kGeometryAttributeAlignment + ( mesh.GetIndices().size() + mesh.GetLodIndices().size() ) * sizeof( u32 );
        } };
        GeometryArenaMemory memory{};

        for ( const auto &entry: mEntries ) {
            if ( entry.mSource ) {
                memory.mUsedBytes += measure( *entry.mSource );
                memory.mFullBytes += measure( *entry.mFullMesh );
            }
        }

        return memory;
    }

    auto GeometryArena::Touch( u32 slot, u64 revision ) -> void {
        mEntries[slot].mLastSeen = revision;
    }

    auto GeometryArena::CollectUnused( u64 revision ) -> void {
        // Sweep rarely: an object leaving and re-entering the scene keeps its range.
        if ( revision % kEvictionDelay != 0 ) {
            return;
        }

        for ( u32 slot{}; slot < mEntries.size(); ++slot ) {
            auto &entry{ mEntries[slot] };

            if ( entry.mSource && revision - entry.mLastSeen >= kEvictionDelay ) {
                mSlots.erase( entry.mSource.GetPtr() );
                mSlots.erase( entry.mFullMesh.GetPtr() );
                Release( slot );
                entry = {};
                mRecords[slot] = {};
                mDirtyRecords.push_back( slot );
                mFreeSlots.push_back( slot );
                mLodsDirty = true;
            }
        }
    }

    auto GeometryArena::Refresh( u32 slot ) -> void {
        mRefreshed.push_back( slot );
    }

    auto GeometryArena::SetVirtualMesh( u32 slot, u32 virtualMesh ) -> void {
        if ( mEntries[slot].mVirtualMesh != virtualMesh ) {
            mEntries[slot].mVirtualMesh = virtualMesh;
            mRecords[slot].mVirtualMesh = virtualMesh;
            mDirtyRecords.push_back( slot );
        }
    }

    auto GeometryArena::GetVirtualMesh( u32 slot ) const -> u32 {
        return mEntries[slot].mVirtualMesh;
    }

    auto GeometryArena::RequestRepack() -> void {
        mRepack = true;
    }

    auto GeometryArena::GetLayoutRevision() const -> u64 {
        return mLayoutRevision;
    }

    auto GeometryArena::IsUploadPending() const -> bool {
        return mUploadAll || !mDirtyRecords.empty() || !mRefreshed.empty() || mLodsDirty ||
               eastl::any_of( mEntries.begin(), mEntries.end(), []( const Entry &entry ) {
                   return entry.mSource && !entry.mUploaded;
               } );
    }

    auto GeometryArena::Clear() -> void {
        mEntries.clear();
        mRecords.clear();
        mLods.clear();
        mFreeSlots.clear();
        mDirtyRecords.clear();
        mRefreshed.clear();
        mSlots.clear();
        mAttributeRanges.Reset( 0 );
        mIndexRanges.Reset( 0 );
        mMeshletRanges.Reset( 0 );
        mRepack = false;
        mMeshletsResident = false;
        mLodsDirty = true;
        mUploadAll = true;
        ++mLayoutRevision;
    }

    auto GeometryArena::Place( u32 slot ) -> void {
        auto &entry{ mEntries[slot] };
        const auto &source{ *entry.mSource };
        auto &allocation{ entry.mAllocation };

        const auto place{ []( RangeAllocator &ranges, const u32 count ) {
            return Range{ .mFirst = Allocate( ranges, count ), .mCount = count };
        } };
        entry.mAttributes = place( mAttributeRanges, GetAttributeUnits( source ) );
        entry.mIndices = place( mIndexRanges, as<u32>( source.GetIndices().size() + source.GetLodIndices().size() ) );
        entry.mMeshlets = place( mMeshletRanges, GetUnits( source.GetMeshletData().size(), kGeometryMeshletAlignment ) );

        if ( mAttributeRanges.GetCapacity() * kGeometryAttributeAlignment > kGeometryAttributeBudget ||
             mIndexRanges.GetCapacity() * sizeof( u32 ) > kGeometryIndexBudget ) {
            MKT_THROW_RUNTIME_ERROR( "Scene geometry arena capacity exceeded. Increase the geometry budgets." );
        }

        const auto attributeStart{ entry.mAttributes.mFirst * kGeometryAttributeAlignment };

        // Static meshes omit the four skinning streams; their offsets stay zero.
        const usize streams{ source.IsSkinned() ? kMeshStreamCount : as<usize>( MeshStream::Joints0 ) };
        allocation.mStreamOffsets = {};

        for ( usize stream{}; stream < streams; ++stream ) {
            allocation.mStreamOffsets[stream] = as<u32>( attributeStart + source.GetOffsets()[stream] );
        }

        allocation.mMorphOffset = source.GetMorphTargets() ? as<u32>( ( entry.mAttributes.mFirst + GetUnits( source.GetAttributes().size(), kGeometryAttributeAlignment ) ) * kGeometryAttributeAlignment ) : 0u;
        allocation.mFirstIndex = entry.mIndices.mFirst;
        allocation.mIndexCount = as<u32>( source.GetIndices().size() );
        allocation.mFirstLodIndex = allocation.mFirstIndex + allocation.mIndexCount;
        allocation.mMeshletOffset = as<u32>( entry.mMeshlets.mFirst * kGeometryMeshletAlignment );

        entry.mUploaded = false;
        mLodsDirty = true;
        WriteRecord( slot );
    }

    auto GeometryArena::Release( u32 slot ) -> void {
        const auto &entry{ mEntries[slot] };
        mAttributeRanges.Free( entry.mAttributes.mFirst, entry.mAttributes.mCount );
        mIndexRanges.Free( entry.mIndices.mFirst, entry.mIndices.mCount );
        mMeshletRanges.Free( entry.mMeshlets.mFirst, entry.mMeshlets.mCount );
        mRepack |= IsWasteful( mAttributeRanges, kGeometryAttributeAlignment ) || IsWasteful( mIndexRanges, sizeof( u32 ) ) ||
                   IsWasteful( mMeshletRanges, kGeometryMeshletAlignment );
    }

    auto GeometryArena::WriteRecord( u32 slot ) -> void {
        const auto &entry{ mEntries[slot] };
        const auto &source{ *entry.mSource };
        const auto &allocation{ entry.mAllocation };
        const auto &meshlets{ source.GetMeshletStreams() };
        const auto &offsets{ allocation.mStreamOffsets };
        const auto stream{ [&]( MeshStream which ) {
            return offsets[as<usize>( which )];
        } };

        mRecords[slot] = GeometryMeshRecord{
            .mCenter = source.GetSortCenter(),
            .mVertexCount = source.GetVertexCount(),
            .mExtent = source.GetBoundsExtent(),
            .mFirstIndex = allocation.mFirstIndex,
            .mIndexCount = allocation.mIndexCount,
            .mPositionOffset = stream( MeshStream::Position ),
            .mNormalOffset = stream( MeshStream::Normal ),
            .mColorOffset = stream( MeshStream::Color ),
            .mUv0Offset = stream( MeshStream::UV0 ),
            .mUv1Offset = stream( MeshStream::UV1 ),
            .mJoints0Offset = stream( MeshStream::Joints0 ),
            .mWeights0Offset = stream( MeshStream::Weights0 ),
            .mJoints1Offset = stream( MeshStream::Joints1 ),
            .mWeights1Offset = stream( MeshStream::Weights1 ),
            .mMeshletCount = meshlets.mCount,
            .mMeshletDescriptions = allocation.mMeshletOffset + as<u32>( meshlets.mDescriptions ),
            .mMeshletVertices = allocation.mMeshletOffset + as<u32>( meshlets.mVertices ),
            .mMeshletTriangles = allocation.mMeshletOffset + as<u32>( meshlets.mTriangles ),
            .mMeshletTriangleIds = allocation.mMeshletOffset + as<u32>( meshlets.mTriangleMeshletIds ),
            .mVirtualMesh = entry.mVirtualMesh,
            .mFullTriangles = as<u32>( entry.mFullMesh->GetIndices().size() / kTriangleCorners ),
            .mMorphOffset = allocation.mMorphOffset,
        };

        mDirtyRecords.push_back( slot );
    }

    auto GeometryArena::Layout() -> void {
        // Compact every live range in slot order; uploads restore their contents.
        mAttributeRanges.Reset( 0 );
        mIndexRanges.Reset( 0 );
        mMeshletRanges.Reset( 0 );

        for ( u32 slot{}; slot < mEntries.size(); ++slot ) {
            if ( mEntries[slot].mSource ) {
                Place( slot );
            }
        }

        mUploadAll = true;
        ++mLayoutRevision;
    }

    auto GeometryArena::Prepare( FGResourcePreparationContext &context, const GeometrySceneInfo &info ) -> bool {
        MKT_BEGIN_PROFILER();

        const auto revision{ mLayoutRevision };

        if ( mRepack ) {
            Layout();
        }

        const auto attributeBytes{ mAttributeRanges.GetCapacity() * kGeometryAttributeAlignment };
        const auto indexBytes{ mIndexRanges.GetCapacity() * sizeof( u32 ) };
        const auto meshletBytes{ mMeshletRanges.GetCapacity() * kGeometryMeshletAlignment };

        if ( mRepack ) {
            // Shrink to the live payload; the upload pass refills every range.
            context.ReplaceBufferStorage( info.mAttributeBuffer, attributeBytes );
            context.ReplaceBufferStorage( info.mIndexBuffer, indexBytes );

            if ( info.mMeshletBuffer.mHandle ) {
                context.ReplaceBufferStorage( info.mMeshletBuffer, meshletBytes );
            }

            mMeshletsResident = false;
            mRepack = false;
        }

        // Growth replaces storage without copying: everything is uploaded again.
        bool moved{ context.EnsureBufferCapacity( info.mAttributeBuffer, attributeBytes ) };
        moved |= context.EnsureBufferCapacity( info.mIndexBuffer, indexBytes );

        if ( info.mMeshletBuffer.mHandle && context.EnsureBufferCapacity( info.mMeshletBuffer, meshletBytes ) ) {
            mMeshletsResident = false;
        }

        mUploadAll |= moved;

        if ( context.EnsureBufferCapacity( info.mMeshBuffer, mRecords.size() * sizeof( GeometryMeshRecord ) ) ) {
            for ( u32 slot{}; slot < mRecords.size(); ++slot ) {
                mDirtyRecords.push_back( slot );
            }
        }

        if ( mLodsDirty ) {
            mLods.clear();

            for ( u32 slot{}; slot < mEntries.size(); ++slot ) {
                const auto &entry{ mEntries[slot] };
                auto &record{ mRecords[slot] };

                record.mLodOffset = as<u32>( mLods.size() );
                record.mLodCount = 0;

                if ( !entry.mSource ) {
                    continue;
                }

                for ( const auto &lod: entry.mSource->GetLods() ) {
                    mLods.push_back( GeometryLod{
                        .mFirstIndex = entry.mAllocation.mFirstLodIndex + lod.mFirstIndex,
                        .mIndexCount = lod.mIndexCount,
                        .mError = lod.mError,
                        .mScreenHeight = lod.mScreenHeight,
                        .mFirstMeshlet = lod.mFirstMeshlet,
                        .mMeshletCount = lod.mMeshletCount,
                    } );
                }

                record.mLodCount = as<u32>( entry.mSource->GetLods().size() );
                mDirtyRecords.push_back( slot );
            }

            context.EnsureBufferCapacity( info.mLodBuffer, eastl::max<usize>( 1, mLods.size() ) * sizeof( GeometryLod ) );
        }

        if ( mUploadAll ) {
            for ( auto &entry: mEntries ) {
                entry.mUploaded = false;
            }
        }

        mUploadAll = false;

        return revision != mLayoutRevision || moved;
    }

    auto GeometryArena::Upload( TransferContext &context, const GeometrySceneInfo &info ) -> void {
        MKT_BEGIN_PROFILER();

        const bool meshlets{ info.mMeshletBuffer.mHandle ? true : false };

        // The meshlet arena is optional: a view enabling mesh shaders later fills it once.
        const bool fillMeshlets{ meshlets && !mMeshletsResident };

        const auto copyMeshlets{ [&]( const Entry &entry ) {
            const auto data{ entry.mSource->GetMeshletData() };

            if ( meshlets && !data.empty() ) {
                context.Upload( info.mMeshletBuffer, entry.mAllocation.mMeshletOffset, data.data(), data.size() );
            }
        } };

        // Whole meshes: new ranges, and every range after a repack or growth.
        for ( auto &entry: mEntries ) {
            if ( !entry.mSource || entry.mUploaded ) {
                continue;
            }

            const auto &source{ *entry.mSource };
            const auto &allocation{ entry.mAllocation };
            const auto position{ as<usize>( MeshStream::Position ) };
            const auto base{ allocation.mStreamOffsets[position] - source.GetOffsets()[position] };
            const auto attributes{ source.GetAttributes() };
            const auto indices{ source.GetIndices() };
            const auto lodIndices{ source.GetLodIndices() };

            context.Upload( info.mAttributeBuffer, base, attributes.data(), attributes.size() );

            if ( const auto *morphs{ source.GetMorphTargets() } ) {
                context.Upload( info.mAttributeBuffer, allocation.mMorphOffset, morphs->GetData().data(), morphs->GetData().size() );
            }

            context.Upload( info.mIndexBuffer, usize{ allocation.mFirstIndex } * sizeof( u32 ), indices.data(), indices.size_bytes() );

            if ( !lodIndices.empty() ) {
                context.Upload( info.mIndexBuffer, usize{ allocation.mFirstLodIndex } * sizeof( u32 ), lodIndices.data(), lodIndices.size_bytes() );
            }

            copyMeshlets( entry );
            entry.mUploaded = true;
            entry.mUploadedRevision = source.GetRevision();
        }

        // Deformed CPU streams keep their topology: refresh attributes and meshlet bounds only.
        for ( const auto slot: mRefreshed ) {
            auto &entry{ mEntries[slot] };

            if ( !entry.mSource || entry.mUploadedRevision == entry.mSource->GetRevision() ) {
                continue;
            }

            const auto &source{ *entry.mSource };
            const auto position{ as<usize>( MeshStream::Position ) };
            const auto base{ entry.mAllocation.mStreamOffsets[position] - source.GetOffsets()[position] };
            const auto attributes{ source.GetAttributes() };

            context.Upload( info.mAttributeBuffer, base, attributes.data(), attributes.size() );
            copyMeshlets( entry );
            entry.mUploadedRevision = source.GetRevision();
        }

        mRefreshed.clear();

        if ( fillMeshlets ) {
            for ( const auto &entry: mEntries ) {
                if ( entry.mSource ) {
                    copyMeshlets( entry );
                }
            }
        }

        mMeshletsResident |= meshlets;

        ForEachRun( mDirtyRecords, [&]( u32 first, u32 count ) {
            context.Upload( info.mMeshBuffer, usize{ first } * sizeof( GeometryMeshRecord ), mRecords.data() + first, count * sizeof( GeometryMeshRecord ) );
        } );

        if ( mLodsDirty && !mLods.empty() ) {
            context.Upload( info.mLodBuffer, 0, mLods.data(), mLods.size() * sizeof( GeometryLod ) );
        }

        mLodsDirty = false;
    }
}// namespace mikoto::renderer
