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

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>

#include <Core/Profiler.hh>

#include <Particles/ParticleMeshSampling.hh>

namespace mikoto::particles {

    using namespace mikoto::core;

    // Space maps flatter than this cannot be inverted.
    static constexpr f32 kMinDeterminant{ 1.0e-12f };

    static constexpr f32 kMinNormalLength{ 1.0e-6f };

    static auto NormalizeOrUp( const float3 &value ) -> float3 {
        const auto length{ glm::length( value ) };
        return length > kMinNormalLength ? value / length : float3{ 0.0f, 1.0f, 0.0f };
    }

    // An index in [0, count) from a uniform number in [0, 1).
    static auto PickIndex( const f32 random, const usize count ) -> u32 {
        return eastl::min( static_cast<u32>( random * static_cast<f32>( count ) ), static_cast<u32>( count - 1 ) );
    }

    ParticleMeshTable::ParticleMeshTable( asset::ModelHandle model, const asset::MeshNode &mesh )
        : mModel{ eastl::move( model ) }, mMesh{ &mesh } {
        MKT_BEGIN_PROFILER();

        const auto &positions{ mesh.GetCollisionVertices() };
        const auto &indices{ mesh.GetCollisionIndices() };

        mNormals.resize( positions.size() );
        mTriangles.reserve( indices.size() / 3 );

        for ( usize index{}; index + 2 < indices.size(); index += 3 ) {
            const uint3 triangle{ indices[index], indices[index + 1], indices[index + 2] };

            if ( glm::max( glm::max( triangle.x, triangle.y ), triangle.z ) >= positions.size() ) {
                continue;
            }

            // The cross product is twice the area long: larger triangles weigh more.
            const auto normal{ glm::cross( positions[triangle.y] - positions[triangle.x], positions[triangle.z] - positions[triangle.x] ) };
            mNormals[triangle.x] += normal;
            mNormals[triangle.y] += normal;
            mNormals[triangle.z] += normal;
            mTriangles.push_back( { .mVertices = triangle } );
        }

        for ( auto &normal: mNormals ) {
            normal = NormalizeOrUp( normal );
        }

        BuildAliasTable();
    }

    // Vose's method. Each triangle's share is its area over the mean area; a share below 1 leaves
    // room in its slot, which a triangle with more than 1 fills and gives up from its own.
    auto ParticleMeshTable::BuildAliasTable() -> void {
        const auto &positions{ mMesh->GetCollisionVertices() };
        const auto count{ mTriangles.size() };
        eastl::vector<f64> shares( count );
        f64 total{};

        for ( usize index{}; index < count; ++index ) {
            const auto &triangle{ mTriangles[index].mVertices };
            shares[index] = glm::length( glm::cross( positions[triangle.y] - positions[triangle.x], positions[triangle.z] - positions[triangle.x] ) );
            total += shares[index];
        }

        eastl::vector<u32> small{};
        eastl::vector<u32> large{};

        for ( usize index{}; index < count; ++index ) {
            mTriangles[index].mAlias = static_cast<u32>( index );

            // A mesh without area picks its triangles equally.
            shares[index] = total > 0.0 ? shares[index] * static_cast<f64>( count ) / total : 1.0;
            ( shares[index] < 1.0 ? small : large ).push_back( static_cast<u32>( index ) );
        }

        while ( !small.empty() && !large.empty() ) {
            const auto poor{ small.back() };
            const auto rich{ large.back() };
            small.pop_back();

            mTriangles[poor].mThreshold = static_cast<f32>( shares[poor] );
            mTriangles[poor].mAlias = rich;
            shares[rich] -= 1.0 - shares[poor];

            if ( shares[rich] < 1.0 ) {
                large.pop_back();
                small.push_back( rich );
            }
        }

        // What is left is 1 but for rounding, and keeps its whole slot.
    }

    auto ParticleMeshTable::IsSkinned() const -> bool {
        const auto &vertices{ mMesh->GetSkinningVertices() };
        return !vertices.empty() && vertices.size() == mMesh->GetCollisionVertices().size();
    }

    auto ParticleMeshTable::GetMesh() const -> const asset::MeshNode & {
        return *mMesh;
    }

    auto ParticleMeshTable::GetNormals() const -> eastl::span<const float3> {
        return { mNormals.data(), mNormals.size() };
    }

    auto ParticleMeshTable::GetTriangles() const -> eastl::span<const ParticleMeshTriangle> {
        return { mTriangles.data(), mTriangles.size() };
    }

    auto ParticleMeshTable::PoseVertex( const u32 vertex, const eastl::span<const float4x4> palette ) const -> ParticleMeshPoint {
        const auto &position{ mMesh->GetCollisionVertices()[vertex] };
        const auto &normal{ mNormals[vertex] };

        if ( palette.empty() || !IsSkinned() ) {
            return { .mPosition = position, .mNormal = normal };
        }

        // Linear blend skinning: the joints' matrices weighted by their influence.
        const auto &skin{ mMesh->GetSkinningVertices()[vertex] };
        float4x4 blended{ 0.0f };

        const auto add{ [&]( const uint4 &joints, const float4 &weights ) {
            for ( i32 influence{}; influence < 4; ++influence ) {
                if ( joints[influence] < palette.size() ) {
                    blended += palette[joints[influence]] * weights[influence];
                }
            }
        } };

        add( skin.mJoints0, skin.mWeights0 );
        add( skin.mJoints1, skin.mWeights1 );

        return { .mPosition = float3{ blended * float4{ position, 1.0f } }, .mNormal = float3{ blended * float4{ normal, 0.0f } } };
    }

    auto ParticleMeshTable::Sample( const ParticleMeshSource source, const eastl::span<const float4x4> palette, ParticleRandom &random ) const -> ParticleMeshPoint {
        if ( source == ParticleMeshSource::eVertices ) {
            return PoseVertex( PickIndex( random.Next(), mNormals.size() ), palette );
        }

        const auto &slot{ mTriangles[PickIndex( random.Next(), mTriangles.size() )] };
        const auto &triangle{ random.Next() < slot.mThreshold ? slot : mTriangles[slot.mAlias] };

        // Uniform over the triangle ( Osada et al., "Shape Distributions", 2002 ):
        // P = ( 1 - sqrt( r1 ) ) A + sqrt( r1 ) ( 1 - r2 ) B + sqrt( r1 ) r2 C.
        const auto root{ glm::sqrt( random.Next() ) };
        const auto second{ random.Next() };
        const float3 weights{ 1.0f - root, root * ( 1.0f - second ), root * second };
        ParticleMeshPoint point{ .mPosition = float3{ 0.0f }, .mNormal = float3{ 0.0f } };

        for ( i32 corner{}; corner < 3; ++corner ) {
            const auto vertex{ PoseVertex( triangle.mVertices[corner], palette ) };
            point.mPosition += vertex.mPosition * weights[corner];
            point.mNormal += vertex.mNormal * weights[corner];
        }

        return point;
    }

    auto ParticleMeshPose::IsValid() const -> bool {
        return mTable && !mTable->GetTriangles().empty();
    }

    auto ParticleMeshPose::Sample( const ParticleMeshSource source, ParticleRandom &random ) const -> ParticleMeshPoint {
        const auto point{ mTable->Sample( source, { mPalette.data(), mPalette.size() }, random ) };
        return { .mPosition = float3{ mToEmitter * float4{ point.mPosition, 1.0f } }, .mNormal = NormalizeOrUp( float3{ mNormalToEmitter * float4{ point.mNormal, 0.0f } } ) };
    }

    auto ParticleMeshPose::Create( ParticleMeshTableHandle table, const float4x4 &mesh, const float4x4 &emitter ) -> ParticleMeshPose {
        const float3x3 meshAxes{ mesh };
        const float3x3 emitterAxes{ emitter };

        if ( glm::abs( glm::determinant( meshAxes ) ) < kMinDeterminant || glm::abs( glm::determinant( emitterAxes ) ) < kMinDeterminant ) {
            return {};
        }

        // World normals go with the inverse transpose of the mesh's axes. The spawn turns local
        // directions into the world with the emitter's own axes, so they are undone here.
        return {
            .mTable = eastl::move( table ),
            .mToEmitter = mesh == emitter ? float4x4{ 1.0f } : glm::inverse( emitter ) * mesh,
            .mNormalToEmitter = float4x4{ glm::inverse( emitterAxes ) * glm::transpose( glm::inverse( meshAxes ) ) },
        };
    }

}// namespace mikoto::particles
