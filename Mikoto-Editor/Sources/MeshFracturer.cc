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
#include <memory>
#include <random>
#include <string_view>

#include <ankerl/unordered_dense.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/numeric.h>
#include <EASTL/numeric_limits.h>
#include <EASTL/optional.h>
#include <EASTL/sort.h>
#include <EASTL/utility.h>

#include <NvBlastGlobals.h>
#include <NvBlastTypes.h>

#include <NvBlastExtAuthoring.h>
#include <NvBlastExtAuthoringBondGenerator.h>
#include <NvBlastExtAuthoringConvexMeshBuilder.h>
#include <NvBlastExtAuthoringCutout.h>
#include <NvBlastExtAuthoringFractureTool.h>
#include <NvBlastExtAuthoringMesh.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/noise.hpp>

#include <Application/MeshFracturer.hh>

#include <Core/Profiler.hh>

namespace mikoto::editor {

    using namespace core;

    namespace blast = Nv::Blast;

    // Blast's number for new faces; the slots of a mesh are far below.
    static constexpr i32 kInsideNumber{ 1'000'000 };

    // Points of a mesh closer than this are one, in metres.
    static constexpr f32 kWeldDistance{ 1.0e-4f };

    // Collision shapes are this much smaller than their piece, so that neighbours don't push each other apart.
    static constexpr f32 kHullGap{ 0.002f };
    static constexpr f32 kMostHullShrink{ 0.05f };

    // Shapes with more points cost more, and nobody sees the difference.
    static constexpr u32 kHullDirections{ 64 };

    // Pieces of different meshes hold together over gaps up to this, in metres.
    static constexpr f32 kPartGap{ 0.01f };

    // Rough faces are cut into triangles until their sides are this share of a bump.
    static constexpr f32 kRoughnessDetail{ 0.35f };
    static constexpr u32 kMostSubdivisions{ 6 };

    static constexpr f32 kSmallestVolume{ 1.0e-9f };

    template<typename Type>
    struct Releaser {
        auto operator()( Type *object ) const -> void { object->release(); }
    };

    template<typename Type>
    using Owned = std::unique_ptr<Type, Releaser<Type>>;

    static auto ToBlast( const float3 &value ) -> NvcVec3 {
        return { value.x, value.y, value.z };
    }

    static auto FromBlast( const NvcVec3 &value ) -> float3 {
        return { value.x, value.y, value.z };
    }

    class Randomness final : public blast::RandomGeneratorBase {
    public:
        explicit Randomness( const u32 seed )
            : mGenerator{ seed } {
        }

        auto getRandomValue() -> float override {
            // The same on every compiler, unlike std::uniform_real_distribution.
            constexpr f32 kRange{ 1.0f / 4'294'967'296.0f };
            return glm::min( static_cast<f32>( mGenerator() ) * kRange, 1.0f );
        }

        auto seed( const int32_t value ) -> void override {
            mGenerator.seed( static_cast<u32>( value ) );
        }

        /** From -1 to 1. */
        auto GetSigned() -> f32 {
            return getRandomValue() * 2.0f - 1.0f;
        }

    private:
        std::mt19937 mGenerator{};
    };

    /** The points that stick out farthest, seen from many directions. */
    static auto FindCorners( const eastl::span<const float3> points ) -> eastl::vector<float3> {
        eastl::vector<u32> corners{};

        for ( u32 index{}; index < kHullDirections; ++index ) {
            // Directions spread evenly over a ball: https://extremelearning.com.au/how-to-evenly-distribute-points-on-a-sphere-more-effectively-than-the-canonical-fibonacci-lattice/
            const auto height{ 1.0f - 2.0f * ( static_cast<f32>( index ) + 0.5f ) / static_cast<f32>( kHullDirections ) };
            const auto around{ std::sqrt( glm::max( 1.0f - height * height, 0.0f ) ) };
            const auto angle{ 2.0f * glm::pi<f32>() * static_cast<f32>( index ) / glm::golden_ratio<f32>() };
            const float3 direction{ around * std::cos( angle ), height, around * std::sin( angle ) };
            const auto farthest{ eastl::max_element( points.begin(), points.end(), [&direction]( const float3 &a, const float3 &b ) {
                return glm::dot( a, direction ) < glm::dot( b, direction );
            } ) };
            corners.push_back( static_cast<u32>( farthest - points.begin() ) );
        }

        eastl::sort( corners.begin(), corners.end() );
        corners.erase( eastl::unique( corners.begin(), corners.end() ), corners.end() );
        eastl::vector<float3> result{};

        for ( const auto corner: corners ) {
            result.push_back( points[corner] );
        }

        return result;
    }

    /** Blast wants to be given a way to build shapes. The physics engine makes them from points, so points are all there is. */
    class PointHullBuilder final : public blast::ConvexMeshBuilder {
    public:
        auto release() -> void override {}

        auto buildCollisionGeometry( const uint32_t count, const NvcVec3 *vertices ) -> blast::CollisionHull * override {
            eastl::vector<float3> points{};

            for ( u32 index{}; index < count; ++index ) {
                points.push_back( FromBlast( vertices[index] ) );
            }

            const auto corners{ FindCorners( points ) };
            auto *hull{ new blast::CollisionHull{} };
            hull->pointsCount = static_cast<u32>( corners.size() );
            hull->points = new NvcVec3[corners.size()];
            eastl::transform( corners.begin(), corners.end(), hull->points, &ToBlast );
            return hull;
        }

        auto releaseCollisionHull( blast::CollisionHull *hull ) const -> void override {
            delete[] hull->points;
            delete hull;
        }
    };

    // ---------------------------------------------------------------- Before the cuts

    struct Corner {
        i32 mX{};
        i32 mY{};
        i32 mZ{};

        MKT_NODISCARD auto operator==( const Corner & ) const -> bool = default;
    };

    struct CornerHash {
        using is_avalanching = void;

        auto operator()( const Corner &corner ) const -> u64 {
            const auto first{ static_cast<u64>( static_cast<u32>( corner.mX ) ) << 32u | static_cast<u32>( corner.mY ) };
            return ankerl::unordered_dense::hash<u64>{}( ankerl::unordered_dense::hash<u64>{}( first ) ^ static_cast<u32>( corner.mZ ) );
        }
    };

    /** The number of the place each vertex is in; vertices that differ in their normal share one. */
    static auto Weld( const eastl::vector<asset::FractureVertex> &vertices, u32 &count ) -> eastl::vector<u32> {
        ankerl::unordered_dense::map<Corner, u32, CornerHash> places{};
        eastl::vector<u32> result{};
        result.reserve( vertices.size() );

        for ( const auto &vertex: vertices ) {
            const auto cell{ glm::round( vertex.mPosition / kWeldDistance ) };
            const Corner key{ static_cast<i32>( cell.x ), static_cast<i32>( cell.y ), static_cast<i32>( cell.z ) };
            result.push_back( places.try_emplace( key, static_cast<u32>( places.size() ) ).first->second );
        }

        count = static_cast<u32>( places.size() );
        return result;
    }

    static auto MakeEdge( const u32 a, const u32 b ) -> u64 {
        return static_cast<u64>( glm::min( a, b ) ) << 32u | glm::max( a, b );
    }

    /** Makes a surface solid: its back at a distance, and sides along its open edges. */
    static auto Thicken( FractureSource &source, const f32 thickness ) -> void {
        u32 placeCount{};
        const auto places{ Weld( source.mVertices, placeCount ) };
        eastl::vector<float3> normals( placeCount );

        for ( usize index{}; index < source.mVertices.size(); ++index ) {
            normals[places[index]] += source.mVertices[index].mNormal;
        }

        ankerl::unordered_dense::map<u64, u32> edges{};

        for ( usize index{}; index < source.mIndices.size(); index += 3 ) {
            for ( usize side{}; side < 3; ++side ) {
                ++edges[MakeEdge( places[source.mIndices[index + side]], places[source.mIndices[index + ( side + 1 ) % 3]] )];
            }
        }

        const auto vertexCount{ static_cast<u32>( source.mVertices.size() ) };
        const auto indexCount{ source.mIndices.size() };

        for ( u32 index{}; index < vertexCount; ++index ) {
            auto vertex{ source.mVertices[index] };
            const auto &normal{ normals[places[index]] };
            const auto length{ glm::length( normal ) };
            vertex.mPosition -= ( length > 0.0f ? normal / length : vertex.mNormal ) * thickness;
            vertex.mNormal = -vertex.mNormal;
            source.mVertices.push_back( vertex );
        }

        for ( usize index{}; index < indexCount; index += 3 ) {
            const uint3 triangle{ source.mIndices[index], source.mIndices[index + 1], source.mIndices[index + 2] };

            for ( const auto corner: { triangle.z, triangle.y, triangle.x } ) {
                source.mIndices.push_back( corner + vertexCount );
            }

            for ( usize side{}; side < 3; ++side ) {
                const auto a{ source.mIndices[index + side] };
                const auto b{ source.mIndices[index + ( side + 1 ) % 3] };

                if ( edges[MakeEdge( places[a], places[b] )] != 1 ) {
                    continue;
                }

                // Four corners of their own: the side faces away from both.
                const auto first{ static_cast<u32>( source.mVertices.size() ) };
                eastl::array<asset::FractureVertex, 4> corners{ source.mVertices[a], source.mVertices[b], source.mVertices[b + vertexCount], source.mVertices[a + vertexCount] };
                const auto normal{ glm::normalize( glm::cross( corners[2].mPosition - corners[0].mPosition, corners[1].mPosition - corners[0].mPosition ) ) };

                for ( auto &corner: corners ) {
                    corner.mNormal = normal;
                    source.mVertices.push_back( corner );
                }

                for ( const auto corner: { 0u, 2u, 1u, 0u, 3u, 2u } ) {
                    source.mIndices.push_back( first + corner );
                }
            }
        }
    }

    /** The parts of a mesh that don't touch each other. */
    static auto SplitParts( const FractureSource &source ) -> eastl::vector<FractureSource> {
        u32 placeCount{};
        const auto places{ Weld( source.mVertices, placeCount ) };
        eastl::vector<u32> parents( placeCount );
        eastl::iota( parents.begin(), parents.end(), 0u );

        const auto find{ [&parents]( u32 place ) {
            while ( parents[place] != place ) {
                parents[place] = parents[parents[place]];
                place = parents[place];
            }

            return place;
        } };

        for ( usize index{}; index < source.mIndices.size(); index += 3 ) {
            const auto first{ find( places[source.mIndices[index]] ) };
            parents[find( places[source.mIndices[index + 1]] )] = first;
            parents[find( places[source.mIndices[index + 2]] )] = first;
        }

        ankerl::unordered_dense::map<u32, u32> numbers{};
        eastl::vector<FractureSource> parts{};
        eastl::vector<u32> moved( source.mVertices.size(), eastl::numeric_limits<u32>::max() );

        for ( const auto index: source.mIndices ) {
            const auto number{ numbers.try_emplace( find( places[index] ), static_cast<u32>( numbers.size() ) ).first->second };

            if ( number == parts.size() ) {
                parts.push_back( FractureSource{ .mMaterial = source.mMaterial, .mName = source.mName } );
            }

            auto &part{ parts[number] };

            if ( moved[index] == eastl::numeric_limits<u32>::max() ) {
                moved[index] = static_cast<u32>( part.mVertices.size() );
                part.mVertices.push_back( source.mVertices[index] );
            }

            part.mIndices.push_back( moved[index] );
        }

        return parts;
    }

    static auto MakeMesh( const FractureSource &source ) -> Owned<blast::Mesh> {
        eastl::vector<blast::Vertex> vertices{};
        vertices.reserve( source.mVertices.size() );

        for ( const auto &vertex: source.mVertices ) {
            vertices.emplace_back( ToBlast( vertex.mPosition ), ToBlast( vertex.mNormal ), NvcVec2{ vertex.mUv.x, vertex.mUv.y } );
        }

        auto indices{ source.mIndices };
        eastl::vector<i32> materials( indices.size() / 3, static_cast<i32>( source.mMaterial ) );
        return Owned<blast::Mesh>{ NvBlastExtAuthoringCreateMeshOnlyTriangles( vertices.data(), static_cast<u32>( vertices.size() ), indices.data(),
            static_cast<u32>( indices.size() ), materials.data(), sizeof( i32 ) ) };
    }

    // ---------------------------------------------------------------- Cuts

    /** The rounds of cuts on Blast's tree of pieces. */
    class Cutter final {
    public:
        Cutter( blast::FractureTool &tool, const u32 seed )
            : mTool{ tool },
              mRandom{ seed } {
            for ( const auto chunk: GetLeaves() ) {
                mPaths[chunk].push_back( chunk );
            }
        }

        auto Cut( const FractureCut &cut, const FracturePicture *picture ) -> void {
            for ( const auto chunk: FindChunks( cut ) ) {
                switch ( cut.mPattern ) {
                    case FracturePattern::eEven:
                    case FracturePattern::eClusters:
                    case FracturePattern::eLine:
                    case FracturePattern::eImpact:
                        CutCells( chunk, cut );
                        break;
                    case FracturePattern::eSlices:
                        CutSlices( chunk, cut );
                        break;
                    case FracturePattern::eBricks:
                        CutBricks( chunk, cut );
                        break;
                    case FracturePattern::ePicture:
                        CutPicture( chunk, cut, picture );
                        break;
                    case FracturePattern::eCount:
                        break;
                }
            }

            // Each piece came from one of the pieces before this round, if only from itself.
            auto before{ eastl::exchange( mPaths, {} ) };

            for ( const auto chunk: GetLeaves() ) {
                auto ancestor{ chunk };

                while ( !before.contains( ancestor ) ) {
                    ancestor = GetParent( ancestor );
                }

                auto path{ before[ancestor] };
                path.push_back( chunk );
                mPaths[chunk] = eastl::move( path );
            }
        }

        /** The mesh a piece came from, and what it was a part of after each round. */
        MKT_NODISCARD auto GetPath( const i32 chunk ) const -> const eastl::vector<i32> & { return mPaths.at( chunk ); }

        MKT_NODISCARD auto GetFailures() const -> u32 { return mFailures; }

    private:
        struct Box {
            float3 mMinimum{};
            float3 mMaximum{};
        };

        MKT_NODISCARD auto GetMesh( const i32 chunk ) const -> Owned<blast::Mesh> {
            return Owned<blast::Mesh>{ mTool.createChunkMesh( mTool.getChunkInfoIndex( chunk ) ) };
        }

        MKT_NODISCARD auto GetBox( const i32 chunk ) const -> Box {
            const auto &info{ mTool.getChunkInfo( mTool.getChunkInfoIndex( chunk ) ) };
            const auto &box{ info.getMesh()->getBoundingBox() };
            const auto &place{ info.getTmToWorld() };
            return { .mMinimum = FromBlast( place.transformPos( box.minimum ) ), .mMaximum = FromBlast( place.transformPos( box.maximum ) ) };
        }

        MKT_NODISCARD auto FindChunks( const FractureCut &cut ) const -> eastl::vector<i32> {
            eastl::vector<i32> chunks{};

            for ( const auto chunk: GetLeaves() ) {
                const auto &info{ mTool.getChunkInfo( mTool.getChunkInfoIndex( chunk ) ) };
                const auto box{ GetBox( chunk ) };
                const auto scale{ info.getTmToWorld().s };
                NvcVec3 center{};
                const auto volume{ std::abs( info.getMesh()->getMeshVolumeAndCentroid( center ) ) * scale * scale * scale };

                if ( volume >= cut.mSmallest && ( cut.mReach <= 0.0f || glm::distance( cut.mCenter, glm::clamp( cut.mCenter, box.mMinimum, box.mMaximum ) ) <= cut.mReach ) ) {
                    chunks.push_back( chunk );
                }
            }

            return chunks;
        }

        auto CutCells( const i32 chunk, const FractureCut &cut ) -> void {
            const auto mesh{ GetMesh( chunk ) };

            if ( !mesh ) {
                ++mFailures;
                return;
            }

            const Owned<blast::VoronoiSitesGenerator> generator{ NvBlastExtAuthoringCreateVoronoiSitesGenerator( mesh.get(), &mRandom ) };

            switch ( cut.mPattern ) {
                case FracturePattern::eClusters:
                    generator->uniformlyGenerateSitesInMesh( cut.mClusters );
                    generator->clusteredSitesGeneration( cut.mClusters, cut.mPieces, cut.mRadius );
                    break;
                case FracturePattern::eLine:
                    for ( u32 index{}; index < cut.mPieces; ++index ) {
                        const float3 aside{ mRandom.GetSigned(), mRandom.GetSigned(), mRandom.GetSigned() };
                        generator->addSite( ToBlast( glm::mix( cut.mPoint, cut.mEnd, mRandom.getRandomValue() ) + aside * cut.mRadius ) );
                    }

                    break;
                case FracturePattern::eImpact:
                    generator->addSite( ToBlast( cut.mPoint ) );
                    generator->radialPattern( ToBlast( cut.mPoint ), ToBlast( cut.mNormal ), cut.mRadius, static_cast<i32>( cut.mSpokes ), static_cast<i32>( cut.mRings ),
                        glm::pi<f32>() / static_cast<f32>( glm::max( cut.mSpokes, 1u ) ), cut.mUnevenness );
                    break;
                default:
                    generator->uniformlyGenerateSitesInMesh( cut.mPieces );
                    break;
            }

            const NvcVec3 *sites{};
            const auto count{ generator->getVoronoiSites( sites ) };

            if ( count < 2 ) {
                return;
            }

            // One site is one piece; the sites of an impact may lie outside a thin pane, and still split it.
            const auto stretch{ glm::max( cut.mStretch, float3{ 0.01f } ) };
            const auto result{ stretch == float3{ 1.0f } ? mTool.voronoiFracturing( static_cast<u32>( chunk ), count, sites, false )
                                                         : mTool.voronoiFracturing( static_cast<u32>( chunk ), count, sites, ToBlast( stretch ), NvcQuat{ 0.0f, 0.0f, 0.0f, 1.0f }, false ) };
            mFailures += result == 0 ? 0 : 1;
        }

        MKT_NODISCARD auto GetParent( const i32 chunk ) const -> i32 {
            return mTool.getChunkInfo( mTool.getChunkInfoIndex( chunk ) ).parentChunkId;
        }

        /** The smallest pieces: all of them, or those of a chunk. */
        MKT_NODISCARD auto GetLeaves( const eastl::optional<i32> chunk = {} ) const -> eastl::vector<i32> {
            eastl::vector<i32> leaves{};

            for ( u32 index{}; index < mTool.getChunkCount(); ++index ) {
                const auto &info{ mTool.getChunkInfo( static_cast<i32>( index ) ) };

                if ( !info.isLeaf || !info.getMesh() ) {
                    continue;
                }

                auto ancestor{ info.chunkId };

                while ( chunk && ancestor >= 0 && ancestor != *chunk ) {
                    ancestor = GetParent( ancestor );
                }

                if ( ancestor >= 0 ) {
                    leaves.push_back( info.chunkId );
                }
            }

            return leaves;
        }

        /** Cuts everything a chunk consists of by now along a plane. */
        auto CutPlane( const i32 chunk, const float3 &normal, const float3 &point, const Box &inside ) -> void {
            for ( const auto leaf: GetLeaves( chunk ) ) {
                const auto box{ GetBox( leaf ) };
                const auto center{ ( box.mMinimum + box.mMaximum ) * 0.5f };
                const auto reach{ glm::dot( glm::abs( normal ), ( box.mMaximum - box.mMinimum ) * 0.5f ) };

                if ( glm::any( glm::lessThan( center, inside.mMinimum ) ) || glm::any( glm::greaterThan( center, inside.mMaximum ) ) ||
                     std::abs( glm::dot( normal, center - point ) ) >= reach - kWeldDistance ) {
                    continue;
                }

                // Two cells, one on each side: their border is the plane.
                const auto nearest{ center - normal * glm::dot( normal, center - point ) };
                const eastl::array<NvcVec3, 2> sites{ ToBlast( nearest - normal * reach ), ToBlast( nearest + normal * reach ) };
                const auto result{ mTool.voronoiFracturing( static_cast<u32>( leaf ), static_cast<u32>( sites.size() ), sites.data(), false ) };
                mFailures += result == 0 ? 0 : 1;
            }
        }

        auto CutSlices( const i32 chunk, const FractureCut &cut ) -> void {
            const auto box{ GetBox( chunk ) };

            for ( i32 axis{}; axis < 3; ++axis ) {
                const auto distance{ ( box.mMaximum[axis] - box.mMinimum[axis] ) / static_cast<f32>( cut.mSlices[axis] + 1 ) };

                for ( u32 index{ 1 }; index <= cut.mSlices[axis]; ++index ) {
                    constexpr f32 kMostTurn{ 0.3f };
                    float3 normal{ mRandom.GetSigned(), mRandom.GetSigned(), mRandom.GetSigned() };
                    normal *= cut.mUnevenness * kMostTurn;
                    normal[axis] = 1.0f;
                    auto point{ ( box.mMinimum + box.mMaximum ) * 0.5f };
                    point[axis] = box.mMinimum[axis] + distance * ( static_cast<f32>( index ) + mRandom.GetSigned() * cut.mUnevenness * 0.5f );
                    CutPlane( chunk, glm::normalize( normal ), point, box );
                }
            }
        }

        // Rows from the bottom up; every second one is shifted by half a brick.
        auto CutBricks( const i32 chunk, const FractureCut &cut ) -> void {
            const auto box{ GetBox( chunk ) };
            const auto size{ box.mMaximum - box.mMinimum };
            const i32 along{ size.x >= size.z ? 0 : 2 };
            const i32 across{ 2 - along };
            const auto brick{ glm::max( cut.mBrick, float3{ 0.01f } ) };
            const auto getDirection{ []( const i32 axis ) {
                float3 direction{};
                direction[axis] = 1.0f;
                return direction;
            } };
            const auto cutEvery{ [&]( const Box &inside, const i32 axis, const f32 step, const f32 shift ) {
                // Less than this share of a brick stays with its neighbour.
                constexpr f32 kLeast{ 0.2f };

                for ( auto place{ box.mMinimum[axis] + ( shift > 0.0f ? shift : step ) }; place < box.mMaximum[axis] - step * kLeast; place += step ) {
                    auto point{ ( inside.mMinimum + inside.mMaximum ) * 0.5f };
                    point[axis] = place + mRandom.GetSigned() * cut.mUnevenness * step * 0.1f;
                    CutPlane( chunk, getDirection( axis ), point, inside );
                }
            } };

            cutEvery( box, 1, brick.y, 0.0f );
            u32 row{};

            for ( auto bottom{ box.mMinimum.y }; bottom < box.mMaximum.y; bottom += brick.y ) {
                auto inside{ box };
                inside.mMinimum.y = bottom;
                inside.mMaximum.y = bottom + brick.y;
                cutEvery( inside, along, brick.x, row % 2 == 0 ? 0.0f : brick.x * 0.5f );
                ++row;
            }

            cutEvery( box, across, brick.z, 0.0f );
        }

        auto CutPicture( const i32 chunk, const FractureCut &cut, const FracturePicture *picture ) -> void {
            if ( !picture || picture->mPixels.empty() ) {
                ++mFailures;
                return;
            }

            // Blast follows bright lines between dark areas when they are the edges of areas: three bytes per pixel.
            constexpr f32 kPrecision{ 0.001f };
            constexpr f32 kSnap{ 1.0f };
            const Owned<blast::CutoutSet> cutouts{ NvBlastExtAuthoringCreateCutoutSet() };
            NvBlastExtAuthoringBuildCutoutSet( *cutouts, picture->mPixels.data(), picture->mWidth, picture->mHeight, kPrecision, kSnap, false, true );

            const auto box{ GetBox( chunk ) };
            const auto normal{ glm::normalize( cut.mNormal ) };
            const auto up{ std::abs( normal.y ) < 0.9f ? float3{ 0.0f, 1.0f, 0.0f } : float3{ 0.0f, 0.0f, -1.0f } };
            const auto right{ glm::normalize( glm::cross( up, normal ) ) };
            const auto turn{ glm::quat_cast( float3x3{ right, glm::cross( normal, right ), normal } ) };
            const auto center{ ( box.mMinimum + box.mMaximum ) * 0.5f };
            const auto size{ box.mMaximum - box.mMinimum };
            const float2 whole{ glm::dot( glm::abs( right ), size ), glm::dot( glm::abs( glm::cross( normal, right ) ), size ) };
            const auto ratio{ static_cast<f32>( picture->mHeight ) / static_cast<f32>( picture->mWidth ) };
            const auto scale{ cut.mPictureSize > 0.0f ? float2{ cut.mPictureSize, cut.mPictureSize * ratio } : whole };

            blast::CutoutConfiguration settings{};
            settings.cutoutSet = cutouts.get();
            settings.transform = { NvcQuat{ turn.x, turn.y, turn.z, turn.w }, ToBlast( cut.mPictureSize > 0.0f ? cut.mPoint : center ) };
            settings.scale = { scale.x, scale.y };
            settings.isRelativeTransform = false;
            mFailures += mTool.cutout( static_cast<u32>( chunk ), settings, false, &mRandom ) == 0 ? 0 : 1;
        }

    private:
        blast::FractureTool &mTool;
        Randomness mRandom;
        ankerl::unordered_dense::map<i32, eastl::vector<i32>> mPaths{}; /**< by leaf */
        u32 mFailures{};
    };

    // ---------------------------------------------------------------- After the cuts

    struct PieceTriangle {
        eastl::array<asset::FractureVertex, 3> mCorners{};
        i32 mMaterial{};
        i32 mCut{}; /**< which cut made it; 0 outside */
    };

    struct Piece {
        eastl::vector<PieceTriangle> mTriangles{};
        eastl::vector<eastl::vector<float3>> mHulls{};
        eastl::array<u32, asset::kMaxFractureLevels> mClusters{};
        float3 mCenter{};
        f32 mVolume{};
        u32 mRoot{};
    };

    static auto MeasurePiece( Piece &piece ) -> void {
        // Tetrahedra from one point of the piece to each triangle.
        const auto origin{ piece.mTriangles.front().mCorners[0].mPosition };
        f64 volume{};
        double3 center{};

        for ( const auto &triangle: piece.mTriangles ) {
            const double3 a{ triangle.mCorners[0].mPosition - origin };
            const double3 b{ triangle.mCorners[1].mPosition - origin };
            const double3 c{ triangle.mCorners[2].mPosition - origin };
            const auto part{ glm::dot( a, glm::cross( b, c ) ) / 6.0 };
            volume += part;
            center += ( a + b + c ) * part * 0.25;
        }

        piece.mVolume = static_cast<f32>( std::abs( volume ) );

        if ( piece.mVolume > kSmallestVolume ) {
            piece.mCenter = origin + float3{ center / volume };
        }
    }

    /** The inside of things has no picture coordinates: they come from the side a face looks to. */
    static auto MapInside( PieceTriangle &triangle, const f32 scale ) -> void {
        auto &corners{ triangle.mCorners };
        const auto facing{ glm::abs( glm::cross( corners[1].mPosition - corners[0].mPosition, corners[2].mPosition - corners[0].mPosition ) ) };
        const bool isX{ facing.x >= facing.y && facing.x >= facing.z };
        const bool isY{ !isX && facing.y >= facing.z };

        for ( auto &corner: corners ) {
            const auto &place{ corner.mPosition };
            corner.mUv = ( isX ? float2{ place.z, -place.y } : isY ? float2{ place.x, place.z } : float2{ place.x, -place.y } ) * scale;
        }
    }

    /**
     * Moves the inside faces up and down. How far depends on the place alone, so both sides of a cut still fit; where
     * they meet the outside nothing moves.
     */
    static auto Roughen( Piece &piece, const f32 amplitude, const f32 size ) -> void {
        const auto getKey{ []( const float3 &position ) {
            const auto cell{ glm::round( position / kWeldDistance ) };
            return Corner{ static_cast<i32>( cell.x ), static_cast<i32>( cell.y ), static_cast<i32>( cell.z ) };
        } };

        ankerl::unordered_dense::set<Corner, CornerHash> fixed{};
        ankerl::unordered_dense::set<u64> fixedEdges{};
        const CornerHash hash{};
        const auto getEdge{ [&]( const float3 &a, const float3 &b ) { return hash( getKey( a ) ) ^ hash( getKey( b ) ); } };
        eastl::vector<PieceTriangle> outside{};
        eastl::vector<PieceTriangle> inside{};

        for ( const auto &triangle: piece.mTriangles ) {
            if ( triangle.mMaterial == kInsideNumber ) {
                inside.push_back( triangle );
                continue;
            }

            outside.push_back( triangle );

            for ( usize side{}; side < 3; ++side ) {
                const auto &a{ triangle.mCorners[side].mPosition };
                fixed.insert( getKey( a ) );
                fixedEdges.insert( getEdge( a, triangle.mCorners[( side + 1 ) % 3].mPosition ) );
            }
        }

        // A side that is too long is halved, whichever triangle asks: no gaps between neighbours.
        for ( u32 round{}; round < kMostSubdivisions; ++round ) {
            eastl::vector<PieceTriangle> finer{};

            for ( const auto &triangle: inside ) {
                usize longest{};
                f32 length{};

                for ( usize side{}; side < 3; ++side ) {
                    const auto distance{ glm::distance( triangle.mCorners[side].mPosition, triangle.mCorners[( side + 1 ) % 3].mPosition ) };

                    if ( distance > length ) {
                        length = distance;
                        longest = side;
                    }
                }

                // Sides along the outside stay whole: the outside has no corner there.
                const auto &a{ triangle.mCorners[longest] };
                const auto &b{ triangle.mCorners[( longest + 1 ) % 3] };
                const auto &c{ triangle.mCorners[( longest + 2 ) % 3] };

                if ( length <= size * kRoughnessDetail || fixedEdges.contains( getEdge( a.mPosition, b.mPosition ) ) ) {
                    finer.push_back( triangle );
                    continue;
                }

                const asset::FractureVertex middle{
                    .mPosition = ( a.mPosition + b.mPosition ) * 0.5f,
                    .mNormal = glm::normalize( a.mNormal + b.mNormal ),
                    .mUv = ( a.mUv + b.mUv ) * 0.5f,
                };
                finer.push_back( { .mCorners = { a, middle, c }, .mMaterial = triangle.mMaterial, .mCut = triangle.mCut } );
                finer.push_back( { .mCorners = { middle, b, c }, .mMaterial = triangle.mMaterial, .mCut = triangle.mCut } );
            }

            if ( finer.size() == inside.size() ) {
                break;
            }

            inside = eastl::move( finer );
        }

        // Normals of a rough face come from its triangles; other faces of the piece keep their edge to it.
        struct FaceCorner {
            i32 mCut{};
            Corner mCorner{};

            MKT_NODISCARD auto operator==( const FaceCorner & ) const -> bool = default;
        };

        struct FaceCornerHash {
            using is_avalanching = void;

            auto operator()( const FaceCorner &corner ) const -> u64 {
                return CornerHash{}( corner.mCorner ) ^ ankerl::unordered_dense::hash<i32>{}( corner.mCut );
            }
        };

        ankerl::unordered_dense::map<FaceCorner, float3, FaceCornerHash> normals{};

        for ( auto &triangle: inside ) {
            eastl::array<FaceCorner, 3> keys{};

            for ( usize corner{}; corner < 3; ++corner ) {
                auto &position{ triangle.mCorners[corner].mPosition };
                keys[corner] = { .mCut = triangle.mCut, .mCorner = getKey( position ) };

                if ( !fixed.contains( keys[corner].mCorner ) ) {
                    constexpr float3 kApart{ 31.7f, 17.3f, 47.1f };
                    const auto place{ position / size };
                    position += float3{ glm::simplex( place ), glm::simplex( place + kApart ), glm::simplex( place - kApart ) } * amplitude;
                }
            }

            const auto normal{ glm::cross( triangle.mCorners[1].mPosition - triangle.mCorners[0].mPosition, triangle.mCorners[2].mPosition - triangle.mCorners[0].mPosition ) };

            for ( usize corner{}; corner < 3; ++corner ) {
                normals[keys[corner]] += normal;
                triangle.mCorners[corner].mNormal = float3{ keys[corner].mCorner.mX, keys[corner].mCorner.mY, keys[corner].mCorner.mZ };
            }
        }

        for ( auto &triangle: inside ) {
            for ( auto &corner: triangle.mCorners ) {
                // The normal held the place it was in before it moved.
                const auto place{ glm::round( corner.mNormal ) };
                const auto &normal{ normals[{ .mCut = triangle.mCut, .mCorner = { static_cast<i32>( place.x ), static_cast<i32>( place.y ), static_cast<i32>( place.z ) } }] };
                const auto length{ glm::length( normal ) };
                corner.mNormal = length > 0.0f ? normal / length : float3{ 0.0f, 1.0f, 0.0f };
            }
        }

        piece.mTriangles = eastl::move( outside );
        piece.mTriangles.insert( piece.mTriangles.end(), inside.begin(), inside.end() );
    }

    static auto BuildHulls( Piece &piece, const u32 mostHulls ) -> void {
        eastl::vector<eastl::vector<float3>> hulls{};

        if ( mostHulls > 1 ) {
            eastl::vector<blast::Triangle> triangles{};
            const auto toVertex{ []( const asset::FractureVertex &vertex ) {
                return blast::Vertex{ ToBlast( vertex.mPosition ), ToBlast( vertex.mNormal ), NvcVec2{ vertex.mUv.x, vertex.mUv.y } };
            } };

            for ( const auto &triangle: piece.mTriangles ) {
                triangles.emplace_back( toVertex( triangle.mCorners[0] ), toVertex( triangle.mCorners[1] ), toVertex( triangle.mCorners[2] ) );
            }

            PointHullBuilder builder{};
            blast::ConvexDecompositionParams settings{};
            settings.maximumNumberOfHulls = mostHulls;
            settings.maximumNumberOfVerticesPerHull = kHullDirections;
            constexpr u32 kVoxels{ 50'000 };
            settings.voxelGridResolution = kVoxels;
            blast::CollisionHull **found{};
            const auto count{ NvBlastExtAuthoringBuildMeshConvexDecomposition( &builder, triangles.data(), static_cast<u32>( triangles.size() ), settings, found ) };

            for ( i32 index{}; index < count; ++index ) {
                auto &hull{ hulls.emplace_back() };

                for ( u32 point{}; point < found[index]->pointsCount; ++point ) {
                    hull.push_back( FromBlast( found[index]->points[point] ) );
                }

                builder.releaseCollisionHull( found[index] );
            }

            NVBLAST_FREE( found );
        }

        if ( hulls.empty() ) {
            eastl::vector<float3> points{};

            for ( const auto &triangle: piece.mTriangles ) {
                for ( const auto &corner: triangle.mCorners ) {
                    points.push_back( corner.mPosition );
                }
            }

            hulls.push_back( FindCorners( points ) );
        }

        for ( auto &hull: hulls ) {
            const auto center{ eastl::accumulate( hull.begin(), hull.end(), float3{} ) / static_cast<f32>( hull.size() ) };
            f32 radius{ eastl::numeric_limits<f32>::max() };

            for ( const auto &point: hull ) {
                radius = glm::min( radius, glm::distance( point, center ) );
            }

            const auto shrink{ glm::min( kHullGap / glm::max( radius, kHullGap ), kMostHullShrink ) };

            for ( auto &point: hull ) {
                point = glm::mix( point, center, shrink );
            }
        }

        piece.mHulls = eastl::move( hulls );
    }

    /** Lets small pieces join the neighbour they touch most. */
    static auto MergeSmall( eastl::vector<Piece> &pieces, eastl::vector<asset::FractureBond> &bonds, const f32 smallest ) -> void {
        eastl::vector<u32> order( pieces.size() );
        eastl::iota( order.begin(), order.end(), 0u );
        eastl::sort( order.begin(), order.end(), [&pieces]( const u32 a, const u32 b ) { return pieces[a].mVolume < pieces[b].mVolume; } );
        eastl::vector<bool> isGone( pieces.size(), false );

        for ( const auto small: order ) {
            if ( pieces[small].mVolume >= smallest ) {
                continue;
            }

            ankerl::unordered_dense::map<u32, f32> areas{};

            for ( const auto &bond: bonds ) {
                if ( bond.mPieces.x == small || bond.mPieces.y == small ) {
                    areas[bond.mPieces.x == small ? bond.mPieces.y : bond.mPieces.x] += bond.mArea;
                }
            }

            if ( areas.empty() ) {
                continue;
            }

            const auto target{ eastl::max_element( areas.begin(), areas.end(), []( const auto &a, const auto &b ) { return a.second < b.second; } )->first };
            auto &piece{ pieces[target] };
            auto &source{ pieces[small] };
            const auto volume{ piece.mVolume + source.mVolume };
            piece.mCenter = ( piece.mCenter * piece.mVolume + source.mCenter * source.mVolume ) / glm::max( volume, kSmallestVolume );
            piece.mVolume = volume;
            piece.mTriangles.insert( piece.mTriangles.end(), source.mTriangles.begin(), source.mTriangles.end() );
            piece.mHulls.insert( piece.mHulls.end(), source.mHulls.begin(), source.mHulls.end() );
            isGone[small] = true;

            for ( auto &bond: bonds ) {
                for ( i32 side{}; side < 2; ++side ) {
                    bond.mPieces[side] = bond.mPieces[side] == small ? target : bond.mPieces[side];
                }
            }

            bonds.erase( eastl::remove_if( bonds.begin(), bonds.end(), []( const asset::FractureBond &bond ) { return bond.mPieces.x == bond.mPieces.y; } ), bonds.end() );
        }

        eastl::vector<u32> moved( pieces.size() );
        eastl::vector<Piece> kept{};

        for ( u32 index{}; index < pieces.size(); ++index ) {
            moved[index] = static_cast<u32>( kept.size() );

            if ( !isGone[index] ) {
                kept.push_back( eastl::move( pieces[index] ) );
            }
        }

        for ( auto &bond: bonds ) {
            bond.mPieces = { moved[bond.mPieces.x], moved[bond.mPieces.y] };
        }

        pieces = eastl::move( kept );
    }

    /** Several faces between the same two pieces are one bond. */
    static auto JoinBonds( const eastl::vector<asset::FractureBond> &bonds, const eastl::vector<Piece> &pieces ) -> eastl::vector<asset::FractureBond> {
        ankerl::unordered_dense::map<u64, asset::FractureBond> joined{};

        for ( auto bond: bonds ) {
            if ( bond.mPieces.x > bond.mPieces.y ) {
                eastl::swap( bond.mPieces.x, bond.mPieces.y );
            }

            if ( glm::dot( bond.mNormal, pieces[bond.mPieces.y].mCenter - pieces[bond.mPieces.x].mCenter ) < 0.0f ) {
                bond.mNormal = -bond.mNormal;
            }

            auto &entry{ joined[MakeEdge( bond.mPieces.x, bond.mPieces.y )] };
            entry.mPieces = bond.mPieces;
            entry.mCenter += bond.mCenter * bond.mArea;
            entry.mNormal += bond.mNormal * bond.mArea;
            entry.mArea += bond.mArea;
        }

        eastl::vector<asset::FractureBond> result{};

        for ( auto &[key, bond]: joined ) {
            const auto length{ glm::length( bond.mNormal ) };

            if ( bond.mArea <= 0.0f || length <= 0.0f ) {
                continue;
            }

            bond.mCenter /= bond.mArea;
            bond.mNormal /= length;
            result.push_back( bond );
        }

        return result;
    }

    struct VertexHash {
        using is_avalanching = void;

        auto operator()( const asset::FractureVertex &vertex ) const -> u64 {
            return ankerl::unordered_dense::hash<std::string_view>{}( { reinterpret_cast<const char *>( &vertex ), sizeof( vertex ) } );
        }
    };

    struct VertexEqual {
        auto operator()( const asset::FractureVertex &a, const asset::FractureVertex &b ) const -> bool {
            return a.mPosition == b.mPosition && a.mNormal == b.mNormal && a.mUv == b.mUv;
        }
    };

    static auto Store( const eastl::vector<Piece> &pieces, eastl::vector<asset::FractureBond> bonds, const float3 &scale, asset::Fracture &fracture ) -> void {
        // Back from metres to the actor's own units.
        const auto volumeScale{ std::abs( scale.x * scale.y * scale.z ) };
        const float3 faceScale{ scale.y * scale.z, scale.x * scale.z, scale.x * scale.y };

        for ( const auto &piece: pieces ) {
            asset::FracturePiece stored{
                .mCenter = piece.mCenter / scale,
                .mVolume = piece.mVolume / volumeScale,
                .mFirstHull = static_cast<u32>( fracture.mHulls.size() ),
                .mHullCount = static_cast<u32>( piece.mHulls.size() ),
                .mFirstSection = static_cast<u32>( fracture.mSections.size() ),
                .mClusters = piece.mClusters,
            };

            for ( const auto &hull: piece.mHulls ) {
                fracture.mHulls.push_back( { .mFirstPoint = static_cast<u32>( fracture.mPoints.size() ), .mPointCount = static_cast<u32>( hull.size() ) } );

                for ( const auto &point: hull ) {
                    fracture.mPoints.push_back( point / scale );
                }
            }

            auto triangles{ piece.mTriangles };
            eastl::stable_sort( triangles.begin(), triangles.end(), []( const PieceTriangle &a, const PieceTriangle &b ) { return a.mMaterial < b.mMaterial; } );

            for ( auto first{ triangles.begin() }; first != triangles.end(); ) {
                const auto material{ first->mMaterial };
                asset::FractureSection section{
                    .mMaterial = material == kInsideNumber ? asset::kInsideMaterial : static_cast<u32>( material ),
                    .mFirstVertex = static_cast<u32>( fracture.mVertices.size() ),
                    .mFirstIndex = static_cast<u32>( fracture.mIndices.size() ),
                };

                // Corners that are the same in everything are stored once.
                ankerl::unordered_dense::map<asset::FractureVertex, u32, VertexHash, VertexEqual> numbers{};

                for ( ; first != triangles.end() && first->mMaterial == material; ++first ) {
                    for ( const auto &corner: first->mCorners ) {
                        const auto [entry, isNew]{ numbers.try_emplace( corner, static_cast<u32>( numbers.size() ) ) };

                        if ( isNew ) {
                            fracture.mVertices.push_back( {
                                .mPosition = corner.mPosition / scale,
                                .mNormal = glm::normalize( corner.mNormal * scale ),
                                .mUv = corner.mUv,
                            } );
                        }

                        fracture.mIndices.push_back( entry->second );
                    }
                }

                section.mVertexCount = static_cast<u32>( fracture.mVertices.size() ) - section.mFirstVertex;
                section.mIndexCount = static_cast<u32>( fracture.mIndices.size() ) - section.mFirstIndex;
                fracture.mSections.push_back( section );
                ++stored.mSectionCount;
            }

            fracture.mPieces.push_back( stored );
        }

        for ( auto &bond: bonds ) {
            const auto face{ bond.mNormal * bond.mArea / faceScale };
            bond.mArea = glm::length( face );
            bond.mNormal = face / glm::max( bond.mArea, eastl::numeric_limits<f32>::min() );
            bond.mCenter /= scale;
        }

        fracture.mBonds = eastl::move( bonds );
    }

    auto FractureMeshes( const FractureInput &input ) -> FractureOutput {
        MKT_BEGIN_PROFILER();

        const auto &recipe{ input.mRecipe };
        const auto scale{ glm::max( glm::abs( input.mScale ), float3{ 1.0e-6f } ) };
        eastl::vector<FractureSource> sources{};
        FractureOutput output{};
        output.mFracture.mMaterialCount = 1;

        for ( const auto &source: input.mSources ) {
            output.mFracture.mSlotNames += source.mName + "\n";
        }

        for ( auto source: input.mSources ) {
            if ( source.mIndices.size() < 3 ) {
                continue;
            }

            output.mFracture.mMaterialCount = glm::max( output.mFracture.mMaterialCount, source.mMaterial + 1 );

            for ( auto &vertex: source.mVertices ) {
                vertex.mPosition *= scale;
                vertex.mNormal = glm::normalize( vertex.mNormal / scale );
            }

            if ( recipe.mThickness > 0.0f ) {
                Thicken( source, recipe.mThickness );
            }

            if ( recipe.mIsByPart ) {
                for ( auto &part: SplitParts( source ) ) {
                    sources.push_back( eastl::move( part ) );
                }
            }
            else {
                sources.push_back( eastl::move( source ) );
            }
        }

        if ( sources.empty() ) {
            return output;
        }

        const Owned<blast::FractureTool> tool{ NvBlastExtAuthoringCreateFractureTool() };
        eastl::vector<Owned<blast::Mesh>> meshes{};
        eastl::vector<const blast::Mesh *> pointers{};

        for ( const auto &source: sources ) {
            meshes.push_back( MakeMesh( source ) );
            pointers.push_back( meshes.back().get() );
            output.mWasOpen = output.mWasOpen || tool->isMeshContainOpenEdges( meshes.back().get() );
        }

        tool->setRemoveIslands( true );
        tool->setSourceMeshes( pointers.data(), static_cast<u32>( pointers.size() ) );
        tool->setInteriorMaterialId( kInsideNumber );

        Cutter cutter{ *tool, recipe.mSeed };

        // The parts of a mesh are a level of their own.
        const u32 rootLevels{ sources.size() > 1 ? 1u : 0u };
        const auto rounds{ eastl::min( recipe.mCuts.size(), usize{ asset::kMaxFractureLevels - rootLevels } ) };

        for ( usize index{}; index < rounds; ++index ) {
            cutter.Cut( recipe.mCuts[index], index < input.mPictures.size() ? &input.mPictures[index] : nullptr );
        }

        tool->finalizeFracturing();
        output.mFailures = cutter.GetFailures();
        output.mFracture.mLevelCount = glm::max( static_cast<u32>( rounds ) + rootLevels, 1u );

        // Blast's leaves are our pieces.
        const auto chunkCount{ tool->getChunkCount() };
        eastl::vector<u32> pieceOf( chunkCount, eastl::numeric_limits<u32>::max() );
        eastl::vector<Piece> pieces{};
        const std::unique_ptr<bool[]> isLeaf{ new bool[chunkCount]{} };

        for ( u32 chunk{}; chunk < chunkCount; ++chunk ) {
            const auto &info{ tool->getChunkInfo( static_cast<i32>( chunk ) ) };

            if ( !info.isLeaf ) {
                continue;
            }

            blast::Triangle *triangles{};
            const auto count{ tool->getBaseMesh( static_cast<i32>( chunk ), triangles ) };
            const std::unique_ptr<blast::Triangle[]> owned{ triangles };

            if ( count == 0 ) {
                continue;
            }

            Piece piece{};

            for ( u32 index{}; index < count; ++index ) {
                const auto &source{ triangles[index] };
                auto &triangle{ piece.mTriangles.push_back() };
                triangle.mMaterial = source.materialId;
                triangle.mCut = source.userData;
                usize corner{};

                for ( const auto *vertex: { &source.a, &source.b, &source.c } ) {
                    triangle.mCorners[corner++] = {
                        .mPosition = FromBlast( vertex->p ),
                        .mNormal = FromBlast( vertex->n ),
                        .mUv = { vertex->uv[0].x, vertex->uv[0].y },
                    };
                }

                if ( triangle.mMaterial != kInsideNumber ) {
                    continue;
                }

                MapInside( triangle, recipe.mInsideScale );

                // Cuts along a picture have their normals the wrong way round.
                auto &corners{ triangle.mCorners };
                const auto facing{ glm::cross( corners[1].mPosition - corners[0].mPosition, corners[2].mPosition - corners[0].mPosition ) };

                for ( auto &cornerVertex: corners ) {
                    cornerVertex.mNormal = glm::dot( cornerVertex.mNormal, facing ) < 0.0f ? -cornerVertex.mNormal : cornerVertex.mNormal;
                }
            }

            MeasurePiece( piece );

            if ( piece.mVolume <= kSmallestVolume ) {
                continue;
            }

            // One mesh isn't a level of its own.
            const auto &path{ cutter.GetPath( info.chunkId ) };
            const auto first{ rootLevels == 0 && path.size() > 1 ? usize{ 1 } : usize{ 0 } };
            piece.mRoot = static_cast<u32>( path.front() );

            for ( u32 level{}; level < asset::kMaxFractureLevels; ++level ) {
                piece.mClusters[level] = static_cast<u32>( path[eastl::min( first + level, path.size() - 1 )] );
            }

            isLeaf[chunk] = true;
            pieceOf[chunk] = static_cast<u32>( pieces.size() );
            pieces.push_back( eastl::move( piece ) );
        }

        if ( pieces.empty() ) {
            return output;
        }

        for ( auto &piece: pieces ) {
            BuildHulls( piece, recipe.mMostHulls );

            if ( recipe.mRoughness > 0.0f ) {
                Roughen( piece, recipe.mRoughness, glm::max( recipe.mRoughnessSize, 0.01f ) );
            }
        }

        // Bonds where a cut went through, and between meshes that touch.
        PointHullBuilder builder{};
        const Owned<blast::BlastBondGenerator> generator{ NvBlastExtAuthoringCreateBondGenerator( &builder ) };
        eastl::vector<asset::FractureBond> bonds{};
        const auto take{ [&bonds]( const NvBlastBondDesc *found, const i32 count, const auto &getPiece ) {
            for ( i32 index{}; index < count; ++index ) {
                const auto &source{ found[index] };
                const uint2 ends{ getPiece( source.chunkIndices[0] ), getPiece( source.chunkIndices[1] ) };

                if ( ends.x != ends.y && ends.x != eastl::numeric_limits<u32>::max() && ends.y != eastl::numeric_limits<u32>::max() ) {
                    bonds.push_back( {
                        .mPieces = ends,
                        .mCenter = { source.bond.centroid[0], source.bond.centroid[1], source.bond.centroid[2] },
                        .mNormal = { source.bond.normal[0], source.bond.normal[1], source.bond.normal[2] },
                        .mArea = source.bond.area,
                    } );
                }
            }
        } };

        NvBlastBondDesc *found{};
        NvBlastChunkDesc *described{};
        const auto bondCount{ generator->buildDescFromInternalFracture( tool.get(), isLeaf.get(), found, described ) };
        take( found, bondCount, [&pieceOf]( const u32 chunk ) { return chunk < pieceOf.size() ? pieceOf[chunk] : eastl::numeric_limits<u32>::max(); } );
        NVBLAST_FREE( found );
        NVBLAST_FREE( described );

        // A picture's areas are cut without telling which of them were neighbours.
        const bool usesPicture{ eastl::any_of( recipe.mCuts.begin(), recipe.mCuts.end(), []( const FractureCut &cut ) { return cut.mPattern == FracturePattern::ePicture; } ) };

        if ( sources.size() > 1 || usesPicture ) {
            ankerl::unordered_dense::set<u64> known{};

            for ( const auto &bond: bonds ) {
                known.insert( MakeEdge( bond.mPieces.x, bond.mPieces.y ) );
            }

            eastl::vector<u32> offsets{ 0 };
            eastl::vector<const blast::CollisionHull *> hulls{};
            eastl::vector<u32> groups{};
            const std::unique_ptr<bool[]> isUsed{ new bool[pieces.size()] };

            for ( usize index{}; index < pieces.size(); ++index ) {
                for ( const auto &hull: pieces[index].mHulls ) {
                    eastl::vector<NvcVec3> points{};

                    for ( const auto &point: hull ) {
                        points.push_back( ToBlast( point ) );
                    }

                    hulls.push_back( builder.buildCollisionGeometry( static_cast<u32>( points.size() ), points.data() ) );
                }

                offsets.push_back( static_cast<u32>( hulls.size() ) );
                groups.push_back( usesPicture ? static_cast<u32>( index ) : pieces[index].mRoot );
                isUsed[index] = true;
            }

            NvBlastBondDesc *between{};
            const auto count{ generator->bondsFromPrefractured( static_cast<u32>( pieces.size() ), offsets.data(), hulls.data(), isUsed.get(), groups.data(), between, kPartGap ) };
            const auto first{ bonds.size() };
            take( between, count, []( const u32 piece ) { return piece; } );
            bonds.erase( eastl::remove_if( bonds.begin() + static_cast<std::ptrdiff_t>( first ), bonds.end(), [&known]( const asset::FractureBond &bond ) {
                return known.contains( MakeEdge( bond.mPieces.x, bond.mPieces.y ) );
            } ), bonds.end() );
            NVBLAST_FREE( between );

            for ( const auto *hull: hulls ) {
                builder.releaseCollisionHull( const_cast<blast::CollisionHull *>( hull ) );
            }
        }

        if ( recipe.mMergeBelow > 0.0f ) {
            MergeSmall( pieces, bonds, recipe.mMergeBelow );
        }

        // Cluster numbers are Blast's; ours count from 0 on every level.
        for ( u32 level{}; level < asset::kMaxFractureLevels; ++level ) {
            ankerl::unordered_dense::map<u32, u32> numbers{};

            for ( auto &piece: pieces ) {
                piece.mClusters[level] = numbers.try_emplace( piece.mClusters[level], static_cast<u32>( numbers.size() ) ).first->second;
            }
        }

        Store( pieces, JoinBonds( bonds, pieces ), scale, output.mFracture );
        output.mFracture.mRecipe = recipe.ToText();
        return output;
    }
}// namespace mikoto::editor
