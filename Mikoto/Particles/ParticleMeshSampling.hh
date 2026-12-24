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

// =================================================
// Mesh emission
//
// Particles born on a mesh, spread evenly over its area. Triangles are picked with an alias
// table: every triangle owns one slot of equal probability, and a slot too large for its
// triangle gives the rest to a larger one, so a pick is two random numbers whatever the
// triangle count ( Walker 1974, Vose 1991: https://www.keithschwarz.com/darts-dice-coins/ ).
//
// The table is built once per mesh in its rest pose and shared by the CPU and GPU targets. An
// animated mesh is sampled in the rest pose, and the point is skinned with the current palette.
// =================================================

#ifndef MIKOTO_PARTICLES_PARTICLE_MESH_SAMPLING_HH
#define MIKOTO_PARTICLES_PARTICLE_MESH_SAMPLING_HH

#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Assets/AssetModel.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Particles/ParticleModules.hh>

namespace mikoto::particles {

    /**
     * One triangle and its slot of the alias table: the slot's own triangle below the
     * threshold, the alias' above it.
     */
    struct ParticleMeshTriangle {
        core::uint3 mVertices{};
        core::u32 mAlias{};
        core::f32 mThreshold{ 1.0f };
    };

    /** A point on a mesh where a particle may start. */
    struct ParticleMeshPoint {
        core::float3 mPosition{};
        core::float3 mNormal{ 0.0f, 1.0f, 0.0f };
    };

    /** What sampling a mesh needs, built once from its rest pose. Holds the model, whose vertices
     * it reads.
     */
    class ParticleMeshTable final {
    public:
        ParticleMeshTable( asset::ModelHandle model, const asset::MeshNode &mesh );

        MKT_NODISCARD auto IsSkinned() const -> bool;
        MKT_NODISCARD auto GetMesh() const -> const asset::MeshNode &;
        MKT_NODISCARD auto GetNormals() const -> eastl::span<const core::float3>;
        MKT_NODISCARD auto GetTriangles() const -> eastl::span<const ParticleMeshTriangle>;

        /** A point in the mesh's own space, skinned when @p palette is not empty. */
        MKT_NODISCARD auto Sample( ParticleMeshSource source, eastl::span<const core::float4x4> palette, ParticleRandom &random ) const -> ParticleMeshPoint;

    private:
        // [Internal usage]
        auto BuildAliasTable() -> void;

        // Vertex by vertex: position and normal in the current pose.
        MKT_NODISCARD auto PoseVertex( core::u32 vertex, eastl::span<const core::float4x4> palette ) const -> ParticleMeshPoint;

    private:
        asset::ModelHandle mModel{};
        const asset::MeshNode *mMesh{};
        eastl::vector<core::float3> mNormals{};// Area weighted, per vertex.
        eastl::vector<ParticleMeshTriangle> mTriangles{};
    };

    using ParticleMeshTableHandle = eastl::shared_ptr<const ParticleMeshTable>;

    /** The mesh a component emits from, as it is this frame. */
    struct ParticleMeshPose {
        ParticleMeshTableHandle mTable{};

        /**
         * From the mesh's space to the emitter's; the normals' takes the emitter's scale into
         * account, so a normal leaves the surface at a right angle in the world.
         */
        core::float4x4 mToEmitter{ 1.0f };
        core::float4x4 mNormalToEmitter{ 1.0f };

        eastl::vector<core::float4x4> mPalette{}; /**< Empty for a mesh that is not animated. */

        /** Where a water's crests break this frame, in the emitter's space ( the water crests module ). */
        eastl::vector<ParticleMeshPoint> mCrests{};

        MKT_NODISCARD auto IsValid() const -> bool;

        /** A point in the emitter's space, with a unit normal. */
        MKT_NODISCARD auto Sample( ParticleMeshSource source, ParticleRandom &random ) const -> ParticleMeshPoint;

        /**
         * The pose of a mesh placed by @p mesh for an emitter placed by @p emitter; not valid when
         * either is flattened to nothing.
         */
        MKT_NODISCARD static auto Create( ParticleMeshTableHandle table, const core::float4x4 &mesh, const core::float4x4 &emitter ) -> ParticleMeshPose;
    };

}// namespace mikoto::particles

#endif// MIKOTO_PARTICLES_PARTICLE_MESH_SAMPLING_HH
