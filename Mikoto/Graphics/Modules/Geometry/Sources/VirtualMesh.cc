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
#include <filesystem>
#include <fstream>

#include <meshoptimizer.h>

#define CLUSTERLOD_IMPLEMENTATION
#include <clusterlod.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/numeric_limits.h>
#include <EASTL/sort.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Core/Profiler.hh>

#include <Graphics/Modules/Geometry/SurfaceVoxels.hh>
#include <Graphics/Modules/Geometry/VirtualMesh.hh>

namespace mikoto::graphics {

    using namespace core;

    // =================================================
    // A mesh of clusters
    // =================================================

    VirtualMesh::VirtualMesh( const VirtualMeshDescription &description, VirtualMeshTables tables, eastl::vector<ubyte> pages )
        : mDescription{ description },
          mTables{ eastl::move( tables ) },
          mPages{ eastl::move( pages ) },
          mSource{ .mBytes = mPages.size() } {
    }

    VirtualMesh::VirtualMesh( const VirtualMeshDescription &description, VirtualMeshTables tables, const VirtualMeshSource &source )
        : mDescription{ description },
          mTables{ eastl::move( tables ) },
          mSource{ source } {
    }

    auto VirtualMesh::MoveToFile( const VirtualMeshSource &source ) -> void {
        mSource = source;
        mPages.clear();
        mPages.shrink_to_fit();
    }

    auto VirtualMesh::GetCoarser( const u32 group ) const -> eastl::span<const u32> {
        const auto first{ mTables.mLinks.mFirst[group] };
        return { mTables.mLinks.mCoarser.data() + first, mTables.mLinks.mFirst[group + 1] - first };
    }

    auto VirtualMesh::GetPageBytes( const u32 group ) const -> u32 {
        const u64 first{ u64{ mTables.mGroups[group].mPage } * kVirtualPageAlignment };
        const u64 last{ group + 1 < mTables.mGroups.size() ? u64{ mTables.mGroups[group + 1].mPage } * kVirtualPageAlignment : mSource.mBytes };
        return static_cast<u32>( last - first );
    }

    auto VirtualPageReader::Read( const VirtualMesh &mesh, const u32 group, const eastl::span<ubyte> target ) -> bool {
        MKT_BEGIN_PROFILER();

        const auto &source{ mesh.GetSource() };
        const u64 offset{ u64{ mesh.GetGroups()[group].mPage } * kVirtualPageAlignment };
        const auto bytes{ mesh.GetPageBytes( group ) };

        if ( target.size() < bytes || offset + bytes > source.mBytes ) {
            return false;
        }

        if ( const auto pages{ mesh.GetPages() }; !pages.empty() ) {
            std::memcpy( target.data(), pages.data() + offset, bytes );
            return true;
        }

        if ( !( mPath == source.mFile ) || !mFile ) {
            mPath = source.mFile;
            mStamp = 0;
            mFile = std::ifstream{ source.mFile.GetPathTyped<std::filesystem::path>(), std::ios::binary };
            mFile.read( reinterpret_cast<char *>( &mStamp ), sizeof( mStamp ) );
        }

        if ( !mFile || mStamp != source.mStamp ) {
            return false;
        }

        mFile.seekg( static_cast<std::streamoff>( source.mOffset + offset ) );
        mFile.read( reinterpret_cast<char *>( target.data() ), static_cast<std::streamsize>( bytes ) );
        return static_cast<bool>( mFile );
    }

    // =================================================
    // Making one
    // =================================================

    static constexpr usize kCorners{ 3 };

    // Fine enough for a tenth of a millimeter on a mesh of a hundred meters.
    static constexpr u32 kGridBits{ 20 };

    static constexpr u32 kOriginBits{ 21 };

    // meshopt_partitionClusters makes groups up to a third larger than asked for.
    static constexpr usize kGroupClusters{ kVirtualMaxClusters * 3 / 4 };

    // What the simplifier weighs beside positions: the normal and the first texture coordinates.
    static constexpr usize kAttributeCount{ 5 };
    static constexpr f32 kNormalWeight{ 0.5f };
    static constexpr f32 kUvWeight{ 0.5f };
    static constexpr u32 kUvSeams{ ( 1u << 3 ) | ( 1u << 4 ) };

    // Voxels take over from the last level that keeps this share of the surface, and must be fewer than this share of its
    // triangles. Where they would have to be far larger than what that level is off by, triangles do better.
    static constexpr f32 kKeptSurface{ 0.9f };
    static constexpr f32 kVoxelShare{ 0.75f };
    static constexpr f32 kMostVoxelGrowth{ 8.0f };
    static constexpr f32 kVoxelGrowth{ 1.26f };
    static constexpr usize kMostVoxels{ 1u << 17 };

    // More samples than this, and than the mesh has triangles, are merged before going on.
    static constexpr usize kFewestSamples{ 1u << 20 };

    // A block that isn't made of loose pieces is one cluster by then; its voxels start at this share of its size.
    static constexpr f32 kSolidVoxels{ 1.0f / 64.0f };

    // The steps in which the ordinary version of a mesh gets lighter. Where no level is light enough, it is coarsened or made of voxels.
    static constexpr f32 kLighterGrowth{ 1.5f };
    static constexpr f32 kBeforeVoxels{ 0.99f };

    // An entry of the traversal names a part and a node of its block ( base/VirtualCulling.slang ).
    static constexpr usize kMostParts{ ( 1u << 16 ) - 1 };
    static constexpr usize kMostBlockNodes{ 1u << 14 };

    MKT_NODISCARD static auto GetBits( const u32 value ) -> u32 {
        u32 bits{};

        while ( bits < 32 && ( value >> bits ) != 0 ) {
            ++bits;
        }

        return bits;
    }

    auto GetVirtualGeometry( const asset::MeshGeometry &geometry ) -> VirtualMeshGeometry {
        return VirtualMeshGeometry{
            .mIndices = { geometry.mIndices.data(), geometry.mIndices.size() },
            .mVertexCount = geometry.mPositions.size(),
            .mPositions = geometry.mPositions,
            .mNormals = geometry.mNormals,
            .mColors = geometry.mColors,
            .mUv0 = geometry.mUv0,
            .mUv1 = geometry.mUv1,
        };
    }

    auto GetVirtualGeometry( const eastl::span<const asset::VertexDescription_Std430Alignment> vertices, const eastl::span<const u32> indices ) -> VirtualMeshGeometry {
        if ( vertices.empty() ) {
            return {};
        }

        const auto &first{ vertices.front() };
        constexpr auto stride{ sizeof( first ) };
        return VirtualMeshGeometry{
            .mIndices = indices,
            .mVertexCount = vertices.size(),
            .mPositions = { &first.mPosition, stride },
            .mNormals = { &first.mNormals, stride },
            .mColors = { &first.mColors, stride },
            .mUv0 = { &first.mUv0, stride },
            .mUv1 = { &first.mUv1, stride },
        };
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

    // ------------------------------------------------------------------------------------
    // From triangles to groups
    // ------------------------------------------------------------------------------------

    MKT_NODISCARD static auto GetTriangleCount( const ClusterDraft &cluster ) -> usize {
        return cluster.mTriangles.size() / kCorners;
    }

    MKT_NODISCARD static auto GetArea( const ClusterDraft &cluster ) -> f32 {
        f32 area{};

        for ( usize first{}; first < cluster.mTriangles.size(); first += kCorners ) {
            const auto &a{ cluster.mVertices[cluster.mTriangles[first]].mPosition };
            const auto &b{ cluster.mVertices[cluster.mTriangles[first + 1]].mPosition };
            const auto &c{ cluster.mVertices[cluster.mTriangles[first + 2]].mPosition };
            area += glm::length( glm::cross( b - a, c - a ) ) * 0.5f;
        }

        return area;
    }

    MKT_NODISCARD static auto GetLevelCount( const eastl::span<const GroupDraft> groups ) -> u32 {
        u32 count{};

        for ( const auto &group: groups ) {
            count = eastl::max( count, group.mRecord.mLevel + 1 );
        }

        return count;
    }

    /** What a group's clusters are off by at most. */
    MKT_NODISCARD static auto GetFinerError( const eastl::span<const GroupDraft> groups, const GroupDraft &group ) -> f32 {
        f32 error{};

        for ( const auto &cluster: group.mClusters ) {
            error = eastl::max( error, cluster.mFinerGroup == kVirtualNoIndex ? 0.0f : groups[cluster.mFinerGroup].mRecord.mError );
        }

        return error;
    }

    MKT_NODISCARD static auto IsLast( const GroupDraft &group ) -> bool {
        return group.mRecord.mError == FLT_MAX;
    }

    // clodBuild moves positions where leaves grow, and moves them again for the next level: so everything is copied.
    MKT_NODISCARD static auto CopyCluster( const clodCluster &source, const VirtualMeshGeometry &geometry, const eastl::vector<float3> &positions ) -> ClusterDraft {
        eastl::array<u32, kVirtualMaxVertices> corners{};
        ClusterDraft cluster{
            .mTriangles = eastl::vector<ubyte>( source.index_count ),
            .mFinerGroup = source.refined < 0 ? kVirtualNoIndex : static_cast<u32>( source.refined ),
        };
        const auto count{ clodLocalIndices( corners.data(), cluster.mTriangles.data(), source.indices, source.index_count ) };
        cluster.mVertices.reserve( count );

        for ( usize corner{}; corner < count; ++corner ) {
            const auto vertex{ corners[corner] };
            cluster.mVertices.push_back( ClusterVertex{
                .mPosition = positions[vertex],
                .mNormal = geometry.mNormals.Get( vertex ),
                .mUv0 = geometry.mUv0.Get( vertex ),
                .mUv1 = geometry.mUv1.Get( vertex ),
                .mColor = geometry.mColors.Get( vertex, float4{ 1.0f } ),
            } );
        }

        const auto bounds{ meshopt_computeClusterBounds( source.indices, source.index_count, &positions.front().x, positions.size(), sizeof( float3 ) ) };
        cluster.mCone = static_cast<u32>( static_cast<ubyte>( bounds.cone_axis_s8[0] ) ) | ( static_cast<u32>( static_cast<ubyte>( bounds.cone_axis_s8[1] ) ) << 8 ) |
                        ( static_cast<u32>( static_cast<ubyte>( bounds.cone_axis_s8[2] ) ) << 16 ) | ( static_cast<u32>( static_cast<ubyte>( bounds.cone_cutoff_s8 ) ) << 24 );
        return cluster;
    }

    /** Every level of detail of a mesh; finer groups come before those made from them. Nothing for a mesh without a size. */
    MKT_NODISCARD static auto CutGroups( const VirtualMeshGeometry &geometry, const bool isCutout ) -> eastl::vector<GroupDraft> {
        MKT_BEGIN_PROFILER();

        if ( geometry.mPositions.IsEmpty() || geometry.mIndices.empty() || geometry.mIndices.size() % kCorners != 0 || geometry.mIndices.size() / kCorners > eastl::numeric_limits<u32>::max() ) {
            return {};
        }

        // Growing leaves move positions, so this is a copy.
        eastl::vector<float3> positions( geometry.mVertexCount );
        eastl::vector<eastl::array<f32, kAttributeCount>> attributes( geometry.mVertexCount );
        float3 low{ geometry.mPositions.Get( 0 ) };
        float3 high{ low };

        for ( usize index{}; index < geometry.mVertexCount; ++index ) {
            const auto normal{ geometry.mNormals.Get( index ) };
            const auto uv{ geometry.mUv0.Get( index ) };
            positions[index] = geometry.mPositions.Get( index );
            attributes[index] = { normal.x, normal.y, normal.z, uv.x, uv.y };
            low = glm::min( low, positions[index] );
            high = glm::max( high, positions[index] );
        }

        const auto size{ glm::abs( high - low ) };

        if ( !( glm::compMax( size ) > 0.0f ) || !glm::all( glm::lessThan( size, float3{ FLT_MAX } ) ) ) {
            return {};
        }

        auto config{ clodDefaultConfig( kVirtualMaxTriangles ) };
        config.max_vertices = kVirtualMaxVertices;
        config.partition_size = kGroupClusters;
        config.simplify_dilate_borders = isCutout;

        constexpr eastl::array<f32, kAttributeCount> weights{ kNormalWeight, kNormalWeight, kNormalWeight, kUvWeight, kUvWeight };
        clodMesh mesh{};
        mesh.indices = geometry.mIndices.data();
        mesh.index_count = geometry.mIndices.size();
        mesh.vertex_count = geometry.mVertexCount;
        mesh.vertex_positions = &positions.front().x;
        mesh.vertex_positions_stride = sizeof( float3 );
        mesh.vertex_attributes = attributes.front().data();
        mesh.vertex_attributes_stride = sizeof( attributes.front() );
        mesh.attribute_weights = weights.data();
        mesh.attribute_count = weights.size();
        mesh.attribute_protect_mask = kUvSeams;

        eastl::vector<GroupDraft> groups{};
        clodBuild( config, mesh, [&]( const clodGroup &group, const clodCluster *clusters, const usize count ) {
            const auto &bounds{ group.simplified };
            auto &draft{ groups.emplace_back( GroupDraft{ .mRecord = {
                .mCenter = { bounds.center[0], bounds.center[1], bounds.center[2] },
                .mRadius = bounds.radius,
                .mError = bounds.error,
                .mLevel = static_cast<u32>( group.depth ),
            } } ) };

            for ( usize cluster{}; cluster < count; ++cluster ) {
                draft.mClusters.push_back( CopyCluster( clusters[cluster], geometry, positions ) );
            }

            return static_cast<int>( groups.size() - 1 );
        } );
        return groups;
    }

    // ------------------------------------------------------------------------------------
    // From triangles to voxels
    // ------------------------------------------------------------------------------------

    // The level's groups, and those of finer levels that never got simpler: together they are the whole mesh.
    MKT_NODISCARD static auto IsInCut( const GroupDraft &group, const u32 level ) -> bool {
        return group.mRecord.mLevel == level || ( group.mRecord.mLevel < level && IsLast( group ) );
    }

    /** The last level before simplifying has cost too much surface. */
    MKT_NODISCARD static auto FindLastWholeLevel( const eastl::span<const GroupDraft> groups ) -> u32 {
        eastl::vector<f32> areas( GetLevelCount( groups ) );

        for ( const auto &group: groups ) {
            f32 area{};

            for ( const auto &cluster: group.mClusters ) {
                area += GetArea( cluster );
            }

            areas[group.mRecord.mLevel] += area;

            for ( usize level{ group.mRecord.mLevel + 1 }; IsLast( group ) && level < areas.size(); ++level ) {
                areas[level] += area;
            }
        }

        u32 level{};

        while ( level + 1 < areas.size() && areas[level + 1] >= areas.front() * kKeptSurface ) {
            ++level;
        }

        return level;
    }

    /**
     * Ends a mesh's levels where voxels are to take over: the last groups get the size of the voxels as their error.
     *
     * @param limit How many voxels it may have at most, for a mesh that has to end in them; none for one that need not.
     * @return The size of the finest voxels, in the mesh's space; none when it goes on with triangles.
     */
    MKT_NODISCARD static auto EndInVoxels( eastl::vector<GroupDraft> &groups, const VirtualMeshCutout &cutout, const eastl::optional<usize> limit ) -> f32 {
        MKT_BEGIN_PROFILER();

        const auto level{ FindLastWholeLevel( groups ) };

        if ( !limit && level + 1 == GetLevelCount( groups ) ) {
            return 0.0f;
        }

        // What that level is off by, or would be if it got simpler.
        usize triangles{};
        f32 errors{};
        f32 weights{};
        eastl::vector<float4> spheres{};

        for ( const auto &group: groups ) {
            if ( !IsInCut( group, level ) ) {
                continue;
            }

            usize count{};

            for ( const auto &cluster: group.mClusters ) {
                count += GetTriangleCount( cluster );
            }

            triangles += count;
            spheres.push_back( { group.mRecord.mCenter, group.mRecord.mRadius } );

            if ( !IsLast( group ) ) {
                errors += group.mRecord.mError * static_cast<f32>( count );
                weights += static_cast<f32>( count );
            }
        }

        const auto smallest{ weights > 0.0f ? errors / weights : MergeSpheres( spheres ).w * 2.0f * kSolidVoxels };

        if ( !( smallest > 0.0f ) ) {
            return 0.0f;
        }

        const auto most{ eastl::min( static_cast<usize>( static_cast<f32>( triangles ) * kVoxelShare ), limit.value_or( kMostVoxels ) ) };
        const auto mostSamples{ eastl::max( triangles, kFewestSamples ) };
        auto size{ smallest };
        eastl::vector<SurfaceSample> samples{};

        // Larger voxels until there are few enough. @return False once triangles do better.
        const auto grow{ [&]( eastl::vector<SurfaceSample> &merged ) {
            while ( merged.size() > most && merged.size() > 1 ) {
                size *= kVoxelGrowth;
                merged = MergeSamples( samples, size );

                if ( !limit && size > smallest * kMostVoxelGrowth ) {
                    return false;
                }
            }

            return true;
        } };

        for ( const auto &group: groups ) {
            if ( !IsInCut( group, level ) ) {
                continue;
            }

            for ( const auto &cluster: group.mClusters ) {
                SampleSurface( cluster, size, cutout, samples );
            }

            // A part of the mesh with too many voxels is enough to know that the whole has too many.
            if ( samples.size() > mostSamples ) {
                auto merged{ MergeSamples( samples, size ) };

                if ( !grow( merged ) ) {
                    return 0.0f;
                }

                samples = eastl::move( merged );
            }
        }

        if ( auto merged{ MergeSamples( samples, size ) }; !grow( merged ) ) {
            return 0.0f;
        }

        samples = {};
        groups.erase( eastl::remove_if( groups.begin(), groups.end(), [level]( const GroupDraft &group ) { return group.mRecord.mLevel > level; } ), groups.end() );

        for ( auto &group: groups ) {
            if ( IsInCut( group, level ) ) {
                group.mRecord.mError = eastl::max( size, GetFinerError( groups, group ) );
            }
        }

        return size;
    }

    /** Whether voxels stand in for a group once it gets too fine: EndInVoxels has given it its error, and nothing was made from it. */
    MKT_NODISCARD static auto FindEnds( const eastl::span<const GroupDraft> groups ) -> eastl::vector<ubyte> {
        eastl::vector<ubyte> isEnd( groups.size(), 1 );

        for ( const auto &group: groups ) {
            for ( const auto &cluster: group.mClusters ) {
                if ( cluster.mFinerGroup != kVirtualNoIndex ) {
                    isEnd[cluster.mFinerGroup] = 0;
                }
            }
        }

        return isEnd;
    }

    MKT_NODISCARD static auto GetVoxels( const GroupDraft &group, const f32 size, const VirtualMeshCutout &cutout ) -> eastl::vector<SurfaceSample> {
        eastl::vector<SurfaceSample> samples{};

        for ( const auto &cluster: group.mClusters ) {
            SampleSurface( cluster, size, cutout, samples );
        }

        // In steps, so that a voxel's piece is one that a finer voxel would have shown.
        return MergeSamples( MergeSamples( samples, size * 0.5f ), size );
    }

    // ------------------------------------------------------------------------------------
    // Into pages
    // ------------------------------------------------------------------------------------

    /** Packs groups into the pages and tables of a mesh. */
    class VirtualMeshEncoder {
    public:
        explicit VirtualMeshEncoder( const VirtualMeshDescription &description )
            : mDescription{ description } {
        }

        /** @param finerRow Turns what a cluster's finer group is called into its place in the table. */
        template<typename FinerRow>
        auto Add( const GroupDraft &group, const FinerRow &finerRow ) -> void {
            const auto row{ static_cast<u32>( mGroups.size() ) };
            const auto page{ mPages.size() };
            const auto count{ group.mClusters.size() };
            mFits &= count <= kVirtualMaxClusters && page / kVirtualPageAlignment < kVirtualNoIndex;

            auto &record{ mGroups.emplace_back( group.mRecord ) };
            record.mClusterCount = static_cast<u32>( count );
            record.mPage = static_cast<u32>( page / kVirtualPageAlignment );

            if ( !mFits ) {
                return;
            }

            mPages.resize( page + count * sizeof( VirtualCluster ) );

            for ( usize index{}; index < count; ++index ) {
                const auto &cluster{ group.mClusters[index] };

                if ( cluster.mFinerGroup != kVirtualNoIndex ) {
                    mFinerAndCoarser.emplace_back( finerRow( cluster.mFinerGroup ), row );
                }

                const auto packed{ AddCluster( cluster, page ) };
                std::memcpy( mPages.data() + page + index * sizeof( VirtualCluster ), &packed, sizeof( packed ) );
            }

            // Shaders read whole words, up to two past what they need.
            mPages.resize( mPages.size() + 2 * sizeof( u32 ) );
            Align( mPages, kVirtualPageAlignment );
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
        eastl::vector<ubyte> mPages{};
        VirtualMeshDescription mDescription{};
        bool mFits{ true };

    private:
        // [Internal usage]
        MKT_NODISCARD auto AddCluster( const ClusterDraft &cluster, const usize page ) -> VirtualCluster {
            const auto vertexCount{ cluster.mVertices.size() };
            const auto triangleCount{ GetTriangleCount( cluster ) };
            ++mDescription.mClusterCount;
            mDescription.mVoxelCount += cluster.mIsSolid ? static_cast<u32>( triangleCount ) : 0u;

            // Its box, on the mesh's grid and in its space.
            glm::uvec3 first{ ~0u };
            glm::uvec3 last{ 0u };
            float2 uvFirst[2]{ float2{ FLT_MAX }, float2{ FLT_MAX } };
            float2 uvLast[2]{ float2{ -FLT_MAX }, float2{ -FLT_MAX } };
            eastl::array<glm::uvec3, kVirtualMaxVertices> places{};

            for ( usize vertex{}; vertex < vertexCount; ++vertex ) {
                const auto &source{ cluster.mVertices[vertex] };
                const auto place{ ( source.mPosition - mDescription.mGridOrigin ) / mDescription.mGridStep };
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
            const u64 origin{ u64{ first.x } | ( u64{ first.y } << kOriginBits ) | ( u64{ first.z } << ( 2 * kOriginBits ) ) };

            Align( mPages, sizeof( u32 ) );

            const VirtualCluster record{
                .mCenter = ( low + high ) * 0.5f,
                .mFinerGroup = cluster.mFinerGroup,
                .mExtent = ( high - low ) * 0.5f,
                .mCone = cluster.mCone,
                .mOrigin = { static_cast<u32>( origin ), static_cast<u32>( origin >> 32 ) },
                .mLayout = static_cast<u32>( vertexCount ) | ( static_cast<u32>( triangleCount ) << 8 ) | ( bits.x << 16 ) | ( bits.y << 21 ) | ( bits.z << 26 ) |
                           ( cluster.mIsSolid ? kVirtualSolidBit : 0u ),
                .mVertices = static_cast<u32>( mPages.size() - page ),
                .mUv0 = { uvFirst[0], uvLast[0] - uvFirst[0] },
                .mUv1 = { uvFirst[1], uvLast[1] - uvFirst[1] },
            };

            const auto packUv{ []( const float2 &uv, const float4 &range ) {
                const float2 size{ glm::max( range.z, FLT_MIN ), glm::max( range.w, FLT_MIN ) };
                return glm::packUnorm2x16( ( uv - float2{ range.x, range.y } ) / size );
            } };

            for ( const auto &source: cluster.mVertices ) {
                Append( mPages, PackNormal( source.mNormal ) );

                if ( ( mDescription.mFlags & kVirtualUv0Bit ) != 0 ) {
                    Append( mPages, packUv( source.mUv0, record.mUv0 ) );
                }

                if ( ( mDescription.mFlags & kVirtualUv1Bit ) != 0 ) {
                    Append( mPages, packUv( source.mUv1, record.mUv1 ) );
                }

                if ( ( mDescription.mFlags & kVirtualColorBit ) != 0 ) {
                    Append( mPages, glm::packUnorm4x8( source.mColor ) );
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
            mPages.insert( mPages.end(), cluster.mTriangles.begin(), cluster.mTriangles.end() );
            return record;
        }

    private:
        eastl::vector<eastl::pair<u32, u32>> mFinerAndCoarser{};
    };

    // Compared as it is stored: the mean of white voxels isn't always exactly one.
    static constexpr u32 kWhite{ 0xFFFF'FFFFu };

    /** A grid for all vertices, and what they have. */
    class VertexSurvey {
    public:
        auto Add( const eastl::span<const GroupDraft> groups ) -> void {
            for ( const auto &group: groups ) {
                for ( const auto &cluster: group.mClusters ) {
                    for ( const auto &vertex: cluster.mVertices ) {
                        mLow = glm::min( mLow, vertex.mPosition );
                        mHigh = glm::max( mHigh, vertex.mPosition );
                        mFlags |= vertex.mUv0 != float2{ 0.0f } ? kVirtualUv0Bit : 0u;
                        mFlags |= vertex.mUv1 != float2{ 0.0f } && vertex.mUv1 != vertex.mUv0 ? kVirtualUv1Bit : 0u;
                        mFlags |= glm::packUnorm4x8( vertex.mColor ) != kWhite ? kVirtualColorBit : 0u;
                    }
                }
            }
        }

        MKT_NODISCARD auto Describe() const -> VirtualMeshDescription {
            const auto largest{ glm::compMax( mHigh - mLow ) };
            return VirtualMeshDescription{
                .mGridOrigin = mLow,
                .mGridStep = glm::exp2( glm::ceil( glm::log2( largest / static_cast<f32>( ( 1u << kGridBits ) - 1 ) ) ) ),
                .mFlags = mFlags,
            };
        }

    private:
        float3 mLow{ FLT_MAX };
        float3 mHigh{ -FLT_MAX };
        u32 mFlags{};
    };

    /** Trees, a level each: their roots first, then all other nodes. */
    struct Forest {
        eastl::vector<VirtualNode> mNodes{};
        u32 mRootCount{};
    };

    MKT_NODISCARD static auto PlantTrees( const eastl::span<const VirtualGroup> leaves ) -> Forest {
        // Levels without a group would have a tree without a root.
        eastl::vector<u32> levels{};

        for ( const auto &leaf: leaves ) {
            levels.push_back( leaf.mLevel );
        }

        eastl::sort( levels.begin(), levels.end() );
        levels.erase( eastl::unique( levels.begin(), levels.end() ), levels.end() );
        eastl::vector<clodGroup> groups{};

        for ( const auto &leaf: leaves ) {
            groups.push_back( clodGroup{
                .depth = static_cast<int>( eastl::lower_bound( levels.begin(), levels.end(), leaf.mLevel ) - levels.begin() ),
                .simplified = { { leaf.mCenter.x, leaf.mCenter.y, leaf.mCenter.z }, leaf.mRadius, leaf.mError },
            } );
        }

        Forest forest{ .mRootCount = static_cast<u32>( levels.size() ) };
        eastl::vector<clodNode> tree( clodBuildHierarchyBound( groups.size(), kVirtualNodeWidth, levels.size() ) );
        tree.resize( clodBuildHierarchy( tree.data(), groups.data(), groups.size(), kVirtualNodeWidth, levels.size() ) );
        forest.mNodes.reserve( tree.size() );

        for ( const auto &node: tree ) {
            forest.mNodes.push_back( VirtualNode{
                .mCenter = { node.bounds.center[0], node.bounds.center[1], node.bounds.center[2] },
                .mRadius = node.bounds.radius,
                .mError = node.bounds.error,
                .mFirstChild = node.child_offset,
                .mChildCount = node.child_count,
                .mGroup = node.group < 0 ? kVirtualNoIndex : static_cast<u32>( node.group ),
            } );
        }

        return forest;
    }

    MKT_NODISCARD static auto GetDepth( const Forest &forest ) -> u32 {
        eastl::vector<u32> level( forest.mRootCount );
        u32 depth{};

        for ( u32 root{}; root < forest.mRootCount; ++root ) {
            level[root] = root;
        }

        while ( !level.empty() ) {
            eastl::vector<u32> next{};
            ++depth;

            for ( const auto index: level ) {
                for ( u32 child{}; child < forest.mNodes[index].mChildCount; ++child ) {
                    next.push_back( forest.mNodes[index].mFirstChild + child );
                }
            }

            level = eastl::move( next );
        }

        return depth;
    }

    /** One forest from two. */
    MKT_NODISCARD static auto JoinForests( const Forest &first, const Forest &second ) -> Forest {
        Forest joined{ .mRootCount = first.mRootCount + second.mRootCount };
        const auto append{ [&joined]( const Forest &source, const usize begin, const usize end, const u32 move ) {
            for ( auto index{ begin }; index < end; ++index ) {
                auto &node{ joined.mNodes.emplace_back( source.mNodes[index] ) };
                node.mFirstChild += node.mChildCount != 0 ? move : 0u;
            }
        } };
        const auto firstSize{ static_cast<u32>( first.mNodes.size() ) };
        append( first, 0, first.mRootCount, second.mRootCount );
        append( second, 0, second.mRootCount, firstSize );
        append( first, first.mRootCount, firstSize, second.mRootCount );
        append( second, second.mRootCount, second.mNodes.size(), firstSize );
        return joined;
    }

    // ------------------------------------------------------------------------------------
    // Meshes
    // ------------------------------------------------------------------------------------

    /** A block with its levels, ready to be placed. */
    struct CutBlock {
        eastl::vector<GroupDraft> mGroups{};
        eastl::vector<float4x4> mPlaces{};
        f32 mVoxelSize{}; /**< of the finest voxels that take its place, in its space */
    };

    MKT_NODISCARD static auto GetScale( const float4x4 &place ) -> f32 {
        return glm::max( glm::length( float3{ place[0] } ), glm::max( glm::length( float3{ place[1] } ), glm::length( float3{ place[2] } ) ) );
    }

    MKT_NODISCARD static auto PlaceSphere( const VirtualGroup &group, const float4x4 &place ) -> float4 {
        return { float3{ place * float4{ group.mCenter, 1.0f } }, group.mRadius * GetScale( place ) };
    }

    static auto PlaceSamples( eastl::vector<SurfaceSample> &samples, const float4x4 &place ) -> void {
        const auto scale{ GetScale( place ) };
        const auto normalPlace{ glm::transpose( glm::inverse( float3x3{ place } ) ) };

        for ( auto &sample: samples ) {
            sample.mPosition = float3{ place * float4{ sample.mPosition, 1.0f } };
            sample.mFacing = glm::normalize( normalPlace * sample.mFacing );
            sample.mNormal = glm::normalize( normalPlace * sample.mNormal );
            sample.mArea *= scale * scale;
            sample.mUvStep /= scale;
        }
    }

    struct AssembledMesh {
        core::Ref<VirtualMesh> mMesh{};
        eastl::vector<GroupDraft> mVoxels{}; /**< the voxels in it, at every level */
    };

    /**
     * Puts a mesh together: the blocks' groups, then its own, then the voxels for all of them.
     *
     * @param rest What stands in the mesh once.
     * @param restVoxels The size of the voxels that follow it; none where it goes on by itself to the end.
     */
    MKT_NODISCARD static auto Assemble( const eastl::vector<GroupDraft> &rest, const f32 restVoxels, const eastl::span<const CutBlock> blocks, const VirtualMeshCutout &cutout ) -> AssembledMesh {
        MKT_BEGIN_PROFILER();

        VirtualMeshTables tables{};
        VirtualMeshDescription counts{};
        u32 levelCount{ GetLevelCount( rest ) };
        f32 voxels{ restVoxels };
        f32 heaviest{};

        // Parts and what their groups are called.
        for ( const auto &block: blocks ) {
            const auto groupCount{ static_cast<u32>( block.mGroups.size() ) };
            levelCount = eastl::max( levelCount, GetLevelCount( block.mGroups ) );

            for ( const auto &place: block.mPlaces ) {
                const auto rows{ glm::transpose( place ) };
                const auto part{ static_cast<u32>( tables.mParts.size() ) };
                tables.mParts.push_back( VirtualPart{
                    .mRows = { rows[0], rows[1], rows[2] },
                    .mFirstIdentity = static_cast<u32>( tables.mOwners.size() ),
                    .mFirstGroup = counts.mBlockGroups,
                } );
                tables.mOwners.insert( tables.mOwners.end(), groupCount, part );
            }

            // The finest voxels fit the block that fills most of the mesh.
            const auto weight{ static_cast<f32>( block.mPlaces.size() ) * block.mVoxelSize };

            if ( weight > heaviest ) {
                heaviest = weight;
                voxels = block.mVoxelSize;
            }

            counts.mBlockGroups += groupCount;
        }

        counts.mPartIdentities = static_cast<u32>( tables.mOwners.size() );

        if ( usize{ counts.mPartIdentities } + rest.size() > kVirtualMaxGroups || tables.mParts.size() > kMostParts ) {
            return {};
        }

        // Voxels for each group that ends.
        VoxelLevels voxelLevels{ voxels };
        usize firstPart{};

        for ( const auto &block: blocks ) {
            const auto isEnd{ FindEnds( block.mGroups ) };

            for ( usize group{}; group < block.mGroups.size(); ++group ) {
                if ( isEnd[group] == 0 ) {
                    continue;
                }

                const auto &record{ block.mGroups[group].mRecord };
                const auto samples{ GetVoxels( block.mGroups[group], block.mVoxelSize, cutout ) };

                for ( usize place{}; place < block.mPlaces.size(); ++place ) {
                    const auto &matrix{ block.mPlaces[place] };
                    const auto scale{ GetScale( matrix ) };
                    auto placed{ samples };
                    PlaceSamples( placed, matrix );
                    voxelLevels.Add( placed, tables.mParts[firstPart + place].mFirstIdentity + static_cast<u32>( group ), PlaceSphere( record, matrix ), record.mError * scale, block.mVoxelSize * scale );
                }
            }

            firstPart += block.mPlaces.size();
        }

        if ( restVoxels > 0.0f ) {
            const auto isEnd{ FindEnds( rest ) };

            for ( usize group{}; group < rest.size(); ++group ) {
                if ( isEnd[group] != 0 ) {
                    const auto &record{ rest[group].mRecord };
                    voxelLevels.Add( GetVoxels( rest[group], restVoxels, cutout ), counts.mPartIdentities + static_cast<u32>( group ), { record.mCenter, record.mRadius }, record.mError, restVoxels );
                }
            }
        }

        const auto firstVoxelGroup{ counts.mPartIdentities + static_cast<u32>( rest.size() ) };
        auto voxelGroups{ voxelLevels.Build( firstVoxelGroup, levelCount ) };

        if ( usize{ firstVoxelGroup } + voxelGroups.size() > kVirtualMaxGroups ) {
            return {};
        }

        // Everything into pages.
        VertexSurvey survey{};
        survey.Add( rest );
        survey.Add( voxelGroups );

        for ( const auto &block: blocks ) {
            survey.Add( block.mGroups );
        }

        auto description{ survey.Describe() };
        description.mPartIdentities = counts.mPartIdentities;
        description.mBlockGroups = counts.mBlockGroups;
        VirtualMeshEncoder encoder{ description };

        for ( const auto &block: blocks ) {
            const auto firstRow{ static_cast<u32>( encoder.mGroups.size() ) };

            for ( const auto &group: block.mGroups ) {
                encoder.Add( group, [firstRow]( const u32 finer ) { return firstRow + finer; } );
            }
        }

        // In the mesh's own clusters a finer group goes by its identity.
        for ( auto group: rest ) {
            for ( auto &cluster: group.mClusters ) {
                cluster.mFinerGroup += cluster.mFinerGroup != kVirtualNoIndex ? counts.mPartIdentities : 0u;
            }

            encoder.Add( group, [&counts]( const u32 finer ) { return finer - counts.mPartIdentities + counts.mBlockGroups; } );
        }

        for ( const auto &group: voxelGroups ) {
            encoder.Add( group, [&]( const u32 finer ) {
                if ( finer >= counts.mPartIdentities ) {
                    return finer - counts.mPartIdentities + counts.mBlockGroups;
                }

                const auto &part{ tables.mParts[tables.mOwners[finer]] };
                return part.mFirstGroup + finer - part.mFirstIdentity;
            } );
        }

        if ( !encoder.mFits ) {
            return {};
        }

        // Trees: over the mesh's own groups, over the parts, and over the groups of each block.
        auto forest{ PlantTrees( eastl::span{ encoder.mGroups }.subspan( counts.mBlockGroups ) ) };

        if ( !tables.mParts.empty() ) {
            eastl::vector<VirtualGroup> leaves{};

            for ( const auto &block: blocks ) {
                for ( const auto &place: block.mPlaces ) {
                    eastl::vector<float4> spheres{};
                    f32 error{};

                    for ( const auto &group: block.mGroups ) {
                        spheres.push_back( PlaceSphere( group.mRecord, place ) );
                        error = eastl::max( error, group.mRecord.mError * GetScale( place ) );
                    }

                    const auto sphere{ MergeSpheres( spheres ) };
                    leaves.push_back( VirtualGroup{ .mCenter = float3{ sphere }, .mRadius = sphere.w, .mError = error } );
                }
            }

            auto parts{ PlantTrees( leaves ) };

            for ( auto &node: parts.mNodes ) {
                if ( node.mGroup != kVirtualNoIndex ) {
                    node.mFirstChild = node.mGroup;
                    node.mGroup = kVirtualNoIndex;
                }
            }

            forest = JoinForests( forest, parts );
        }

        description = encoder.mDescription;
        description.mRootCount = forest.mRootCount;
        description.mDepth = GetDepth( forest );
        u32 blockDepth{};
        tables.mNodes = eastl::move( forest.mNodes );
        usize part{};

        for ( const auto &block: blocks ) {
            const auto firstGroup{ tables.mParts[part].mFirstGroup };
            const auto trees{ PlantTrees( eastl::span{ encoder.mGroups }.subspan( firstGroup, block.mGroups.size() ) ) };

            if ( trees.mNodes.size() > kMostBlockNodes ) {
                return {};
            }

            blockDepth = eastl::max( blockDepth, GetDepth( trees ) );

            for ( usize place{}; place < block.mPlaces.size(); ++place, ++part ) {
                tables.mParts[part].mFirstNode = static_cast<u32>( tables.mNodes.size() );
                tables.mParts[part].mRootCount = trees.mRootCount;
            }

            tables.mNodes.insert( tables.mNodes.end(), trees.mNodes.begin(), trees.mNodes.end() );
        }

        description.mDepth += blockDepth;

        for ( const auto &group: encoder.mGroups ) {
            description.mLevelCount = eastl::max( description.mLevelCount, group.mLevel + 1 );
        }

        const auto countTriangles{ []( const eastl::span<const GroupDraft> groups ) {
            usize triangles{};

            for ( const auto &group: groups ) {
                for ( const auto &cluster: group.mClusters ) {
                    triangles += cluster.mFinerGroup == kVirtualNoIndex ? GetTriangleCount( cluster ) : 0;
                }
            }

            return triangles;
        } };
        auto triangles{ countTriangles( rest ) };

        for ( const auto &block: blocks ) {
            triangles += countTriangles( block.mGroups ) * block.mPlaces.size();
        }

        description.mTriangleCount = static_cast<u32>( eastl::min<usize>( triangles, eastl::numeric_limits<u32>::max() ) );
        tables.mLinks = encoder.GetLinks();
        tables.mGroups = eastl::move( encoder.mGroups );
        return AssembledMesh{
            .mMesh = core::Ref<VirtualMesh>::New( description, eastl::move( tables ), eastl::move( encoder.mPages ) ),
            .mVoxels = eastl::move( voxelGroups ),
        };
    }

    /** Calls @p function with the clusters that are drawn where @p error is allowed. */
    template<typename Function>
    static auto VisitCut( const eastl::span<const GroupDraft> groups, const f32 error, const Function &function ) -> void {
        for ( const auto &group: groups ) {
            if ( group.mRecord.mError <= error ) {
                continue;
            }

            for ( const auto &cluster: group.mClusters ) {
                if ( cluster.mFinerGroup == kVirtualNoIndex || groups[cluster.mFinerGroup].mRecord.mError <= error ) {
                    function( cluster );
                }
            }
        }
    }

    /** Clusters as part of an ordinary mesh. */
    class ClusterAppender {
    public:
        ClusterAppender( const float4x4 &place, BuiltVirtualMesh &assembly )
            : mPlace{ place },
              mNormalPlace{ glm::transpose( glm::inverse( float3x3{ place } ) ) },
              mIsMirrored{ glm::determinant( float3x3{ place } ) < 0.0f },
              mAssembly{ assembly } {
        }

        auto operator()( const ClusterDraft &cluster ) const -> void {
            const auto first{ static_cast<u32>( mAssembly.mVertices.size() ) };

            for ( const auto &vertex: cluster.mVertices ) {
                const auto normal{ mNormalPlace * vertex.mNormal };
                auto &added{ mAssembly.mVertices.emplace_back() };
                added.mPosition = float3{ mPlace * float4{ vertex.mPosition, 1.0f } };
                added.mNormals = glm::dot( normal, normal ) > 0.0f ? glm::normalize( normal ) : vertex.mNormal;
                added.mColors = vertex.mColor;
                added.mUv0 = vertex.mUv0;
                added.mUv1 = vertex.mUv1;
            }

            // A mirroring place turns triangles over: two corners are swapped to face them back.
            for ( usize corner{}; corner < cluster.mTriangles.size(); corner += kCorners ) {
                mAssembly.mIndices.push_back( first + cluster.mTriangles[corner] );
                mAssembly.mIndices.push_back( first + cluster.mTriangles[corner + ( mIsMirrored ? 2 : 1 )] );
                mAssembly.mIndices.push_back( first + cluster.mTriangles[corner + ( mIsMirrored ? 1 : 2 )] );
            }
        }

    private:
        float4x4 mPlace{};
        float3x3 mNormalPlace{};
        bool mIsMirrored{};
        BuiltVirtualMesh &mAssembly;
    };

    /**
     * Makes an ordinary mesh coarser than its clusters get: vertices that lie close together become one, so thin parts
     * melt together but the surface stays closed. False when nothing would be left of it.
     */
    MKT_NODISCARD static auto Coarsen( BuiltVirtualMesh &mesh, const usize most ) -> bool {
        MKT_BEGIN_PROFILER();

        eastl::vector<u32> indices( mesh.mIndices.size() );
        const auto count{ meshopt_simplifySloppy( indices.data(), mesh.mIndices.data(), mesh.mIndices.size(), &mesh.mVertices.front().mPosition.x, mesh.mVertices.size(), sizeof( mesh.mVertices[0] ),
            nullptr, most * kCorners, FLT_MAX, nullptr ) };

        if ( count == 0 ) {
            return false;
        }

        indices.resize( count );
        mesh.mIndices = eastl::move( indices );
        return true;
    }

    // The ordinary version: as little lighter as it takes for @p most triangles.
    static auto Lighten( const eastl::vector<GroupDraft> &rest, const f32 restVoxels, const eastl::span<const CutBlock> blocks, const eastl::span<const GroupDraft> voxels, const usize most, const bool isSolid, BuiltVirtualMesh &assembly ) -> void {
        MKT_BEGIN_PROFILER();

        // Never past where voxels take over, or nothing would be left.
        const auto getAllowed{ []( const f32 error, const f32 voxels ) {
            return voxels > 0.0f ? eastl::min( error, voxels * kBeforeVoxels ) : error;
        } };
        const auto count{ [&]( const f32 error ) {
            usize triangles{};
            VisitCut( rest, getAllowed( error, restVoxels ), [&]( const ClusterDraft &cluster ) { triangles += GetTriangleCount( cluster ); } );

            for ( const auto &block: blocks ) {
                VisitCut( block.mGroups, getAllowed( error, block.mVoxelSize ), [&]( const ClusterDraft &cluster ) {
                    triangles += GetTriangleCount( cluster ) * block.mPlaces.size();
                } );
            }

            return triangles;
        } };
        auto smallest{ FLT_MAX };
        f32 largest{};

        const auto addErrors{ [&]( const eastl::span<const GroupDraft> groups ) {
            for ( const auto &group: groups ) {
                smallest = eastl::min( smallest, group.mRecord.mError > 0.0f ? group.mRecord.mError : FLT_MAX );
                largest = eastl::max( largest, IsLast( group ) ? 0.0f : group.mRecord.mError );
            }
        } };
        addErrors( rest );

        for ( const auto &block: blocks ) {
            addErrors( block.mGroups );
        }

        f32 error{};
        auto triangles{ count( error ) };

        while ( triangles > most && error < largest ) {
            error = eastl::max( error * kLighterGrowth, smallest );
            triangles = count( error );
        }

        const ClusterAppender append{ float4x4{ 1.0f }, assembly };

        if ( triangles <= most ) {
            VisitCut( rest, getAllowed( error, restVoxels ), append );

            for ( const auto &block: blocks ) {
                for ( const auto &place: block.mPlaces ) {
                    VisitCut( block.mGroups, getAllowed( error, block.mVoxelSize ), ClusterAppender{ place, assembly } );
                }
            }

            return;
        }

        // Voxels are loose triangles: fine for leaves, but anything solid would be full of holes up close.
        if ( isSolid ) {
            BuiltVirtualMesh solid{};
            VisitCut( rest, getAllowed( largest, restVoxels ), ClusterAppender{ float4x4{ 1.0f }, solid } );

            if ( !solid.mIndices.empty() && Coarsen( solid, most ) ) {
                assembly.mVertices = eastl::move( solid.mVertices );
                assembly.mIndices = eastl::move( solid.mIndices );
                return;
            }
        }

        // Every level of voxels is the whole mesh, but for a rest that never turns into any.
        if ( restVoxels <= 0.0f ) {
            VisitCut( rest, error, append );
        }

        eastl::vector<usize> sizes( GetLevelCount( voxels ) );

        for ( const auto &group: voxels ) {
            for ( const auto &cluster: group.mClusters ) {
                sizes[group.mRecord.mLevel] += GetTriangleCount( cluster );
            }
        }

        const auto level{ eastl::find_if( sizes.begin(), sizes.end(), [most]( const usize size ) { return size != 0 && size <= most; } ) - sizes.begin() };

        for ( const auto &group: voxels ) {
            if ( group.mRecord.mLevel == static_cast<u32>( level ) ) {
                eastl::for_each( group.mClusters.begin(), group.mClusters.end(), append );
            }
        }
    }

    auto BuildVirtualMesh( const VirtualMeshGeometry &geometry, const VirtualMeshCutout &cutout, const usize ordinaryTriangles ) -> BuiltVirtualMesh {
        MKT_BEGIN_PROFILER();

        if ( geometry.mIndices.size() < kVirtualFewestTriangles * kCorners ) {
            return {};
        }

        auto groups{ CutGroups( geometry, cutout.mIsCutout ) };

        if ( groups.empty() ) {
            return {};
        }

        const auto voxels{ EndInVoxels( groups, cutout, eastl::nullopt ) };
        const auto assembled{ Assemble( groups, voxels, {}, cutout ) };
        BuiltVirtualMesh built{ .mMesh = assembled.mMesh };

        if ( built.mMesh && ordinaryTriangles != 0 ) {
            Lighten( groups, voxels, {}, assembled.mVoxels, ordinaryTriangles, !cutout.mIsCutout, built );
        }

        return built;
    }

    auto BuildVirtualAssembly( const VirtualMeshGeometry &rest, const eastl::span<const VirtualBlock> blocks, const VirtualMeshCutout &cutout, const usize ordinaryTriangles ) -> BuiltVirtualMesh {
        MKT_BEGIN_PROFILER();

        auto restGroups{ CutGroups( rest, cutout.mIsCutout ) };
        const auto restVoxels{ restGroups.empty() ? 0.0f : EndInVoxels( restGroups, cutout, eastl::nullopt ) };
        eastl::vector<CutBlock> cuts{};

        for ( const auto &block: blocks ) {
            // All vertices share a grid, so a block has to be about as large as its parts.
            const auto scale{ GetScale( block.mPlaces.front() ) };
            eastl::vector<float3> positions( block.mGeometry.mVertexCount );

            for ( usize vertex{}; vertex < positions.size(); ++vertex ) {
                positions[vertex] = block.mGeometry.mPositions.Get( vertex ) * scale;
            }

            auto geometry{ block.mGeometry };
            geometry.mPositions = positions;
            CutBlock cut{ .mGroups = CutGroups( geometry, cutout.mIsCutout ) };

            if ( cut.mGroups.empty() ) {
                return {};
            }

            for ( const auto &place: block.mPlaces ) {
                cut.mPlaces.push_back( glm::scale( place, float3{ 1.0f / scale } ) );
            }

            cut.mVoxelSize = EndInVoxels( cut.mGroups, cutout, kMostVoxels / ( blocks.size() * block.mPlaces.size() ) );

            if ( !( cut.mVoxelSize > 0.0f ) ) {
                return {};
            }

            cuts.push_back( eastl::move( cut ) );
        }

        const auto assembled{ Assemble( restGroups, restVoxels, cuts, cutout ) };

        if ( !assembled.mMesh || assembled.mMesh->GetDescription().mTriangleCount < kVirtualFewestTriangles ) {
            return {};
        }

        BuiltVirtualMesh assembly{ .mMesh = assembled.mMesh };
        Lighten( restGroups, restVoxels, cuts, assembled.mVoxels, ordinaryTriangles, false, assembly );
        return assembly;
    }

}// namespace mikoto::graphics
