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
// and the GPU mesh and shadow-LOD tables that describe them.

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

    static auto AlignUp( usize value, usize alignment ) -> usize {
        return ( value + alignment - 1 ) / alignment * alignment;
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
        mShadowLodTable->mDescription = GetArenaDescription( "GeometryShadowLodTable", initialTableBytes );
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

        mEntries[slot] = Entry{ .mSource = mesh };
        mEntries[slot].mAllocation.mSlot = slot;
        mSlots.emplace( mesh.GetPtr(), slot );

        // A reused slot sits inside the packed ranges: append past the end instead.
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

    auto GeometryArena::GetSource( u32 slot ) const -> const MeshRenderData * {
        return mEntries[slot].mSource.GetPtr();
    }

    auto GeometryArena::GetSlotCount() const -> u32 {
        return as<u32>( mEntries.size() );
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
                entry = {};
                mRecords[slot] = {};
                mDirtyRecords.push_back( slot );
                mFreeSlots.push_back( slot );
                mRepack = true;
            }
        }
    }

    auto GeometryArena::Refresh( u32 slot ) -> void {
        mRefreshed.push_back( slot );
    }

    auto GeometryArena::RequestRepack() -> void {
        mRepack = true;
    }

    auto GeometryArena::GetLayoutRevision() const -> u64 {
        return mLayoutRevision;
    }

    auto GeometryArena::IsUploadPending() const -> bool {
        return mUploadAll || !mDirtyRecords.empty() || !mRefreshed.empty() || mShadowLodsDirty ||
               eastl::any_of( mEntries.begin(), mEntries.end(), []( const Entry &entry ) {
                   return entry.mSource && !entry.mUploaded;
               } );
    }

    auto GeometryArena::Clear() -> void {
        mEntries.clear();
        mRecords.clear();
        mShadowLods.clear();
        mFreeSlots.clear();
        mDirtyRecords.clear();
        mRefreshed.clear();
        mSlots.clear();
        mAttributeBytes = 0;
        mIndexCount = 0;
        mMeshletBytes = 0;
        mRepack = false;
        mMeshletsResident = false;
        mShadowLodsDirty = true;
        mUploadAll = true;
        ++mLayoutRevision;
    }

    auto GeometryArena::Place( u32 slot ) -> void {
        auto &entry{ mEntries[slot] };
        const auto &source{ *entry.mSource };
        auto &allocation{ entry.mAllocation };

        const auto attributeStart{ AlignUp( mAttributeBytes, kGeometryAttributeAlignment ) };
        const auto meshletStart{ AlignUp( mMeshletBytes, kGeometryMeshletAlignment ) };
        const auto indexCount{ source.GetIndices().size() + source.GetShadowIndices().size() };

        if ( attributeStart + source.GetAttributes().size() > kGeometryAttributeBudget ||
             ( mIndexCount + indexCount ) * sizeof( u32 ) > kGeometryIndexBudget ) {
            MKT_THROW_RUNTIME_ERROR( "Scene geometry arena capacity exceeded. Increase the geometry budgets." );
        }

        // Static meshes omit the four skinning streams; their offsets stay zero.
        const usize streams{ source.IsSkinned() ? kMeshStreamCount : as<usize>( MeshStream::Joints0 ) };
        allocation.mStreamOffsets = {};

        for ( usize stream{}; stream < streams; ++stream ) {
            allocation.mStreamOffsets[stream] = as<u32>( attributeStart + source.GetOffsets()[stream] );
        }

        allocation.mFirstIndex = as<u32>( mIndexCount );
        allocation.mIndexCount = as<u32>( source.GetIndices().size() );
        allocation.mShadowFirstIndex = allocation.mFirstIndex + allocation.mIndexCount;
        allocation.mMeshletOffset = as<u32>( meshletStart );

        mAttributeBytes = attributeStart + source.GetAttributes().size();
        mIndexCount += indexCount;
        mMeshletBytes = meshletStart + source.GetMeshletData().size();

        entry.mUploaded = false;
        mShadowLodsDirty = true;
        WriteRecord( slot );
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
        };

        mDirtyRecords.push_back( slot );
    }

    auto GeometryArena::Layout() -> void {
        // Compact every live range in slot order; uploads restore their contents.
        mAttributeBytes = 0;
        mIndexCount = 0;
        mMeshletBytes = 0;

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

            // Shrink to the live payload; the upload pass refills every range.
            context.ReplaceBufferStorage( info.mAttributeBuffer, mAttributeBytes );
            context.ReplaceBufferStorage( info.mIndexBuffer, mIndexCount * sizeof( u32 ) );

            if ( info.mMeshletBuffer.mHandle ) {
                context.ReplaceBufferStorage( info.mMeshletBuffer, mMeshletBytes );
            }

            mMeshletsResident = false;
            mRepack = false;
        }

        // Growth replaces storage without copying: everything is uploaded again.
        bool moved{ context.EnsureBufferCapacity( info.mAttributeBuffer, mAttributeBytes ) };
        moved |= context.EnsureBufferCapacity( info.mIndexBuffer, mIndexCount * sizeof( u32 ) );

        if ( info.mMeshletBuffer.mHandle && context.EnsureBufferCapacity( info.mMeshletBuffer, mMeshletBytes ) ) {
            mMeshletsResident = false;
        }

        mUploadAll |= moved;

        if ( context.EnsureBufferCapacity( info.mMeshBuffer, mRecords.size() * sizeof( GeometryMeshRecord ) ) ) {
            for ( u32 slot{}; slot < mRecords.size(); ++slot ) {
                mDirtyRecords.push_back( slot );
            }
        }

        if ( mShadowLodsDirty ) {
            mShadowLods.clear();

            for ( u32 slot{}; slot < mEntries.size(); ++slot ) {
                const auto &entry{ mEntries[slot] };
                auto &record{ mRecords[slot] };

                record.mShadowLodOffset = as<u32>( mShadowLods.size() );
                record.mShadowLodCount = 0;

                if ( !entry.mSource ) {
                    continue;
                }

                for ( const auto &lod: entry.mSource->GetShadowLods() ) {
                    mShadowLods.push_back( GeometryShadowLod{
                        .mFirstIndex = entry.mAllocation.mShadowFirstIndex + lod.mFirstIndex,
                        .mIndexCount = lod.mIndexCount,
                        .mError = lod.mError,
                    } );
                }

                record.mShadowLodCount = as<u32>( entry.mSource->GetShadowLods().size() );
                mDirtyRecords.push_back( slot );
            }

            context.EnsureBufferCapacity( info.mShadowLodBuffer, eastl::max<usize>( 1, mShadowLods.size() ) * sizeof( GeometryShadowLod ) );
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
            const auto shadowIndices{ source.GetShadowIndices() };

            context.Upload( info.mAttributeBuffer, base, attributes.data(), attributes.size() );
            context.Upload( info.mIndexBuffer, usize{ allocation.mFirstIndex } * sizeof( u32 ), indices.data(), indices.size_bytes() );

            if ( !shadowIndices.empty() ) {
                context.Upload( info.mIndexBuffer, usize{ allocation.mShadowFirstIndex } * sizeof( u32 ), shadowIndices.data(), shadowIndices.size_bytes() );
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

        if ( mShadowLodsDirty && !mShadowLods.empty() ) {
            context.Upload( info.mShadowLodBuffer, 0, mShadowLods.data(), mShadowLods.size() * sizeof( GeometryShadowLod ) );
        }

        mShadowLodsDirty = false;
    }
}// namespace mikoto::renderer
