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
#include <EASTL/array.h>

#include <Core/Profiler.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/CompatibilityRenderer/CompatibilityPassResources.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityMeshArena.hh>

namespace mikoto::renderer {
    static constexpr core::usize kAttributeAlignment{ 16 };
    static constexpr core::usize kInitialAttributeBytes{ 1u << 20 };
    static constexpr core::usize kInitialIndexBytes{ 1u << 18 };

    // A mesh unused for this many frames is dropped; the arena repacks once dead space
    // outweighs the live data and exceeds kRepackThreshold bytes.
    static constexpr core::u64 kEvictionFrames{ 240 };
    static constexpr core::usize kRepackThreshold{ 1u << 22 };

    MKT_NODISCARD static constexpr auto AlignUp( core::usize value, core::usize alignment ) -> core::usize {
        return ( value + alignment - 1 ) & ~( alignment - 1 );
    }

    auto CompatibilityMeshArena::Register( FrameGraph &graph, CompatibilityTargets & ) -> void {
        // Graph buffers start empty: every mesh is uploaded again.
        mEntries.clear();
        mPending.clear();
        mAttributeEnd = mIndexEnd = mLiveAttributeBytes = mLiveIndices = 0;

        mAttributes = graph.Create( FGBufferDescription{}
            .SetName( "Compatibility.MeshAttributes" )
            .SetUsage( rhi::BufferUsageFlagsBits::Vertex | rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( kInitialAttributeBytes ) );
        mIndices = graph.Create( FGBufferDescription{}
            .SetName( "Compatibility.MeshIndices" )
            .SetUsage( rhi::BufferUsageFlagsBits::Index | rhi::BufferUsageFlagsBits::CopyDest )
            .SetFormat( rhi::Format::eR32_UINT )
            .SetSizeBytes( kInitialIndexBytes ) );

        graph.AddTask( FGTask::Transfer( kUploadPass, kPassGroup )
            .CopyDestination( mAttributes )
            .CopyDestination( mIndices )
            .Executes( [this]( TransferContext &context ) {
                Upload( context );
            } ) );
    }

    auto CompatibilityMeshArena::Acquire( const MeshRenderDataHandle &mesh ) -> void {
        auto &entry{ mEntries[mesh.GetPtr()] };

        if ( !entry.mSource ) {
            entry.mSource = mesh;
        }

        entry.mLastFrame = mFrame;
    }

    auto CompatibilityMeshArena::Place( Entry &entry ) -> void {
        const auto &mesh{ *entry.mSource };
        const auto bytes{ AlignUp( mesh.GetAttributes().size(), kAttributeAlignment ) };
        const auto indices{ core::as<core::u32>( mesh.GetIndices().size() ) };
        const auto lodIndices{ core::as<core::u32>( mesh.GetLodIndices().size() ) };

        entry.mRange = CompatibilityMeshRange{
            .mAttributeOffset = mAttributeEnd,
            .mFirstIndex = core::as<core::u32>( mIndexEnd ),
            .mIndexCount = indices,
            .mFirstLodIndex = core::as<core::u32>( mIndexEnd ) + indices,
            .mLodIndexCount = lodIndices,
        };
        entry.mPlaced = true;
        entry.mUploaded = false;

        mAttributeEnd += bytes;
        mIndexEnd += indices + lodIndices;
        mLiveAttributeBytes += bytes;
        mLiveIndices += indices + lodIndices;
    }

    auto CompatibilityMeshArena::Repack() -> void {
        mAttributeEnd = mIndexEnd = mLiveAttributeBytes = mLiveIndices = 0;

        for ( auto &[mesh, entry]: mEntries ) {
            Place( entry );
        }
    }

    auto CompatibilityMeshArena::Prepare( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        bool removed{};

        for ( auto entry{ mEntries.begin() }; entry != mEntries.end(); ) {
            if ( mFrame - entry->second.mLastFrame > kEvictionFrames ) {
                if ( entry->second.mPlaced ) {
                    mLiveAttributeBytes -= AlignUp( entry->second.mSource->GetAttributes().size(), kAttributeAlignment );
                    mLiveIndices -= entry->second.mRange.mIndexCount + entry->second.mRange.mLodIndexCount;
                }

                entry = mEntries.erase( entry );
                removed = true;
            }
            else {
                ++entry;
            }
        }

        const auto dead{ mAttributeEnd - mLiveAttributeBytes };

        if ( removed && dead > mLiveAttributeBytes && dead > kRepackThreshold ) {
            Repack();
        }

        for ( auto &[mesh, entry]: mEntries ) {
            if ( !entry.mPlaced ) {
                Place( entry );
            }
        }

        // Grown storage starts empty ( GrowBuffer copies nothing ): upload everything again.
        bool grown{};
        graph.PrepareResources( [&]( FGResourcePreparationContext &context, core::Blackboard & ) {
            grown |= context.EnsureBufferCapacity( mAttributes, eastl::max<core::usize>( mAttributeEnd, kAttributeAlignment ) );
            grown |= context.EnsureBufferCapacity( mIndices, eastl::max<core::usize>( mIndexEnd, 1 ) * sizeof( core::u32 ) );
        } );

        mPending.clear();

        for ( auto &[mesh, entry]: mEntries ) {
            // Cloth and soft bodies rewrite their streams in place and bump the revision.
            if ( grown || !entry.mUploaded || entry.mUploadedRevision != mesh->GetRevision() ) {
                mPending.push_back( mesh );
                entry.mUploaded = true;
                entry.mUploadedRevision = mesh->GetRevision();
            }
        }

        if ( mPending.empty() ) {
            graph.DisablePass( kUploadPass );
        }
        else {
            graph.EnablePass( kUploadPass );
        }

        ++mFrame;
    }

    auto CompatibilityMeshArena::Find( const MeshRenderData *mesh ) const -> const CompatibilityMeshRange * {
        const auto entry{ mEntries.find( mesh ) };
        return entry != mEntries.end() && entry->second.mPlaced ? &entry->second.mRange : nullptr;
    }

    auto CompatibilityMeshArena::Upload( TransferContext &context ) -> void {
        for ( const auto *mesh: mPending ) {
            const auto &range{ mEntries.at( mesh ).mRange };
            const auto attributes{ mesh->GetAttributes() };
            const auto indices{ mesh->GetIndices() };

            context.Upload( mAttributes, range.mAttributeOffset, attributes.data(), attributes.size() );
            context.Upload( mIndices, core::usize{ range.mFirstIndex } * sizeof( core::u32 ), indices.data(), indices.size_bytes() );

            if ( const auto lodIndices{ mesh->GetLodIndices() }; !lodIndices.empty() ) {
                context.Upload( mIndices, core::usize{ range.mFirstLodIndex } * sizeof( core::u32 ), lodIndices.data(), lodIndices.size_bytes() );
            }
        }
    }

    auto CompatibilityMeshArena::BindIndices( RasterContext &context ) const -> void {
        context.BindIndexBuffer( mIndices );
    }

    auto CompatibilityMeshArena::BindStreams( RasterContext &context, const MeshRenderData &mesh, const CompatibilityMeshRange &range, bool skinned ) const -> void {
        const auto &offsets{ mesh.GetOffsets() };
        const auto streamCount{ skinned ? kSkinnedStreamCount : kStreamCount };

        for ( core::u32 stream{}; stream < streamCount; ++stream ) {
            context.BindVertexBuffer( mAttributes, kStreamStrides[stream], stream, range.mAttributeOffset + offsets[stream] );
        }
    }
}// namespace mikoto::renderer
