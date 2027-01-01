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


#include <bit>

#include <EASTL/algorithm.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/utility.h>

#include <meshoptimizer.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Assets/MeshGeometry.hh>

namespace mikoto::asset {

    using namespace core;

    static constexpr usize kCorners{ 3 };
    static constexpr usize kMostLists{ 10 };// with what stands for the morph targets

    // Calls @p visit with every list of the vertices.
    template<typename Geometry, typename Visitor>
    static auto VisitLists( Geometry &geometry, const Visitor &visit ) -> void {
        visit( geometry.mPositions );
        visit( geometry.mNormals );
        visit( geometry.mColors );
        visit( geometry.mUv0 );
        visit( geometry.mUv1 );
        visit( geometry.mJoints0 );
        visit( geometry.mWeights0 );
        visit( geometry.mJoints1 );
        visit( geometry.mWeights1 );
    }

    auto GetVertices( const MeshGeometry &geometry ) -> eastl::vector<VertexDescription_Std430Alignment> {
        MKT_BEGIN_PROFILER();

        using Vertex = VertexDescription_Std430Alignment;
        eastl::vector<Vertex> vertices( geometry.mPositions.size() );
        const auto copy{ [&vertices]( const auto &list, const auto member ) {
            if ( !list.empty() && list.size() != vertices.size() ) {
                MKT_THROW_RUNTIME_ERROR( "A mesh has fewer values than vertices." );
            }

            for ( usize index{}; index < list.size(); ++index ) {
                vertices[index].*member = list[index];
            }
        } };

        copy( geometry.mPositions, &Vertex::mPosition );
        copy( geometry.mNormals, &Vertex::mNormals );
        copy( geometry.mColors, &Vertex::mColors );
        copy( geometry.mUv0, &Vertex::mUv0 );
        copy( geometry.mUv1, &Vertex::mUv1 );
        copy( geometry.mJoints0, &Vertex::mJoints0 );
        copy( geometry.mWeights0, &Vertex::mWeights0 );
        copy( geometry.mJoints1, &Vertex::mJoints1 );
        copy( geometry.mWeights1, &Vertex::mWeights1 );
        return vertices;
    }

    auto SplitMorphTargets( eastl::vector<renderer::MorphTarget> &targets, const eastl::span<const u32> places ) -> void {
        if ( targets.empty() ) {
            return;
        }

        static constexpr u32 kStill{ ~u32{} };
        const auto vertexCount{ places.empty() ? usize{} : usize{ *eastl::max_element( places.begin(), places.end() ) } + 1 };
        eastl::vector<u32> deltas( vertexCount );

        for ( auto &target: targets ) {
            eastl::fill( deltas.begin(), deltas.end(), kStill );

            for ( u32 index{}; index < target.mDeltas.size(); ++index ) {
                if ( const auto vertex{ target.mDeltas[index].mVertex }; vertex < vertexCount ) {
                    deltas[vertex] = index;
                }
            }

            eastl::vector<renderer::MorphDelta> split{};

            for ( u32 vertex{}; vertex < places.size(); ++vertex ) {
                if ( const auto index{ deltas[places[vertex]] }; index != kStill ) {
                    auto delta{ target.mDeltas[index] };
                    delta.mVertex = vertex;
                    split.push_back( delta );
                }
            }

            target.mDeltas = eastl::move( split );
        }
    }

    auto RemapMorphTargets( eastl::vector<renderer::MorphTarget> &targets, const eastl::span<const u32> remap ) -> void {
        static constexpr u32 kGone{ ~u32{} };
        eastl::vector<ubyte> isTaken( remap.size() );

        for ( auto &target: targets ) {
            // Several vertices that became one are moved once.
            eastl::fill( isTaken.begin(), isTaken.end(), ubyte{} );
            eastl::erase_if( target.mDeltas, [&]( renderer::MorphDelta &delta ) {
                const auto place{ remap[delta.mVertex] };

                if ( place == kGone || isTaken[place] != 0 ) {
                    return true;
                }

                isTaken[place] = 1;
                delta.mVertex = place;
                return false;
            } );
        }
    }

    auto HashMorphTargets( const eastl::vector<renderer::MorphTarget> &targets, const usize vertexCount ) -> eastl::vector<u64> {
        // 64-bit FNV-1a, a word at a time.
        static constexpr u64 kOffset{ 14695981039346656037ull };
        static constexpr u64 kPrime{ 1099511628211ull };
        eastl::vector<u64> hashes( vertexCount, kOffset );

        for ( u32 index{}; index < targets.size(); ++index ) {
            for ( const auto &delta: targets[index].mDeltas ) {
                auto &hash{ hashes[delta.mVertex] };
                hash = ( hash ^ index ) * kPrime;

                for ( const auto value: { delta.mPosition.x, delta.mPosition.y, delta.mPosition.z, delta.mNormal.x, delta.mNormal.y, delta.mNormal.z } ) {
                    hash = ( hash ^ std::bit_cast<u32>( value ) ) * kPrime;
                }
            }
        }

        return hashes;
    }

    // Which vertex stands for all at its place: seams of textures aren't edges.
    MKT_NODISCARD static auto GetPlaces( const eastl::vector<float3> &positions ) -> eastl::vector<u32> {
        eastl::vector<u32> places( positions.size() );
        meshopt_generatePositionRemap( places.data(), &positions.front().x, positions.size(), sizeof( float3 ) );
        return places;
    }

    MKT_NODISCARD static auto Normalize( const float3 &normal ) -> float3 {
        const auto length{ glm::length( normal ) };
        return length > 0.0f ? normal / length : float3{ 0.0f, 1.0f, 0.0f };
    }

    static auto CalculateSmoothNormals( MeshGeometry &geometry, const eastl::vector<float3> &triangleNormals ) -> void {
        const auto places{ GetPlaces( geometry.mPositions ) };
        eastl::vector<float3> sums( geometry.mPositions.size(), float3{ 0.0f } );

        for ( usize corner{}; corner < geometry.mIndices.size(); ++corner ) {
            sums[places[geometry.mIndices[corner]]] += triangleNormals[corner / kCorners];
        }

        geometry.mNormals.resize( sums.size() );

        for ( usize vertex{}; vertex < sums.size(); ++vertex ) {
            geometry.mNormals[vertex] = Normalize( sums[places[vertex]] );
        }
    }

    // Every corner gets a vertex of its own with the mean of those triangles around it that face about the same way as its
    // own does. Then the same ones are joined again.
    static auto CalculateEdgedNormals( MeshGeometry &geometry, const eastl::vector<float3> &triangleNormals, const f32 degrees ) -> void {
        // So that triangles in one plane count as such.
        static constexpr f32 kFlat{ 0.9999f };

        const auto places{ GetPlaces( geometry.mPositions ) };
        const auto &indices{ geometry.mIndices };
        const auto leastDot{ glm::min( glm::cos( glm::radians( degrees ) ), kFlat ) };

        // The corners at each place, one place after the other.
        eastl::vector<u32> first( geometry.mPositions.size() + 1, 0 );

        for ( const auto index: indices ) {
            ++first[places[index] + 1];
        }

        for ( usize place{ 1 }; place < first.size(); ++place ) {
            first[place] += first[place - 1];
        }

        eastl::vector<u32> corners( indices.size() );
        auto next{ first };

        for ( u32 corner{}; corner < indices.size(); ++corner ) {
            corners[next[places[indices[corner]]]++] = corner;
        }

        eastl::vector<float3> normals( indices.size() );

        for ( u32 corner{}; corner < indices.size(); ++corner ) {
            const auto own{ Normalize( triangleNormals[corner / kCorners] ) };
            const auto place{ places[indices[corner]] };
            float3 sum{ 0.0f };

            for ( auto around{ first[place] }; around < first[place + 1]; ++around ) {
                const auto &normal{ triangleNormals[corners[around] / kCorners] };
                sum += glm::dot( own, Normalize( normal ) ) >= leastDot ? normal : float3{ 0.0f };
            }

            normals[corner] = Normalize( sum );
        }

        SplitMorphTargets( geometry.mMorphTargets, { indices.data(), indices.size() } );
        VisitLists( geometry, [&indices]( auto &list ) {
            if ( !list.empty() ) {
                eastl::remove_reference_t<decltype( list )> split{};
                split.reserve( indices.size() );

                for ( const auto index: indices ) {
                    split.push_back( list[index] );
                }

                list = eastl::move( split );
            }
        } );

        for ( u32 corner{}; corner < geometry.mIndices.size(); ++corner ) {
            geometry.mIndices[corner] = corner;
        }

        geometry.mNormals = eastl::move( normals );
        MergeVertices( geometry );
    }

    auto CalculateNormals( MeshGeometry &geometry, const MissingNormals &settings ) -> void {
        MKT_BEGIN_PROFILER();

        const auto &positions{ geometry.mPositions };
        const auto &indices{ geometry.mIndices };
        geometry.mNormals.clear();

        const bool isValid{ indices.size() % kCorners == 0 && eastl::all_of( indices.begin(), indices.end(), [&positions]( const u32 index ) { return index < positions.size(); } ) };

        if ( positions.empty() || indices.empty() || !isValid ) {
            return;
        }

        // Twice the triangle's area long.
        eastl::vector<float3> triangleNormals( indices.size() / kCorners );

        for ( usize triangle{}; triangle < triangleNormals.size(); ++triangle ) {
            const auto &a{ positions[indices[triangle * kCorners]] };
            const auto &b{ positions[indices[triangle * kCorners + 1]] };
            const auto &c{ positions[indices[triangle * kCorners + 2]] };
            triangleNormals[triangle] = glm::cross( b - a, c - a );
        }

        if ( settings.mMode == NormalMode::eSmooth ) {
            CalculateSmoothNormals( geometry, triangleNormals );
        }
        else {
            CalculateEdgedNormals( geometry, triangleNormals, settings.mMode == NormalMode::eHard ? 0.0f : settings.mAngle );
        }
    }

    auto MergeVertices( MeshGeometry &geometry ) -> void {
        MKT_BEGIN_PROFILER();

        const auto count{ geometry.mPositions.size() };
        const bool isValid{ geometry.mIndices.size() % kCorners == 0 && eastl::all_of( geometry.mIndices.begin(), geometry.mIndices.end(), [count]( const u32 index ) { return index < count; } ) };

        if ( count == 0 || geometry.mIndices.empty() || !isValid ) {
            return;
        }

        eastl::fixed_vector<meshopt_Stream, kMostLists> streams{};
        VisitLists( geometry, [&streams]( const auto &list ) {
            if ( !list.empty() ) {
                streams.push_back( meshopt_Stream{ .data = list.data(), .size = sizeof( list.front() ), .stride = sizeof( list.front() ) } );
            }
        } );

        // Vertices at one place may go different ways: closed lips.
        const auto morphs{ geometry.mMorphTargets.empty() ? eastl::vector<u64>{} : HashMorphTargets( geometry.mMorphTargets, count ) };

        if ( !morphs.empty() ) {
            streams.push_back( meshopt_Stream{ .data = morphs.data(), .size = sizeof( u64 ), .stride = sizeof( u64 ) } );
        }

        eastl::vector<u32> remap( count );
        const auto kept{ meshopt_generateVertexRemapMulti( remap.data(), geometry.mIndices.data(), geometry.mIndices.size(), count, streams.data(), streams.size() ) };

        if ( kept == count ) {
            return;
        }

        meshopt_remapIndexBuffer( geometry.mIndices.data(), geometry.mIndices.data(), geometry.mIndices.size(), remap.data() );
        RemapMorphTargets( geometry.mMorphTargets, { remap.data(), remap.size() } );
        VisitLists( geometry, [&]( auto &list ) {
            if ( !list.empty() ) {
                eastl::remove_reference_t<decltype( list )> merged( kept );
                meshopt_remapVertexBuffer( merged.data(), list.data(), count, sizeof( list.front() ), remap.data() );
                list = eastl::move( merged );
            }
        } );
    }
}// namespace mikoto::asset
