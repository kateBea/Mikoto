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

#include <cstring>

#include <EASTL/numeric_limits.h>
#include <EASTL/utility.h>
#include <ankerl/unordered_dense.h>
#include <meshoptimizer.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Assets/Importer.hh>

#include <Renderer/Core/MeshRenderData.hh>

namespace mikoto::renderer {
    static constexpr core::u64 kMeshTopologyHashSeed{ 1469598103934665603ull };
    static constexpr core::u64 kMeshTopologyHashPrime{ 1099511628211ull };

    MeshRenderData::MeshRenderData( const MeshRenderData& source )
        : mMeshlets{ source.mMeshlets },
          mOrderedMeshlets{ source.mOrderedMeshlets },
          mMeshletData{ source.mMeshletData },
          mIndices{ source.mIndices },
          mAttributes{ source.mAttributes },
          mOffsets{ source.mOffsets },
          mSortCenter{ source.mSortCenter },
          mBoundsExtent{ source.mBoundsExtent },
          mTopologyHash{ source.mTopologyHash },
          mVertexCount{ source.mVertexCount },
          mSkinned{ source.mSkinned } {
    }

    MeshRenderData::MeshRenderData( MeshRenderDataParts&& parts )
        : mMeshlets{ parts.mMeshlets },
          mOrderedMeshlets{ parts.mOrderedMeshlets },
          mMeshletData{ eastl::move( parts.mMeshletData ) },
          mIndices{ eastl::move( parts.mIndices ) },
          mShadowIndices{ eastl::move( parts.mShadowIndices ) },
          mShadowLods{ eastl::move( parts.mShadowLods ) },
          mAttributes{ eastl::move( parts.mAttributes ) },
          mOffsets{ parts.mOffsets },
          mSortCenter{ parts.mSortCenter },
          mBoundsExtent{ parts.mBoundsExtent },
          mTopologyHash{ parts.mTopologyHash },
          mVertexCount{ parts.mVertexCount },
          mSkinned{ parts.mSkinned } {
    }

    auto MeshRenderData::UpdatePositions( eastl::span<const core::float3> positions ) -> void {
        if ( positions.size() != mVertexCount || positions.empty() ) {
            MKT_THROW_RUNTIME_ERROR( "Deformed vertex count differs from the source mesh." );
        }

        // Accumulate triangle area normals before normalizing each render vertex.
        eastl::vector<core::float3> normals( positions.size(), core::float3{} );

        for ( core::usize i{}; i + 2 < mIndices.size(); i += 3 ) {
            const auto a{ mIndices[i] }, b{ mIndices[i + 1] }, c{ mIndices[i + 2] };
            const auto normal{ glm::cross( positions[b] - positions[a], positions[c] - positions[a] ) };
            normals[a] += normal;
            normals[b] += normal;
            normals[c] += normal;
        }

        // Publish positions, normals and bounds as one geometry revision.
        auto minimum{ positions.front() }, maximum{ minimum };

        for ( core::usize i{}; i < positions.size(); ++i ) {
            const auto normal{ glm::dot( normals[i], normals[i] ) > .00000001f ? glm::normalize( normals[i] ) : core::float3{ 0, 1, 0 } };
            std::memcpy( mAttributes.data() + mOffsets[static_cast<core::usize>( MeshStream::Position )] + i * sizeof( core::float3 ), &positions[i], sizeof( core::float3 ) );
            std::memcpy( mAttributes.data() + mOffsets[static_cast<core::usize>( MeshStream::Normal )] + i * sizeof( core::float3 ), &normal, sizeof( core::float3 ) );
            minimum = glm::min( minimum, positions[i] );
            maximum = glm::max( maximum, positions[i] );
        }

        mSortCenter = ( minimum + maximum ) * .5f;
        mBoundsExtent = ( maximum - minimum ) * .5f;
        UpdateMeshletBounds( positions );
        // Simplification errors describe the imported rest surface. Keep its
        // allocation intact, but stop selecting those levels after deformation.
        mShadowLods.clear();
        BumpRevision();
    }

    MeshRenderData::MeshRenderData( eastl::span<const asset::VertexDescription_Std430Alignment> vertices,
        eastl::span<const core::u32> indices, bool skinned )
        : mSkinned{ skinned } {
        MKT_BEGIN_PROFILER();

        if ( vertices.empty() || indices.empty() || vertices.size() > eastl::numeric_limits<core::u32>::max() ||
             indices.size() > eastl::numeric_limits<core::u32>::max() ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid indexed mesh upload dimensions." );
        }

        mVertexCount = static_cast<core::u32>( vertices.size() );
        mIndices.reserve( indices.size() );

        // Indices cannot change after construction. Fingerprint their ordering while
        // copying them so temporal consumers never scan large meshes every frame.
        // UpdatePositions changes geometry revisions without changing correspondence.
        mTopologyHash = kMeshTopologyHashSeed;

        for ( const core::u32 index: indices ) {
            if ( index >= vertices.size() ) {
                MKT_THROW_RUNTIME_ERROR( "Mesh index exceeds its vertex stream." );
            }

            mIndices.push_back( index );
            mTopologyHash = ( mTopologyHash ^ index ) * kMeshTopologyHashPrime;
        }

        // float3 streams deliberately use 12-byte elements. Shaders load three
        // scalars, avoiding std430's 16-byte array stride for float3 pointers.
        constexpr eastl::array<core::usize, kMeshStreamCount> strides{ 12, 12, 16, 8, 8, 16, 16, 16, 16 };
        const core::usize streamCount{ skinned ? kMeshStreamCount : static_cast<core::usize>( MeshStream::Joints0 ) };
        core::usize byteCount{};

        for ( core::usize stream{}; stream < streamCount; ++stream ) {
            byteCount = ( byteCount + 15 ) & ~core::usize{ 15 };
            mOffsets[stream] = byteCount;

            if ( vertices.size() > ( eastl::numeric_limits<core::usize>::max() - byteCount - 15 ) / strides[stream] ) {
                MKT_THROW_RUNTIME_ERROR( "Mesh attribute allocation is too large." );
            }

            byteCount += vertices.size() * strides[stream];
        }

        mAttributes.resize( ( byteCount + 15 ) & ~core::usize{ 15 } );
        core::float3 minimum{ vertices.front().mPosition };
        core::float3 maximum{ minimum };

        for ( core::usize index{}; index < vertices.size(); ++index ) {
            const auto& vertex{ vertices[index] };
            const eastl::array<const void*, kMeshStreamCount> sources{
                &vertex.mPosition, &vertex.mNormals, &vertex.mColors, &vertex.mUv0, &vertex.mUv1,
                &vertex.mJoints0, &vertex.mWeights0, &vertex.mJoints1, &vertex.mWeights1
            };

            for ( core::usize stream{}; stream < streamCount; ++stream ) {
                std::memcpy( mAttributes.data() + mOffsets[stream] + index * strides[stream], sources[stream], strides[stream] );
            }

            minimum = glm::min( minimum, vertex.mPosition );
            maximum = glm::max( maximum, vertex.mPosition );
        }

        BuildMeshlets( vertices );

        mSortCenter = minimum * 0.5f + maximum * 0.5f;
        mBoundsExtent = maximum * 0.5f - minimum * 0.5f;
        BuildShadowLods( vertices );
    }

    auto MeshRenderData::BuildShadowLods( eastl::span<const asset::VertexDescription_Std430Alignment> vertices ) -> void {
        constexpr core::usize kMinimumShadowIndices{ 512 * 3 };
        constexpr core::u32 kMaximumShadowLevels{ 7 };
        constexpr core::usize kMinimumLodIndices{ 12 * 3 };
        if ( mSkinned || mIndices.size() < kMinimumShadowIndices || mIndices.size() % 3 != 0 ) {
            return;
        }

        // Position-only welding removes UV/normal seams without changing the
        // rendered surface. These indices are never used for material coverage.
        // Import jobs build this once; instances and views share the upload.
        // https://github.com/zeux/meshoptimizer#shadow-indexing
        const auto *positions{ &vertices.front().mPosition.x };
        constexpr auto stride{ sizeof( asset::VertexDescription_Std430Alignment ) };
        eastl::vector<core::u32> original( mIndices.size() );
        meshopt_generateShadowIndexBuffer( original.data(), mIndices.data(), mIndices.size(),
            positions, vertices.size(), sizeof( core::float3 ), stride );
        meshopt_optimizeVertexCache( original.data(), original.data(), original.size(), vertices.size() );
        mShadowIndices = original;
        mShadowLods.push_back( ShadowLod{ .mIndexCount = core::as<core::u32>( original.size() ) } );

        const core::f32 errorLimit{ meshopt_simplifyScale( positions, vertices.size(), stride ) * .1f };
        eastl::vector<core::u32> simplified( original.size() );
        for ( core::u32 level{ 1 }; level < kMaximumShadowLevels; ++level ) {
            const auto target{ glm::max( core::usize{ mShadowLods.back().mIndexCount / 12 } * 3, kMinimumLodIndices ) };
            if ( target >= mShadowLods.back().mIndexCount ) {
                break;
            }
            core::f32 error{};
            // Each level measures error against the original surface, avoiding
            // accumulated chain error. Locked boundaries preserve shared seams.
            // https://github.com/zeux/meshoptimizer#simplification
            const auto count{ meshopt_simplify( simplified.data(), original.data(), original.size(),
                positions, vertices.size(), stride, target, errorLimit,
                meshopt_SimplifyLockBorder | meshopt_SimplifyErrorAbsolute, &error ) };
            if ( count >= mShadowLods.back().mIndexCount || count == 0 ) {
                break;
            }
            meshopt_optimizeVertexCache( simplified.data(), simplified.data(), count, vertices.size() );
            mShadowLods.push_back( ShadowLod{
                .mFirstIndex = core::as<core::u32>( mShadowIndices.size() ),
                .mIndexCount = core::as<core::u32>( count ),
                .mError = glm::max( error, mShadowLods.back().mError ),
            } );
            mShadowIndices.insert( mShadowIndices.end(), simplified.begin(), simplified.begin() + count );
        }
    }

    auto MeshRenderData::GetShadowIndices() const -> eastl::span<const core::u32> {
        return mShadowIndices;
    }

    auto MeshRenderData::GetShadowLods() const -> eastl::span<const ShadowLod> {
        return mShadowLods;
    }

    auto MeshRenderData::GetShadowLod( const core::float4x4 &localToClip, core::u32 resolution, core::f32 maximumError ) const -> core::u32 {
        if ( maximumError <= 0 || mShadowLods.size() < 2 ) {
            return 0;
        }
        const auto rows{ glm::transpose( localToClip ) };
        const auto center{ localToClip * core::float4{ mSortCenter, 1 } };
        const core::f32 minimumW{ center.w - glm::dot( glm::abs( core::float3{ rows[3] } ), mBoundsExtent ) };
        if ( minimumW <= 0 ) {
            return 0;
        }

        // Bound the perspective divide over the entire object, including shear
        // and nonuniform scale. Orthographic cascades reduce to texels per meter.
        // A position error also changes w, so include its denominator derivative.
        core::f32 projectedScale{};
        for ( core::u32 axis{}; axis < 2; ++axis ) {
            const core::float3 row{ rows[axis] };
            const core::f32 maximumNdc{ ( glm::abs( center[axis] ) + glm::dot( glm::abs( row ), mBoundsExtent ) ) / minimumW };
            projectedScale = glm::max( projectedScale,
                ( glm::length( row ) + maximumNdc * glm::length( core::float3{ rows[3] } ) ) / minimumW );
        }
        projectedScale *= core::as<core::f32>( resolution ) * .5f;
        core::u32 selected{};
        for ( core::u32 level{ 1 }; level < mShadowLods.size(); ++level ) {
            if ( mShadowLods[level].mError * projectedScale > maximumError ) {
                break;
            }
            selected = level;
        }
        return selected;
    }

    struct MeshletTriangleHash {
        MKT_NODISCARD auto operator()( const eastl::array<core::u32, 3> &indices ) const -> core::usize;
    };

    auto MeshletTriangleHash::operator()( const eastl::array<core::u32, 3> &indices ) const -> core::usize {
        core::u64 hash{ kMeshTopologyHashSeed };

        for ( const auto index: indices ) {
            hash = ( hash ^ index ) * kMeshTopologyHashPrime;
        }

        return static_cast<core::usize>( hash );
    }

    MKT_NODISCARD static auto GetMeshletTriangleKey( core::u32 first, core::u32 second, core::u32 third ) -> eastl::array<core::u32, 3> {
        const eastl::array<core::u32, 3> indices{ first, second, third };
        const eastl::array<core::u32, 3> rotatedOnce{ second, third, first };
        const eastl::array<core::u32, 3> rotatedTwice{ third, first, second };
        return eastl::min( indices, eastl::min( rotatedOnce, rotatedTwice ) );
    }

    template<typename Element>
    static auto AppendMeshletStream( eastl::vector<core::ubyte> &attributes, const eastl::vector<Element> &elements ) -> core::u64 {
        constexpr core::usize alignment{ 16 };
        const auto offset{ ( attributes.size() + alignment - 1 ) & ~( alignment - 1 ) };
        attributes.resize( offset + elements.size() * sizeof( Element ) );
        std::memcpy( attributes.data() + offset, elements.data(), elements.size() * sizeof( Element ) );
        return offset;
    }

    auto MeshRenderData::UpdateMeshletBounds( eastl::span<const core::float3> positions ) -> void {
        for ( const auto &streams: { mMeshlets, mOrderedMeshlets } ) {
            if ( streams.mCount == 0 ) {
                continue;
            }
            auto *descriptions{ reinterpret_cast<MeshletDescription *>( mMeshletData.data() + streams.mDescriptions ) };
            const auto *vertices{ reinterpret_cast<const core::u32 *>( mMeshletData.data() + streams.mVertices ) };
            // CPU-deformed meshes preserve topology but not bind-pose bounds. Refresh
            // these with the position revision, then upload them with the same revision.
            for ( core::u32 index{}; index < streams.mCount; ++index ) {
                auto &meshlet{ descriptions[index] };
                core::float3 minimum{ positions[vertices[meshlet.mVertexOffset]] };
                core::float3 maximum{ minimum };
                for ( core::u32 vertex{}; vertex < meshlet.mVertexCount; ++vertex ) {
                    const auto position{ positions[vertices[meshlet.mVertexOffset + vertex]] };
                    minimum = glm::min( minimum, position );
                    maximum = glm::max( maximum, position );
                }
                meshlet.mBoundsCenter = core::float4{ ( minimum + maximum ) * .5f, 1.0f };
                meshlet.mBoundsExtent = core::float4{ ( maximum - minimum ) * .5f, 1.0f };
            }
        }
    }

    auto MeshRenderData::BuildMeshlets( eastl::span<const asset::VertexDescription_Std430Alignment> vertices ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mIndices.size() % 3 != 0 ) {
            // Preserve the indexed/non-meshlet fallback for index streams which
            // were imported for another primitive topology.
            return;
        }

        // Foundation builds local vertex remaps and micro-indices once during import.
        // Keep that arrangement, without its virtual-geometry LOD/visibility-buffer policy.
        // https://github.com/lukasino1214/foundation/blob/master/src/shader_library/meshlet.slang
        // https://github.com/zeux/meshoptimizer#mesh-shading
        const auto capacity{ meshopt_buildMeshletsBound( mIndices.size(), kMeshletMaxVertices, kMeshletMaxTriangles ) };
        eastl::vector<meshopt_Meshlet> meshlets( capacity );
        eastl::vector<core::u32> vertexIndices( capacity * kMeshletMaxVertices );
        eastl::vector<unsigned char> localTriangles( capacity * kMeshletMaxTriangles * 3 );
        const auto count{ meshopt_buildMeshlets( meshlets.data(), vertexIndices.data(), localTriangles.data(),
            mIndices.data(), mIndices.size(), &vertices.front().mPosition.x, vertices.size(),
            sizeof( asset::VertexDescription_Std430Alignment ), kMeshletMaxVertices, kMeshletMaxTriangles, 0.0f ) };
        eastl::vector<MeshletDescription> descriptions{};
        eastl::vector<MeshletTriangle> packedTriangles{};
        eastl::vector<core::u32> triangleMeshletIds( mIndices.size() / 3 );
        constexpr core::u32 invalidTriangle{ ~core::u32{} };
        ankerl::unordered_dense::map<eastl::array<core::u32, 3>, core::u32, MeshletTriangleHash> sourceTriangles{};
        eastl::vector<core::u32> nextDuplicate( triangleMeshletIds.size(), invalidTriangle );
        sourceTriangles.reserve( triangleMeshletIds.size() );

        // Preserve the original indexed order. This map is import-only and lets
        // the indexed reference show the same meshlet colors, including duplicate faces.
        for ( core::u32 triangle{}; triangle < triangleMeshletIds.size(); ++triangle ) {
            const auto offset{ triangle * 3 };
            const auto key{ GetMeshletTriangleKey( mIndices[offset], mIndices[offset + 1], mIndices[offset + 2] ) };
            const auto [entry, inserted]{ sourceTriangles.try_emplace( key, invalidTriangle ) };
            nextDuplicate[triangle] = entry->second;
            entry->second = triangle;
        }

        descriptions.reserve( count );
        packedTriangles.reserve( triangleMeshletIds.size() );
        core::usize usedVertices{};

        for ( core::u32 index{}; index < count; ++index ) {
            const auto &meshlet{ meshlets[index] };
            core::float3 minimum{ vertices[vertexIndices[meshlet.vertex_offset]].mPosition };
            core::float3 maximum{ minimum };
            for ( core::u32 vertex{}; vertex < meshlet.vertex_count; ++vertex ) {
                const core::float3 position{ vertices[vertexIndices[meshlet.vertex_offset + vertex]].mPosition };
                minimum = glm::min( minimum, position );
                maximum = glm::max( maximum, position );
            }
            descriptions.push_back( MeshletDescription{
                .mVertexOffset = meshlet.vertex_offset,
                .mTriangleOffset = static_cast<core::u32>( packedTriangles.size() ),
                .mVertexCount = meshlet.vertex_count,
                .mTriangleCount = meshlet.triangle_count,
                .mBoundsCenter = core::float4{ ( minimum + maximum ) * .5f, 1.0f },
                .mBoundsExtent = core::float4{ ( maximum - minimum ) * .5f, 1.0f },
            } );
            usedVertices = eastl::max( usedVertices, core::usize{ meshlet.vertex_offset } + meshlet.vertex_count );

            for ( core::u32 triangle{}; triangle < meshlet.triangle_count; ++triangle ) {
                const auto offset{ meshlet.triangle_offset + triangle * 3 };
                const core::u32 first{ localTriangles[offset] };
                const core::u32 second{ localTriangles[offset + 1] };
                const core::u32 third{ localTriangles[offset + 2] };
                const auto base{ meshlet.vertex_offset };
                auto &originalTriangle{ sourceTriangles.at( GetMeshletTriangleKey( vertexIndices[base + first],
                    vertexIndices[base + second], vertexIndices[base + third] ) ) };
                // Three local 8-bit indices share one uint. Keep the original
                // primitive ID alongside it so both raster paths use identical
                // fragment work and retain triangle identity after clustering.
                packedTriangles.push_back( MeshletTriangle{
                    .mVertexIndices = first | ( second << 8 ) | ( third << 16 ),
                    .mOriginalTriangle = originalTriangle,
                } );
                triangleMeshletIds[originalTriangle] = index;
                originalTriangle = nextDuplicate[originalTriangle];
            }
        }

        vertexIndices.resize( usedVertices );
        mMeshlets.mDescriptions = AppendMeshletStream( mMeshletData, descriptions );
        mMeshlets.mVertices = AppendMeshletStream( mMeshletData, vertexIndices );
        mMeshlets.mTriangles = AppendMeshletStream( mMeshletData, packedTriangles );
        mMeshlets.mTriangleMeshletIds = AppendMeshletStream( mMeshletData, triangleMeshletIds );
        mMeshlets.mCount = static_cast<core::u32>( count );

        // Both layouts are immutable mesh data shared by every instance/view.
        // Scan builds consecutive triangle ranges without reordering primitives.
        // Unlike the former 21-triangle path, vertices shared by neighboring
        // triangles are transformed/skinned once per meshlet. Store only packed
        // local indices here: ordered rendering needs no original-ID sidecar.
        // https://github.com/zeux/meshoptimizer/blob/master/src/meshoptimizer.h (meshopt_buildMeshletsScan)
        vertexIndices.resize( capacity * kMeshletMaxVertices );
        const auto orderedCount{ meshopt_buildMeshletsScan( meshlets.data(), vertexIndices.data(), localTriangles.data(),
            mIndices.data(), mIndices.size(), vertices.size(), kMeshletMaxVertices, kMeshletMaxTriangles ) };
        descriptions.clear();
        eastl::vector<core::u32> orderedTriangles{};
        orderedTriangles.reserve( mIndices.size() / 3 );
        usedVertices = 0;
        for ( core::u32 index{}; index < orderedCount; ++index ) {
            const auto &meshlet{ meshlets[index] };
            core::float3 minimum{ vertices[vertexIndices[meshlet.vertex_offset]].mPosition };
            core::float3 maximum{ minimum };
            for ( core::u32 vertex{}; vertex < meshlet.vertex_count; ++vertex ) {
                const auto position{ vertices[vertexIndices[meshlet.vertex_offset + vertex]].mPosition };
                minimum = glm::min( minimum, position );
                maximum = glm::max( maximum, position );
            }
            descriptions.push_back( MeshletDescription{
                .mVertexOffset = meshlet.vertex_offset,
                .mTriangleOffset = static_cast<core::u32>( orderedTriangles.size() ),
                .mVertexCount = meshlet.vertex_count,
                .mTriangleCount = meshlet.triangle_count,
                .mBoundsCenter = core::float4{ ( minimum + maximum ) * .5f, 1.0f },
                .mBoundsExtent = core::float4{ ( maximum - minimum ) * .5f, 1.0f },
            } );
            usedVertices = eastl::max( usedVertices, core::usize{ meshlet.vertex_offset } + meshlet.vertex_count );
            for ( core::u32 triangle{}; triangle < meshlet.triangle_count; ++triangle ) {
                const auto offset{ meshlet.triangle_offset + triangle * 3 };
                orderedTriangles.push_back( core::u32{ localTriangles[offset] } |
                    ( core::u32{ localTriangles[offset + 1] } << 8 ) | ( core::u32{ localTriangles[offset + 2] } << 16 ) );
            }
        }
        vertexIndices.resize( usedVertices );
        mOrderedMeshlets.mDescriptions = AppendMeshletStream( mMeshletData, descriptions );
        mOrderedMeshlets.mVertices = AppendMeshletStream( mMeshletData, vertexIndices );
        mOrderedMeshlets.mTriangles = AppendMeshletStream( mMeshletData, orderedTriangles );
        mOrderedMeshlets.mCount = static_cast<core::u32>( orderedCount );
    }

    auto MeshRenderData::GetMeshletData() const -> eastl::span<const core::ubyte> {
        return { mMeshletData.data(), mMeshletData.size() };
    }

    auto MeshRenderData::GetOrderedMeshletStreams() const -> const MeshletStreams & {
        return mOrderedMeshlets;
    }

    auto MeshRenderData::GetMeshletStreams() const -> const MeshletStreams & {
        return mMeshlets;
    }

    auto MeshRenderData::GetAttributes() const -> eastl::span<const core::ubyte> {
        return { mAttributes.data(), mAttributes.size() };
    }

    auto MeshRenderData::GetIndices() const -> eastl::span<const core::u32> {
        return { mIndices.data(), mIndices.size() };
    }

    auto MeshRenderData::GetVertexCount() const -> core::u32 {
        return mVertexCount;
    }

    auto MeshRenderData::GetTopologyHash() const -> core::u64 {
        return mTopologyHash;
    }

    auto MeshRenderData::GetOffsets() const -> const eastl::array<core::u64, kMeshStreamCount>& {
        return mOffsets;
    }

    auto MeshRenderData::GetSortCenter() const -> core::float3 {
        return mSortCenter;
    }

    auto MeshRenderData::GetBoundsExtent() const -> core::float3 {
        return mBoundsExtent;
    }

    auto MeshRenderData::IsSkinned() const -> bool {
        return mSkinned;
    }
}// namespace mikoto::renderer
