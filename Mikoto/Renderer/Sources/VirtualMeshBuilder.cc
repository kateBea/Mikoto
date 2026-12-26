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


#include <cassert>
#include <cfloat>
#include <cstring>

#include <EASTL/utility.h>
#include <EASTL/sort.h>
#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/numeric_limits.h>
#include <EASTL/vector.h>

#include <meshoptimizer.h>

#define CLUSTERLOD_IMPLEMENTATION
#include <clusterlod.h>

#include <Core/Profiler.hh>

#include <Assets/Importer.hh>

#include <Renderer/VirtualGeometry/VirtualMesh.hh>

namespace mikoto::renderer {

    using namespace core;

    static constexpr usize kCorners{ 3 };

    // Fine enough for a tenth of a millimeter on a mesh of a hundred meters.
    static constexpr u32 kGridBits{ 20 };

    // The grid reaches past the mesh's box by this share of its size, for leaves that grow.
    static constexpr f32 kGridMargin{ 0.1f };
    static constexpr u32 kOriginBits{ 21 };

    // meshopt_partitionClusters makes groups up to a third larger than asked for.
    static constexpr usize kGroupClusters{ kVirtualMaxClusters * 3 / 4 };

    // What the simplifier weighs beside positions: the normal and the first texture coordinates.
    static constexpr usize kAttributeCount{ 5 };
    static constexpr f32 kNormalWeight{ 0.5f };
    static constexpr u32 kUvSeams{ ( 1u << 3 ) | ( 1u << 4 ) };

    MKT_NODISCARD static auto GetBits( const u32 value ) -> u32 {
        u32 bits{};

        while ( bits < 32 && ( value >> bits ) != 0 ) {
            ++bits;
        }

        return bits;
    }

    /** Appends numbers of any width up to 21 bits, the lowest bit first. */
    class BitWriter {
    public:
        explicit BitWriter( eastl::vector<ubyte> &bytes )
            : mBytes{ bytes },
              mFirst{ bytes.size() } {
        }

        auto Write( const u32 value, const u32 bits ) -> void {
            for ( u32 bit{}; bit < bits; ++bit, ++mCount ) {
                const auto place{ mFirst + mCount / 8 };

                if ( place >= mBytes.size() ) {
                    mBytes.push_back( ubyte{} );
                }

                mBytes[place] = static_cast<ubyte>( mBytes[place] | ( ( ( value >> bit ) & 1u ) << ( mCount % 8 ) ) );
            }
        }

    private:
        eastl::vector<ubyte> &mBytes;
        usize mFirst{};
        usize mCount{};
    };

    static auto Align( eastl::vector<ubyte> &bytes, const usize alignment ) -> void {
        bytes.resize( ( bytes.size() + alignment - 1 ) / alignment * alignment );
    }

    template<typename Value>
    static auto Append( eastl::vector<ubyte> &bytes, const Value &value ) -> void {
        const auto place{ bytes.size() };
        bytes.resize( place + sizeof( Value ) );
        std::memcpy( bytes.data() + place, &value, sizeof( Value ) );
    }

    // The octahedron's two numbers with 16 bits each. Meyer and others, "On Floating-Point Normal Vectors", 2010.
    MKT_NODISCARD static auto PackNormal( const float3 &normal ) -> u32 {
        const auto sum{ glm::abs( normal.x ) + glm::abs( normal.y ) + glm::abs( normal.z ) };
        auto n{ sum > 0.0f ? normal / sum : float3{ 0.0f, 1.0f, 0.0f } };

        if ( n.z < 0.0f ) {
            const float2 folded{ ( 1.0f - glm::abs( n.y ) ) * ( n.x >= 0.0f ? 1.0f : -1.0f ), ( 1.0f - glm::abs( n.x ) ) * ( n.y >= 0.0f ? 1.0f : -1.0f ) };
            n.x = folded.x;
            n.y = folded.y;
        }

        return glm::packUnorm2x16( float2{ n.x, n.y } * 0.5f + 0.5f );
    }

    /** The clusters of one mesh on their way into pages. */
    class VirtualMeshEncoder {
    public:
        VirtualMeshEncoder( const eastl::span<const asset::VertexDescription_Std430Alignment> vertices, const eastl::vector<float3> &positions, const VirtualMeshDescription &description )
            : mVertices{ vertices },
              mPositions{ positions },
              mDescription{ description } {
        }

        auto AddGroup( const clodGroup &group, const clodCluster *clusters, const usize count ) -> i32 {
            const auto index{ static_cast<i32>( mGroups.size() ) };

            mFits &= count <= kVirtualMaxClusters && mPages.size() / kVirtualPageAlignment < kVirtualNoIndex;
            mGroups.push_back( VirtualGroup{
                .mCenter = { group.simplified.center[0], group.simplified.center[1], group.simplified.center[2] },
                .mRadius = group.simplified.radius,
                .mError = group.simplified.error,
                .mClusterCount = static_cast<u32>( count ),
                .mPage = static_cast<u32>( mPages.size() / kVirtualPageAlignment ),
                .mLevel = static_cast<u32>( group.depth ),
            } );
            mSourceGroups.push_back( group );

            if ( !mFits ) {
                return index;
            }

            const auto page{ mPages.size() };
            mPages.resize( page + count * sizeof( VirtualCluster ) );

            for ( usize cluster{}; cluster < count; ++cluster ) {
                if ( clusters[cluster].refined >= 0 ) {
                    mFinerAndCoarser.emplace_back( static_cast<u32>( clusters[cluster].refined ), static_cast<u32>( index ) );
                }

                const auto record{ AddCluster( clusters[cluster], page ) };
                std::memcpy( mPages.data() + page + cluster * sizeof( VirtualCluster ), &record, sizeof( record ) );
            }

            // Shaders read whole words, up to two past what they need.
            mPages.resize( mPages.size() + 2 * sizeof( u32 ) );
            Align( mPages, kVirtualPageAlignment );
            return index;
        }

        MKT_NODISCARD auto GetLinks() -> VirtualMeshLinks {
            eastl::sort( mFinerAndCoarser.begin(), mFinerAndCoarser.end() );
            mFinerAndCoarser.erase( eastl::unique( mFinerAndCoarser.begin(), mFinerAndCoarser.end() ), mFinerAndCoarser.end() );

            VirtualMeshLinks links{ .mFirst = eastl::vector<u32>( mGroups.size() + 1, 0 ) };

            for ( const auto &[finer, coarser]: mFinerAndCoarser ) {
                ++links.mFirst[finer + 1];
                links.mCoarser.push_back( coarser );
            }

            for ( usize group{}; group < mGroups.size(); ++group ) {
                links.mFirst[group + 1] += links.mFirst[group];
            }

            return links;
        }

    public:
        eastl::vector<VirtualGroup> mGroups{};
        eastl::vector<clodGroup> mSourceGroups{};
        eastl::vector<ubyte> mPages{};
        u32 mClusterCount{};
        bool mFits{ true };

    private:
        // [Internal usage]
        MKT_NODISCARD auto AddCluster( const clodCluster &cluster, const usize page ) -> VirtualCluster {
            eastl::array<u32, kVirtualMaxVertices> corners{};
            eastl::array<unsigned char, kVirtualMaxTriangles * kCorners> triangles{};
            const auto vertexCount{ clodLocalIndices( corners.data(), triangles.data(), cluster.indices, cluster.index_count ) };
            const auto triangleCount{ cluster.index_count / kCorners };
            ++mClusterCount;

            // Its box, on the mesh's grid and in its space.
            glm::uvec3 first{ ~0u };
            glm::uvec3 last{ 0u };
            float2 uvFirst[2]{ float2{ FLT_MAX }, float2{ FLT_MAX } };
            float2 uvLast[2]{ float2{ -FLT_MAX }, float2{ -FLT_MAX } };
            eastl::array<glm::uvec3, kVirtualMaxVertices> places{};

            for ( usize vertex{}; vertex < vertexCount; ++vertex ) {
                const auto &source{ mVertices[corners[vertex]] };
                const auto place{ ( mPositions[corners[vertex]] - mDescription.mGridOrigin ) / mDescription.mGridStep };
                places[vertex] = glm::uvec3{ glm::clamp( glm::round( place ), float3{ 0.0f }, float3{ static_cast<f32>( ( 1u << kGridBits ) - 1 ) } ) };
                first = glm::min( first, places[vertex] );
                last = glm::max( last, places[vertex] );

                uvFirst[0] = glm::min( uvFirst[0], source.mUv0 );
                uvLast[0] = glm::max( uvLast[0], source.mUv0 );
                uvFirst[1] = glm::min( uvFirst[1], source.mUv1 );
                uvLast[1] = glm::max( uvLast[1], source.mUv1 );
            }

            const auto low{ mDescription.mGridOrigin + float3{ first } * mDescription.mGridStep };
            const auto high{ mDescription.mGridOrigin + float3{ last } * mDescription.mGridStep };
            const glm::uvec3 bits{ GetBits( last.x - first.x ), GetBits( last.y - first.y ), GetBits( last.z - first.z ) };
            const auto bounds{ meshopt_computeClusterBounds( cluster.indices, cluster.index_count, &mPositions.front().x, mPositions.size(), sizeof( float3 ) ) };
            const u64 origin{ u64{ first.x } | ( u64{ first.y } << kOriginBits ) | ( u64{ first.z } << ( 2 * kOriginBits ) ) };

            Align( mPages, sizeof( u32 ) );

            const VirtualCluster record{
                .mCenter = ( low + high ) * 0.5f,
                .mFinerGroup = cluster.refined < 0 ? kVirtualNoIndex : static_cast<u32>( cluster.refined ),
                .mExtent = ( high - low ) * 0.5f,
                .mCone = static_cast<u32>( static_cast<ubyte>( bounds.cone_axis_s8[0] ) ) | ( static_cast<u32>( static_cast<ubyte>( bounds.cone_axis_s8[1] ) ) << 8 ) |
                         ( static_cast<u32>( static_cast<ubyte>( bounds.cone_axis_s8[2] ) ) << 16 ) | ( static_cast<u32>( static_cast<ubyte>( bounds.cone_cutoff_s8 ) ) << 24 ),
                .mOrigin = { static_cast<u32>( origin ), static_cast<u32>( origin >> 32 ) },
                .mLayout = static_cast<u32>( vertexCount ) | ( static_cast<u32>( triangleCount ) << 8 ) | ( bits.x << 16 ) | ( bits.y << 21 ) | ( bits.z << 26 ),
                .mVertices = static_cast<u32>( mPages.size() - page ),
                .mUv0 = { uvFirst[0], uvLast[0] - uvFirst[0] },
                .mUv1 = { uvFirst[1], uvLast[1] - uvFirst[1] },
            };

            const auto packUv{ []( const float2 &uv, const float4 &range ) {
                const float2 size{ glm::max( range.z, FLT_MIN ), glm::max( range.w, FLT_MIN ) };
                return glm::packUnorm2x16( ( uv - float2{ range.x, range.y } ) / size );
            } };

            for ( usize vertex{}; vertex < vertexCount; ++vertex ) {
                const auto &source{ mVertices[corners[vertex]] };
                Append( mPages, PackNormal( source.mNormals ) );
                Append( mPages, packUv( source.mUv0, record.mUv0 ) );

                if ( ( mDescription.mFlags & kVirtualUv1Bit ) != 0 ) {
                    Append( mPages, packUv( source.mUv1, record.mUv1 ) );
                }

                if ( ( mDescription.mFlags & kVirtualColorBit ) != 0 ) {
                    Append( mPages, glm::packUnorm4x8( source.mColors ) );
                }
            }

            BitWriter writer{ mPages };

            for ( usize vertex{}; vertex < vertexCount; ++vertex ) {
                const auto offset{ places[vertex] - first };
                writer.Write( offset.x, bits.x );
                writer.Write( offset.y, bits.y );
                writer.Write( offset.z, bits.z );
            }

            Align( mPages, sizeof( u32 ) );
            mPages.insert( mPages.end(), reinterpret_cast<const ubyte *>( triangles.data() ), reinterpret_cast<const ubyte *>( triangles.data() ) + cluster.index_count );
            return record;
        }

    private:
        eastl::vector<eastl::pair<u32, u32>> mFinerAndCoarser{};
        eastl::span<const asset::VertexDescription_Std430Alignment> mVertices{};
        const eastl::vector<float3> &mPositions;
        VirtualMeshDescription mDescription{};
    };

    auto BuildVirtualMesh( const eastl::span<const asset::VertexDescription_Std430Alignment> vertices, const eastl::span<const u32> indices, const bool isCutout )
        -> core::Ref<VirtualMesh> {
        MKT_BEGIN_PROFILER();

        if ( indices.size() % kCorners != 0 || indices.size() < kVirtualFewestTriangles * kCorners || indices.size() / kCorners > eastl::numeric_limits<u32>::max() ) {
            return {};
        }

        // Growing leaves move positions, so this is a copy.
        eastl::vector<float3> positions( vertices.size() );
        eastl::vector<eastl::array<f32, kAttributeCount>> attributes( vertices.size() );
        float3 low{ vertices.front().mPosition };
        float3 high{ low };
        VirtualMeshDescription description{ .mTriangleCount = static_cast<u32>( indices.size() / kCorners ) };

        for ( usize index{}; index < vertices.size(); ++index ) {
            const auto &vertex{ vertices[index] };
            positions[index] = vertex.mPosition;
            attributes[index] = { vertex.mNormals.x, vertex.mNormals.y, vertex.mNormals.z, vertex.mUv0.x, vertex.mUv0.y };
            low = glm::min( low, positions[index] );
            high = glm::max( high, positions[index] );
            description.mFlags |= vertex.mUv1 != float2{ 0.0f } && vertex.mUv1 != vertex.mUv0 ? kVirtualUv1Bit : 0u;
            description.mFlags |= vertex.mColors != float4{ 1.0f } ? kVirtualColorBit : 0u;
        }

        const auto size{ high - low };
        const auto largest{ glm::max( size.x, glm::max( size.y, size.z ) ) };

        if ( !( largest > 0.0f ) || !glm::all( glm::lessThan( glm::abs( size ), float3{ FLT_MAX } ) ) ) {
            return {};
        }

        description.mGridOrigin = low - largest * kGridMargin;
        description.mGridStep = glm::exp2( glm::ceil( glm::log2( largest * ( 1.0f + 2.0f * kGridMargin ) / static_cast<f32>( ( 1u << kGridBits ) - 1 ) ) ) );

        auto config{ clodDefaultConfig( kVirtualMaxTriangles ) };
        config.max_vertices = kVirtualMaxVertices;
        config.partition_size = kGroupClusters;
        config.simplify_dilate_borders = isCutout;

        constexpr eastl::array<f32, 3> weights{ kNormalWeight, kNormalWeight, kNormalWeight };
        clodMesh mesh{};
        mesh.indices = indices.data();
        mesh.index_count = indices.size();
        mesh.vertex_count = vertices.size();
        mesh.vertex_positions = &positions.front().x;
        mesh.vertex_positions_stride = sizeof( float3 );
        mesh.vertex_attributes = attributes.front().data();
        mesh.vertex_attributes_stride = sizeof( attributes.front() );
        mesh.attribute_weights = weights.data();
        mesh.attribute_count = weights.size();
        mesh.attribute_protect_mask = kUvSeams;

        VirtualMeshEncoder encoder{ vertices, positions, description };
        clodBuild( config, mesh, [&encoder]( const clodGroup &group, const clodCluster *clusters, const usize count ) {
            return encoder.AddGroup( group, clusters, count );
        } );

        if ( !encoder.mFits || encoder.mGroups.empty() || encoder.mGroups.size() > kVirtualMaxGroups ) {
            return {};
        }

        for ( const auto &group: encoder.mGroups ) {
            description.mLevelCount = glm::max( description.mLevelCount, group.mLevel + 1 );
        }

        description.mClusterCount = encoder.mClusterCount;
        auto links{ encoder.GetLinks() };

        // The tree over each level's groups.
        eastl::vector<clodNode> tree( clodBuildHierarchyBound( encoder.mGroups.size(), kVirtualNodeWidth, description.mLevelCount ) );
        tree.resize( clodBuildHierarchy( tree.data(), encoder.mSourceGroups.data(), encoder.mSourceGroups.size(), kVirtualNodeWidth, description.mLevelCount ) );
        eastl::vector<VirtualNode> nodes{};
        nodes.reserve( tree.size() );

        for ( const auto &node: tree ) {
            nodes.push_back( VirtualNode{
                .mCenter = { node.bounds.center[0], node.bounds.center[1], node.bounds.center[2] },
                .mRadius = node.bounds.radius,
                .mError = node.bounds.error,
                .mFirstChild = node.child_offset,
                .mChildCount = node.child_count,
                .mGroup = node.group < 0 ? kVirtualNoIndex : static_cast<u32>( node.group ),
            } );
        }

        return core::Ref<VirtualMesh>::New( description, eastl::move( encoder.mGroups ), eastl::move( nodes ), eastl::move( links ), eastl::move( encoder.mPages ) );
    }
}// namespace mikoto::renderer
