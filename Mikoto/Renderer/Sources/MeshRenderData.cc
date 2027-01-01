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
#include <EASTL/sort.h>
#include <EASTL/utility.h>
#include <ankerl/unordered_dense.h>
#include <meshoptimizer.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Assets/Importer.hh>

#include <Renderer/Core/GeometryTypes.hh>
#include <Renderer/Core/MeshRenderData.hh>

namespace mikoto::renderer {
    static constexpr core::u64 kMeshTopologyHashSeed{ 1469598103934665603ull };
    static constexpr core::u64 kMeshTopologyHashPrime{ 1099511628211ull };

    static constexpr core::usize kTriangleCorners{ 3 };
    static constexpr core::usize kMinimumLodTriangles{ 500 };
    static_assert( kMeshMaxLods == 1u << ( 32 - kGeometryDrawLodShift ) );

    // Where a vertex holds each stream.
    static constexpr eastl::array<core::usize, kMeshStreamCount> kMeshStreamFields{
        offsetof( asset::VertexDescription_Std430Alignment, mPosition ),
        offsetof( asset::VertexDescription_Std430Alignment, mNormals ),
        offsetof( asset::VertexDescription_Std430Alignment, mColors ),
        offsetof( asset::VertexDescription_Std430Alignment, mUv0 ),
        offsetof( asset::VertexDescription_Std430Alignment, mUv1 ),
        offsetof( asset::VertexDescription_Std430Alignment, mJoints0 ),
        offsetof( asset::VertexDescription_Std430Alignment, mWeights0 ),
        offsetof( asset::VertexDescription_Std430Alignment, mJoints1 ),
        offsetof( asset::VertexDescription_Std430Alignment, mWeights1 ),
    };

    MKT_NODISCARD static auto GetStreamCount( const bool skinned ) -> core::usize {
        return skinned ? kMeshStreamCount : static_cast<core::usize>( MeshStream::Joints0 );
    }

    MeshRenderData::MeshRenderData( const MeshRenderData& source )
        : mMeshlets{ source.mMeshlets },
          mMeshletData{ source.mMeshletData },
          mIndices{ source.mIndices },
          mAttributes{ source.mAttributes },
          mOffsets{ source.mOffsets },
          mSortCenter{ source.mSortCenter },
          mBoundsExtent{ source.mBoundsExtent },
          mTopologyHash{ source.mTopologyHash },
          mVertexCount{ source.mVertexCount },
          mStoredVertexCount{ source.mStoredVertexCount },
          mSkinned{ source.mSkinned } {
    }

    MeshRenderData::MeshRenderData( MeshRenderDataParts&& parts )
        : mMeshlets{ parts.mMeshlets },
          mMeshletData{ eastl::move( parts.mMeshletData ) },
          mIndices{ eastl::move( parts.mIndices ) },
          mLodIndices{ eastl::move( parts.mLodIndices ) },
          mLods{ eastl::move( parts.mLods ) },
          mAttributes{ eastl::move( parts.mAttributes ) },
          mOffsets{ parts.mOffsets },
          mSortCenter{ parts.mSortCenter },
          mBoundsExtent{ parts.mBoundsExtent },
          mTopologyHash{ parts.mTopologyHash },
          mVertexCount{ parts.mVertexCount },
          mStoredVertexCount{ parts.mStoredVertexCount },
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
        // The errors of the levels of detail describe the imported rest surface. Keep its
        // allocation intact, but stop selecting those levels after deformation.
        mLods.clear();
        mVirtualMesh = {};
        BumpRevision();
    }

    auto MeshRenderData::ShowMorphTargets( const MeshRenderData &source, const eastl::span<const core::f32> weights ) -> void {
        MKT_BEGIN_PROFILER();

        const auto *targets{ source.GetMorphTargets() };

        if ( targets == nullptr || source.mStoredVertexCount != mStoredVertexCount || source.mAttributes.size() != mAttributes.size() ) {
            return;
        }

        const auto read{ [&source]( const MeshStream stream ) {
            eastl::vector<core::float3> values( source.mStoredVertexCount );
            std::memcpy( values.data(), source.mAttributes.data() + source.mOffsets[static_cast<core::usize>( stream )], values.size() * sizeof( core::float3 ) );
            return values;
        } };
        const auto write{ [this]( const MeshStream stream, const eastl::vector<core::float3> &values ) {
            std::memcpy( mAttributes.data() + mOffsets[static_cast<core::usize>( stream )], values.data(), values.size() * sizeof( core::float3 ) );
        } };

        auto positions{ read( MeshStream::Position ) };
        auto normals{ read( MeshStream::Normal ) };
        targets->Apply( weights, { positions.data(), mVertexCount }, { normals.data(), mVertexCount } );
        write( MeshStream::Position, positions );
        write( MeshStream::Normal, normals );

        auto low{ positions.front() };
        auto high{ low };

        for ( const auto &position: positions ) {
            low = glm::min( low, position );
            high = glm::max( high, position );
        }

        mSortCenter = ( low + high ) * 0.5f;
        mBoundsExtent = ( high - low ) * 0.5f;
        BumpRevision();
    }

    MeshRenderData::MeshRenderData( eastl::span<const asset::VertexDescription_Std430Alignment> vertices,
        eastl::span<const core::u32> indices, bool skinned, MeshKind kind, eastl::span<const MeshLevelSource> levels, eastl::span<const MorphTarget> morphs )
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

        core::float3 minimum{ vertices.front().mPosition };
        core::float3 maximum{ minimum };

        for ( const auto &vertex: vertices ) {
            minimum = glm::min( minimum, vertex.mPosition );
            maximum = glm::max( maximum, vertex.mPosition );
        }

        mSortCenter = minimum * 0.5f + maximum * 0.5f;
        mBoundsExtent = maximum * 0.5f - minimum * 0.5f;

        if ( !morphs.empty() ) {
            mMorphTargets = eastl::make_shared<const MorphTargets>( morphs, mVertexCount );
        }

        // Vertices that only a coarser level draws are appended behind the mesh's own.
        eastl::vector<asset::VertexDescription_Std430Alignment> stored( vertices.begin(), vertices.end() );

        if ( mIndices.size() % kTriangleCorners == 0 ) {
            // Levels of a file may be bound to other joints than the mesh. Those made here share its vertices, so
            // they move as it does.
            const bool isSolid{ kind != MeshKind::eCards || mMorphTargets };

            if ( !levels.empty() && !mSkinned && !mMorphTargets ) {
                AppendLevels( stored, levels );
            }
            else if ( mIndices.size() >= kMinimumLodTriangles * kTriangleCorners && ( isSolid || !BuildCardLods( stored ) ) ) {
                BuildSolidLods( vertices );
            }
        }

        PackAttributes( stored );
        BuildMeshlets( stored );
    }

    // One stream per attribute, each at a multiple of 16 bytes.
    auto MeshRenderData::PackAttributes( eastl::span<const asset::VertexDescription_Std430Alignment> vertices ) -> void {
        mStoredVertexCount = core::as<core::u32>( vertices.size() );

        const core::usize streamCount{ GetStreamCount( mSkinned ) };
        core::usize byteCount{};

        for ( core::usize stream{}; stream < streamCount; ++stream ) {
            byteCount = ( byteCount + 15 ) & ~core::usize{ 15 };
            mOffsets[stream] = byteCount;

            if ( vertices.size() > ( eastl::numeric_limits<core::usize>::max() - byteCount - 15 ) / kMeshStreamStrides[stream] ) {
                MKT_THROW_RUNTIME_ERROR( "Mesh attribute allocation is too large." );
            }

            byteCount += vertices.size() * kMeshStreamStrides[stream];
        }

        mAttributes.resize( ( byteCount + 15 ) & ~core::usize{ 15 } );

        for ( core::usize index{}; index < vertices.size(); ++index ) {
            const auto& vertex{ vertices[index] };
            const auto* source{ reinterpret_cast<const core::ubyte*>( &vertex ) };

            for ( core::usize stream{}; stream < streamCount; ++stream ) {
                std::memcpy( mAttributes.data() + mOffsets[stream] + index * kMeshStreamStrides[stream], source + kMeshStreamFields[stream], kMeshStreamStrides[stream] );
            }
        }
    }

    // Level 0 for passes that read positions only: vertices that differ in normal or texture
    // alone become one, which leaves less to transform. Morph targets may part them: closed lips touch.
    // https://github.com/zeux/meshoptimizer#shadow-indexing
    auto MeshRenderData::BuildFullLevel( eastl::span<const asset::VertexDescription_Std430Alignment> vertices ) -> void {
        mLodIndices = mIndices;

        if ( !mMorphTargets ) {
            meshopt_generateShadowIndexBuffer( mLodIndices.data(), mIndices.data(), mIndices.size(), &vertices.front().mPosition.x, vertices.size(),
                sizeof( core::float3 ), sizeof( asset::VertexDescription_Std430Alignment ) );
        }

        meshopt_optimizeVertexCache( mLodIndices.data(), mLodIndices.data(), mLodIndices.size(), vertices.size() );
        mLods.push_back( MeshLod{ .mIndexCount = core::as<core::u32>( mLodIndices.size() ) } );
    }

    auto MeshRenderData::AppendLevel( eastl::span<const core::u32> indices, core::f32 error ) -> void {
        mLods.push_back( MeshLod{
            .mFirstIndex = core::as<core::u32>( mLodIndices.size() ),
            .mIndexCount = core::as<core::u32>( indices.size() ),
            .mError = glm::max( error, mLods.back().mError ),
        } );
        mLodIndices.insert( mLodIndices.end(), indices.begin(), indices.end() );
    }

    // How far the full mesh's vertices are from a level's nearest, on average and sampled: what an artist
    // changed isn't known, only how far it went.
    static auto GetLevelError( eastl::span<const asset::VertexDescription_Std430Alignment> full, eastl::span<const asset::VertexDescription_Std430Alignment> level ) -> core::f32 {
        static constexpr core::usize kSamples{ 256 };
        const auto levelStep{ glm::max<core::usize>( level.size() / kSamples, 1 ) };
        core::f64 sum{};
        core::usize count{};

        for ( core::usize index{}; index < full.size(); index += glm::max<core::usize>( full.size() / kSamples, 1 ) ) {
            core::f32 nearest{ eastl::numeric_limits<core::f32>::max() };

            for ( core::usize other{}; other < level.size(); other += levelStep ) {
                const auto offset{ full[index].mPosition - level[other].mPosition };
                nearest = glm::min( nearest, glm::dot( offset, offset ) );
            }

            sum += nearest;
            ++count;
        }

        return count > 0 ? core::as<core::f32>( glm::sqrt( sum / core::as<core::f64>( count ) ) ) : 0.0f;
    }

    auto MeshRenderData::AppendLevels( eastl::vector<asset::VertexDescription_Std430Alignment> &vertices, eastl::span<const MeshLevelSource> levels ) -> void {
        const eastl::vector<asset::VertexDescription_Std430Alignment> full( vertices );
        BuildFullLevel( full );
        eastl::vector<core::u32> indices{};

        for ( const auto &level: levels ) {
            if ( mLods.size() == kMeshMaxLods ) {
                break;
            }

            if ( level.mVertices.empty() || level.mIndices.empty() || level.mIndices.size() % kTriangleCorners != 0 ) {
                continue;
            }

            const auto first{ core::as<core::u32>( vertices.size() ) };
            indices.clear();

            for ( const auto index: level.mIndices ) {
                if ( index >= level.mVertices.size() ) {
                    MKT_THROW_RUNTIME_ERROR( "A level of detail's index exceeds its vertices." );
                }

                indices.push_back( first + index );
            }

            vertices.insert( vertices.end(), level.mVertices.begin(), level.mVertices.end() );
            AppendLevel( indices, GetLevelError( full, level.mVertices ) );
        }
    }

    // Triangles that share corners belong to one piece.
    struct MeshPieces {
        eastl::vector<core::u32> mPieceOfTriangle{};
        core::u32 mCount{};
    };

    static auto FindPieces( eastl::span<const asset::VertexDescription_Std430Alignment> vertices, eastl::span<const core::u32> indices ) -> MeshPieces {
        eastl::vector<core::u32> parents( vertices.size() );

        // Corners at one place are one corner, whatever their normals and texture coordinates.
        eastl::vector<core::u32> welded( indices.size() );
        meshopt_generateShadowIndexBuffer( welded.data(), indices.data(), indices.size(), &vertices.front().mPosition.x, vertices.size(),
            sizeof( core::float3 ), sizeof( asset::VertexDescription_Std430Alignment ) );

        for ( core::u32 vertex{}; vertex < parents.size(); ++vertex ) {
            parents[vertex] = vertex;
        }

        const auto find{ [&]( core::u32 vertex ) {
            while ( parents[vertex] != vertex ) {
                parents[vertex] = parents[parents[vertex]];
                vertex = parents[vertex];
            }

            return vertex;
        } };

        for ( core::usize triangle{}; triangle < welded.size(); triangle += kTriangleCorners ) {
            const auto root{ find( welded[triangle] ) };
            parents[find( welded[triangle + 1] )] = root;
            parents[find( welded[triangle + 2] )] = root;
        }

        MeshPieces pieces{ .mPieceOfTriangle = eastl::vector<core::u32>( welded.size() / kTriangleCorners ) };
        ankerl::unordered_dense::map<core::u32, core::u32> numbers{};

        for ( core::usize triangle{}; triangle < pieces.mPieceOfTriangle.size(); ++triangle ) {
            const auto [entry, added]{ numbers.try_emplace( find( welded[triangle * kTriangleCorners] ), pieces.mCount ) };
            pieces.mCount += added ? 1 : 0;
            pieces.mPieceOfTriangle[triangle] = entry->second;
        }

        return pieces;
    }

    // Leaves are loose cards with nothing between them to collapse: a simplifier bends them. Instead some
    // are left out at random and the others grow, so that together they cover as much as before:
    //
    //   s = sqrt( A / A_kept )
    //
    // R. Cook, J. Halstead, M. Planck, D. Ryu, "Stochastic Simplification of Aggregate Detail", 2007.
    // https://dl.acm.org/doi/10.1145/1275808.1276476
    auto MeshRenderData::BuildCardLods( eastl::vector<asset::VertexDescription_Std430Alignment> &vertices ) -> bool {
        static constexpr core::u32 kFewestPieces{ 32 };
        static constexpr core::usize kLargestPiece{ 64 };// triangles, on average
        static constexpr core::f32 kLargestGrowth{ 4.0f };
        static constexpr core::u32 kShuffle{ 2654435769u };// 2^32 over the golden ratio

        struct Piece {
            core::float3 mCenter{};
            core::f32 mArea{};
            core::f32 mSize{};
            core::u32 mOrder{};
        };

        const eastl::vector<asset::VertexDescription_Std430Alignment> full( vertices );
        const auto pieces{ FindPieces( full, mIndices ) };
        const auto triangles{ mIndices.size() / kTriangleCorners };

        if ( pieces.mCount < kFewestPieces || triangles / pieces.mCount > kLargestPiece ) {
            return false;
        }

        eastl::vector<Piece> cards( pieces.mCount );
        core::f64 totalArea{};

        for ( core::usize triangle{}; triangle < triangles; ++triangle ) {
            const auto &a{ full[mIndices[triangle * kTriangleCorners]].mPosition };
            const auto &b{ full[mIndices[triangle * kTriangleCorners + 1]].mPosition };
            const auto &c{ full[mIndices[triangle * kTriangleCorners + 2]].mPosition };
            const auto area{ glm::length( glm::cross( b - a, c - a ) ) * 0.5f };

            auto &card{ cards[pieces.mPieceOfTriangle[triangle]] };
            card.mCenter += ( a + b + c ) * ( area / 3.0f );
            card.mArea += area;
            totalArea += area;
        }

        for ( core::u32 index{}; index < cards.size(); ++index ) {
            auto &card{ cards[index] };
            card.mCenter = card.mArea > 0.0f ? card.mCenter / card.mArea : card.mCenter;
            card.mSize = glm::sqrt( card.mArea );
            card.mOrder = index * kShuffle;
        }

        // The same card goes first at every level, so a level only ever loses cards to the next.
        eastl::vector<core::u32> order( cards.size() );

        for ( core::u32 index{}; index < order.size(); ++index ) {
            order[index] = index;
        }

        eastl::sort( order.begin(), order.end(), [&]( core::u32 left, core::u32 right ) {
            return cards[left].mOrder < cards[right].mOrder;
        } );

        BuildFullLevel( full );

        const auto meanSize{ core::as<core::f32>( glm::sqrt( totalArea / core::as<core::f64>( cards.size() ) ) ) };
        eastl::vector<core::f32> growth( cards.size() );
        eastl::vector<core::u32> indices{};
        eastl::vector<core::u32> moved( full.size() );
        auto kept{ order.size() / 2 };

        while ( mLods.size() < kMeshMaxLods && kept > 0 ) {
            core::f64 keptArea{};
            eastl::fill( growth.begin(), growth.end(), 0.0f );

            for ( core::usize index{}; index < kept; ++index ) {
                keptArea += cards[order[index]].mArea;
            }

            const auto scale{ keptArea > 0.0 ? core::as<core::f32>( glm::sqrt( totalArea / keptArea ) ) : kLargestGrowth + 1.0f };

            if ( scale > kLargestGrowth ) {
                break;
            }

            for ( core::usize index{}; index < kept; ++index ) {
                growth[order[index]] = scale;
            }

            constexpr core::u32 notMoved{ ~core::u32{} };
            eastl::fill( moved.begin(), moved.end(), notMoved );
            indices.clear();

            for ( core::usize triangle{}; triangle < triangles; ++triangle ) {
                const auto piece{ pieces.mPieceOfTriangle[triangle] };

                if ( growth[piece] == 0.0f ) {
                    continue;
                }

                for ( core::usize corner{}; corner < kTriangleCorners; ++corner ) {
                    const auto source{ mIndices[triangle * kTriangleCorners + corner] };

                    if ( moved[source] == notMoved ) {
                        moved[source] = core::as<core::u32>( vertices.size() );
                        auto vertex{ full[source] };
                        vertex.mPosition = cards[piece].mCenter + ( vertex.mPosition - cards[piece].mCenter ) * scale;
                        vertices.push_back( vertex );
                    }

                    indices.push_back( moved[source] );
                }
            }

            // A grown card's edge moves by half of what its side gains; the gaps left are as large.
            AppendLevel( indices, meanSize * ( scale - 1.0f ) );
            kept /= 2;
        }

        return mLods.size() > 1;
    }

    // Meters one unit of texture coordinates covers on the surface; zero without a texture layout.
    static auto GetMetersPerUv( eastl::span<const asset::VertexDescription_Std430Alignment> vertices, eastl::span<const core::u32> indices ) -> core::f32 {
        core::f64 surface{};
        core::f64 layout{};

        for ( core::usize i{}; i + 2 < indices.size(); i += 3 ) {
            const auto &a{ vertices[indices[i]] };
            const auto &b{ vertices[indices[i + 1]] };
            const auto &c{ vertices[indices[i + 2]] };

            surface += glm::length( glm::cross( core::float3{ b.mPosition } - core::float3{ a.mPosition }, core::float3{ c.mPosition } - core::float3{ a.mPosition } ) );

            const core::float2 u{ b.mUv0 - a.mUv0 };
            const core::float2 v{ c.mUv0 - a.mUv0 };
            layout += glm::abs( u.x * v.y - u.y * v.x );
        }

        return layout > 0.0 ? core::as<core::f32>( glm::sqrt( surface / layout ) ) : 0.0f;
    }

    // Simplifies the mesh to about half the triangles per level. The simplifier weighs positions,
    // normals and texture coordinates in one error. The texture's share is how far it slides over
    // the surface, so one number bounds everything a viewer sees move:
    //
    //   e^2 = |dp|^2 + ( L w_n |dn| )^2 + ( M |duv| )^2      L = mesh size, M = meters per UV unit
    //
    // https://github.com/zeux/meshoptimizer#attribute-aware-simplification
    auto MeshRenderData::BuildSolidLods( eastl::span<const asset::VertexDescription_Std430Alignment> vertices ) -> void {
        static constexpr core::usize kMinimumLodIndices{ 12 * 3 };
        static constexpr core::f32 kLargestError{ .1f };// of the mesh's size
        static constexpr core::f32 kLargestKeptShare{ .9f };// of the previous level's triangles
        static constexpr core::f32 kNormalWeight{ .05f };
        static constexpr core::usize kAttributeCount{ 5 };// normal, texture coordinates

        const auto *positions{ &vertices.front().mPosition.x };
        constexpr auto stride{ sizeof( asset::VertexDescription_Std430Alignment ) };

        mLodIndices.clear();
        mLods.clear();
        BuildFullLevel( vertices );

        eastl::vector<eastl::array<core::f32, kAttributeCount>> attributes( vertices.size() );

        for ( core::usize index{}; index < vertices.size(); ++index ) {
            const auto &vertex{ vertices[index] };
            attributes[index] = { vertex.mNormals.x, vertex.mNormals.y, vertex.mNormals.z, vertex.mUv0.x, vertex.mUv0.y };
        }

        const core::f32 size{ meshopt_simplifyScale( positions, vertices.size(), stride ) };
        const core::f32 uvWeight{ size > 0.0f ? GetMetersPerUv( vertices, mIndices ) / size : 0.0f };
        const eastl::array<core::f32, kAttributeCount> weights{ kNormalWeight, kNormalWeight, kNormalWeight, uvWeight, uvWeight };

        // Open edges stay: another part of the model, with another material, may continue there.
        constexpr core::u32 options{ meshopt_SimplifyLockBorder | meshopt_SimplifyErrorAbsolute | meshopt_SimplifyPermissive | meshopt_SimplifyPrune };
        eastl::vector<core::u32> simplified( mIndices.size() );

        while ( mLods.size() < kMeshMaxLods ) {
            const auto previous{ mLods.back() };
            const auto target{ glm::max( core::usize{ previous.mIndexCount / 6 } * 3, kMinimumLodIndices ) };

            if ( target >= previous.mIndexCount ) {
                break;
            }

            // Every level starts from the full mesh, so its error is the distance to that one.
            core::f32 error{};
            const auto count{ meshopt_simplifyWithAttributes( simplified.data(), mIndices.data(), mIndices.size(), positions, vertices.size(), stride,
                attributes.front().data(), sizeof( attributes.front() ), weights.data(), weights.size(), nullptr, target, size * kLargestError, options, &error ) };

            // A level that saves next to nothing isn't worth its memory, and coarser ones won't do better.
            if ( count == 0 || core::as<core::f32>( count ) > core::as<core::f32>( previous.mIndexCount ) * kLargestKeptShare ) {
                break;
            }

            meshopt_optimizeVertexCache( simplified.data(), simplified.data(), count, vertices.size() );
            AppendLevel( { simplified.data(), count }, error );
        }
    }

    auto MeshRenderData::SetLodSettings( const MeshLodSettings &settings ) -> void {
        if ( mLods.empty() ) {
            return;
        }

        if ( settings.mMode == MeshLodMode::eNone ) {
            mLods.resize( 1 );
            return;
        }

        for ( core::usize level{ 1 }; level < mLods.size(); ++level ) {
            if ( settings.mMode == MeshLodMode::eCustom ) {
                mLods[level].mScreenHeight = settings.mScreenHeights[level];
            }
            else {
                mLods[level].mError *= settings.mQuality;
            }
        }
    }

    auto MeshRenderData::SetVirtualMesh( core::Ref<VirtualMesh> mesh ) -> void {
        mVirtualMesh = eastl::move( mesh );
    }

    auto MeshRenderData::SetMorphTargets( eastl::shared_ptr<const MorphTargets> targets ) -> void {
        mMorphTargets = eastl::move( targets );
    }

    auto MeshRenderData::GetMorphTargets() const -> const MorphTargets * {
        return mMorphTargets.get();
    }

    auto MeshRenderData::EncloseBounds( const core::float3 &low, const core::float3 &high ) -> void {
        const auto least{ glm::min( mSortCenter - mBoundsExtent, low ) };
        const auto most{ glm::max( mSortCenter + mBoundsExtent, high ) };
        mSortCenter = least * 0.5f + most * 0.5f;
        mBoundsExtent = most * 0.5f - least * 0.5f;
    }

    auto MeshRenderData::GetVirtualMesh() const -> const core::Ref<VirtualMesh> & {
        return mVirtualMesh;
    }

    auto MeshRenderData::IsStandIn() const -> bool {
        // Cleaning up a full mesh drops a few triangles; a stand-in has a fraction of them.
        constexpr core::usize kLeastRatio{ 2 };
        return mVirtualMesh && !mVirtualMesh->HasParts() &&
               core::usize{ mVirtualMesh->GetDescription().mTriangleCount } >= kLeastRatio * ( mIndices.size() / kTriangleCorners );
    }

    auto MeshRenderData::CreateFromLevel( const core::usize level ) const -> core::RefConst<MeshRenderData> {
        MKT_BEGIN_PROFILER();
        MKT_ASSERT( level > 0 && level < mLods.size() && !mSkinned, "Only a coarser level of an unskinned mesh can stand alone." );

        static constexpr core::u32 kUnused{ ~core::u32{} };
        MeshRenderDataParts parts{
            .mSortCenter = mSortCenter,
            .mBoundsExtent = mBoundsExtent,
            .mTopologyHash = kMeshTopologyHashSeed,
        };

        // The level's own vertices come first, then what only coarser ones draw.
        eastl::vector<core::u32> places( mStoredVertexCount, kUnused );
        eastl::vector<core::u32> kept{};

        for ( auto index{ level }; index < mLods.size(); ++index ) {
            auto lod{ mLods[index] };
            const eastl::span<const core::u32> indices{ mLodIndices.data() + lod.mFirstIndex, lod.mIndexCount };
            lod.mFirstIndex = core::as<core::u32>( parts.mLodIndices.size() );
            lod.mFirstMeshlet = 0;
            lod.mMeshletCount = 0;
            parts.mLods.push_back( lod );

            for ( const auto vertex: indices ) {
                if ( places[vertex] == kUnused ) {
                    places[vertex] = core::as<core::u32>( kept.size() );
                    kept.push_back( vertex );
                }

                parts.mLodIndices.push_back( places[vertex] );
            }

            if ( index == level ) {
                parts.mIndices = parts.mLodIndices;
                parts.mVertexCount = core::as<core::u32>( kept.size() );
            }
        }

        for ( const auto index: parts.mIndices ) {
            parts.mTopologyHash = ( parts.mTopologyHash ^ index ) * kMeshTopologyHashPrime;
        }

        eastl::vector<asset::VertexDescription_Std430Alignment> vertices( kept.size() );

        for ( core::usize index{}; index < kept.size(); ++index ) {
            ReadVertex( kept[index], vertices[index] );
        }

        auto mesh{ core::Ref<MeshRenderData>::New( eastl::move( parts ) ) };
        mesh->PackAttributes( vertices );
        mesh->BuildMeshlets( vertices );
        mesh->mVirtualMesh = mVirtualMesh;
        return mesh;
    }

    auto MeshRenderData::GetLodIndices() const -> eastl::span<const core::u32> {
        return mLodIndices;
    }

    auto MeshRenderData::GetLods() const -> eastl::span<const MeshLod> {
        return mLods;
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
        if ( mMeshlets.mCount == 0 ) {
            return;
        }

        auto *descriptions{ reinterpret_cast<MeshletDescription *>( mMeshletData.data() + mMeshlets.mDescriptions ) };
        const auto *vertices{ reinterpret_cast<const core::u32 *>( mMeshletData.data() + mMeshlets.mVertices ) };

        // CPU-deformed meshes preserve topology but not bind-pose bounds. Refresh
        // these with the position revision, then upload them with the same revision.
        for ( core::u32 index{}; index < mMeshlets.mCount; ++index ) {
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

    // Meshlets while they are built: the full mesh's, then those of each level of detail.
    struct MeshletBuild {
        eastl::vector<MeshletDescription> mDescriptions{};
        eastl::vector<core::u32> mVertices{};
        eastl::vector<MeshletTriangle> mTriangles{};
        eastl::vector<core::u32> mTriangleMeshletIds{};
    };

    // Cuts one index range into meshlets. Local vertex remaps and micro-indices are built once
    // during import. Each triangle keeps its number in the mesh, so both raster paths name the
    // same triangle after clustering.
    // https://github.com/lukasino1214/foundation/blob/master/src/shader_library/meshlet.slang
    // https://github.com/zeux/meshoptimizer#mesh-shading
    static auto AppendMeshlets( MeshletBuild &build, eastl::span<const asset::VertexDescription_Std430Alignment> vertices, eastl::span<const core::u32> indices, core::u32 firstTriangle )
        -> core::u32 {
        const auto capacity{ meshopt_buildMeshletsBound( indices.size(), kMeshletMaxVertices, kMeshletMaxTriangles ) };
        eastl::vector<meshopt_Meshlet> meshlets( capacity );
        eastl::vector<core::u32> vertexIndices( capacity * kMeshletMaxVertices );
        eastl::vector<unsigned char> localTriangles( capacity * kMeshletMaxTriangles * 3 );
        const auto count{ meshopt_buildMeshlets( meshlets.data(), vertexIndices.data(), localTriangles.data(),
            indices.data(), indices.size(), &vertices.front().mPosition.x, vertices.size(),
            sizeof( asset::VertexDescription_Std430Alignment ), kMeshletMaxVertices, kMeshletMaxTriangles, 0.0f ) };

        // Finds each clustered triangle in the index range again, duplicate faces included.
        constexpr core::u32 invalidTriangle{ ~core::u32{} };
        const auto triangleCount{ core::as<core::u32>( indices.size() / 3 ) };
        ankerl::unordered_dense::map<eastl::array<core::u32, 3>, core::u32, MeshletTriangleHash> sourceTriangles{};
        eastl::vector<core::u32> nextDuplicate( triangleCount, invalidTriangle );
        sourceTriangles.reserve( triangleCount );

        for ( core::u32 triangle{}; triangle < triangleCount; ++triangle ) {
            const auto offset{ triangle * 3 };
            const auto key{ GetMeshletTriangleKey( indices[offset], indices[offset + 1], indices[offset + 2] ) };
            const auto [entry, inserted]{ sourceTriangles.try_emplace( key, invalidTriangle ) };
            nextDuplicate[triangle] = entry->second;
            entry->second = triangle;
        }

        const auto firstMeshlet{ core::as<core::u32>( build.mDescriptions.size() ) };
        const auto firstVertex{ core::as<core::u32>( build.mVertices.size() ) };
        build.mTriangleMeshletIds.resize( eastl::max( build.mTriangleMeshletIds.size(), core::usize{ firstTriangle } + triangleCount ) );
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

            build.mDescriptions.push_back( MeshletDescription{
                .mVertexOffset = firstVertex + meshlet.vertex_offset,
                .mTriangleOffset = core::as<core::u32>( build.mTriangles.size() ),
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
                auto &source{ sourceTriangles.at( GetMeshletTriangleKey( vertexIndices[base + first], vertexIndices[base + second], vertexIndices[base + third] ) ) };

                // Three local 8-bit indices share one uint.
                build.mTriangles.push_back( MeshletTriangle{
                    .mVertexIndices = first | ( second << 8 ) | ( third << 16 ),
                    .mOriginalTriangle = firstTriangle + source,
                } );
                build.mTriangleMeshletIds[firstTriangle + source] = firstMeshlet + index;
                source = nextDuplicate[source];
            }
        }

        build.mVertices.insert( build.mVertices.end(), vertexIndices.begin(), vertexIndices.begin() + usedVertices );
        return core::as<core::u32>( count );
    }

    auto MeshRenderData::BuildMeshlets( eastl::span<const asset::VertexDescription_Std430Alignment> vertices ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mIndices.size() % 3 != 0 ) {
            // Preserve the indexed/non-meshlet fallback for index streams which
            // were imported for another primitive topology.
            return;
        }

        MeshletBuild build{};
        mMeshlets.mCount = AppendMeshlets( build, vertices, mIndices, 0 );

        // Level 0 is the full mesh, whose meshlets are there already.
        for ( core::usize level{}; level < mLods.size(); ++level ) {
            auto &lod{ mLods[level] };

            if ( level == 0 ) {
                lod.mMeshletCount = mMeshlets.mCount;
                continue;
            }

            const eastl::span<const core::u32> indices{ mLodIndices.data() + lod.mFirstIndex, lod.mIndexCount };
            const auto firstTriangle{ core::as<core::u32>( ( mIndices.size() + lod.mFirstIndex ) / 3 ) };
            lod.mFirstMeshlet = core::as<core::u32>( build.mDescriptions.size() );
            lod.mMeshletCount = AppendMeshlets( build, vertices, indices, firstTriangle );
        }

        mMeshlets.mDescriptions = AppendMeshletStream( mMeshletData, build.mDescriptions );
        mMeshlets.mVertices = AppendMeshletStream( mMeshletData, build.mVertices );
        mMeshlets.mTriangles = AppendMeshletStream( mMeshletData, build.mTriangles );
        mMeshlets.mTriangleMeshletIds = AppendMeshletStream( mMeshletData, build.mTriangleMeshletIds );
    }

    auto MeshRenderData::GetMeshletData() const -> eastl::span<const core::ubyte> {
        return { mMeshletData.data(), mMeshletData.size() };
    }

    auto MeshRenderData::GetMeshletStreams() const -> const MeshletStreams & {
        return mMeshlets;
    }

    auto MeshRenderData::GetAttributes() const -> eastl::span<const core::ubyte> {
        return { mAttributes.data(), mAttributes.size() };
    }

    auto MeshRenderData::GetPositions() const -> eastl::span<const core::float3> {
        const auto* stream{ mAttributes.data() + mOffsets[static_cast<core::usize>( MeshStream::Position )] };
        return { reinterpret_cast<const core::float3*>( stream ), mVertexCount };
    }

    auto MeshRenderData::GetVertices() const -> eastl::vector<asset::VertexDescription_Std430Alignment> {
        MKT_BEGIN_PROFILER();
        eastl::vector<asset::VertexDescription_Std430Alignment> vertices( mVertexCount );

        for ( core::usize index{}; index < vertices.size(); ++index ) {
            ReadVertex( index, vertices[index] );
        }

        return vertices;
    }

    auto MeshRenderData::ReadVertex( const core::usize index, asset::VertexDescription_Std430Alignment &vertex ) const -> void {
        auto *target{ reinterpret_cast<core::ubyte *>( &vertex ) };

        for ( core::usize stream{}; stream < GetStreamCount( mSkinned ); ++stream ) {
            std::memcpy( target + kMeshStreamFields[stream],
                mAttributes.data() + mOffsets[stream] + index * kMeshStreamStrides[stream], kMeshStreamStrides[stream] );
        }
    }

    auto MeshRenderData::GetIndices() const -> eastl::span<const core::u32> {
        return { mIndices.data(), mIndices.size() };
    }

    auto MeshRenderData::GetVertexCount() const -> core::u32 {
        return mVertexCount;
    }

    auto MeshRenderData::GetStoredVertexCount() const -> core::u32 {
        return mStoredVertexCount;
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
