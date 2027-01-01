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
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <meshoptimizer.h>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Assets/Importer.hh>
#include <Assets/MeshGeometry.hh>
#include <Assets/MeshOptimizer.hh>

namespace mikoto::asset {

    /**
     * @brief Checks whether every mesh index references an existing vertex.
     *
     * @param mesh Mesh whose index range will be validated.
     * @returns True when all indices can safely be consumed by meshoptimizer.
     */
    static auto HasValidIndices( const MeshNodeDescription& mesh ) -> bool {
        MKT_BEGIN_PROFILER();

        for ( const core::u32 index: mesh.mIndices ) {
            if ( index >= mesh.mVertices.size() ) {
                return false;
            }
        }

        return true;
    }


    auto OptimizeMesh( MeshNodeDescription& mesh ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mesh.mVertices.empty() || mesh.mIndices.empty() ) {
            return;
        }

        // The cache optimizer reorders triangle indices. Do not guess the
        // topology for imported meshes that do not meet that contract.
        if ( mesh.mIndices.size() % 3 != 0 ) {
            MKT_CORE_LOGGER_WARN(
                "Skipping mesh optimization for '{}': its {} indices do not form a triangle list.",
                mesh.mName,
                mesh.mIndices.size() );
            return;
        }

        if ( !HasValidIndices( mesh ) ) {
            MKT_CORE_LOGGER_WARN( "Skipping mesh optimization for '{}': it contains an out-of-range index.", mesh.mName );
            return;
        }

        auto& vertices{ mesh.mVertices };
        auto& indices{ mesh.mIndices };

        // First index the existing vertex stream. This merges only complete
        // binary-identical vertices, preserving seams and every vertex
        // attribute used by the renderer.
        // Two that a morph target moves differently stay two.
        const auto morphs{ mesh.mMorphTargets.empty() ? eastl::vector<core::u64>{} : HashMorphTargets( mesh.mMorphTargets, vertices.size() ) };
        const eastl::array streams{
            meshopt_Stream{ .data = vertices.data(), .size = sizeof( VertexDescription_Std430Alignment ), .stride = sizeof( VertexDescription_Std430Alignment ) },
            meshopt_Stream{ .data = morphs.data(), .size = sizeof( core::u64 ), .stride = sizeof( core::u64 ) },
        };

        eastl::vector<core::u32> remap( vertices.size() );
        const core::usize indexedVertexCount{ meshopt_generateVertexRemapMulti(
            remap.data(),
            indices.data(),
            indices.size(),
            vertices.size(),
            streams.data(),
            mesh.mMorphTargets.empty() ? 1 : streams.size() ) };

        eastl::vector<VertexDescription_Std430Alignment> indexedVertices( indexedVertexCount );
        eastl::vector<core::u32> indexedIndices( indices.size() );
        meshopt_remapIndexBuffer( indexedIndices.data(), indices.data(), indices.size(), remap.data() );
        meshopt_remapVertexBuffer(
            indexedVertices.data(),
            vertices.data(),
            vertices.size(),
            sizeof( VertexDescription_Std430Alignment ),
            remap.data() );

        RemapMorphTargets( mesh.mMorphTargets, { remap.data(), remap.size() } );
        vertices = eastl::move( indexedVertices );
        indices = eastl::move( indexedIndices );

        // The basic meshoptimizer pipeline: establish the final triangle order
        // for post-transform cache reuse, then optimize vertex memory access.
        meshopt_optimizeVertexCache( indices.data(), indices.data(), indices.size(), vertices.size() );
        
        // Vertex fetch optimization rewrites the indices to point to the new
        // vertex order. A separate destination keeps the operation explicit
        // and lets us discard vertices that are not referenced by any triangle.
        remap.resize( vertices.size() );
        const core::usize optimizedVertexCount{ meshopt_optimizeVertexFetchRemap( remap.data(), indices.data(), indices.size(), vertices.size() ) };
        eastl::vector<VertexDescription_Std430Alignment> optimizedVertices( optimizedVertexCount );
        meshopt_remapIndexBuffer( indices.data(), indices.data(), indices.size(), remap.data() );
        meshopt_remapVertexBuffer( optimizedVertices.data(), vertices.data(), vertices.size(), sizeof( VertexDescription_Std430Alignment ), remap.data() );
        RemapMorphTargets( mesh.mMorphTargets, { remap.data(), remap.size() } );
        vertices = eastl::move( optimizedVertices );
    }

}// namespace mikoto::asset
