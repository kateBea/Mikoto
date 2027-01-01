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


#include <Core/Profiler.hh>

#include <Assets/MeshCombiner.hh>

namespace mikoto::asset {

    using namespace core;

    static constexpr usize kCorners{ 3 };

    // Smaller meshes join the rest even where they repeat: a cluster for each leaf would be almost empty.
    static constexpr usize kFewestBlockTriangles{ 64 };
    static constexpr usize kFewestPlaces{ 2 };

    auto GetGeometrySource( const MeshNodeDescription &node, const usize index ) -> usize {
        return node.mGeometrySourceIndex < 0 ? index : static_cast<usize>( node.mGeometrySourceIndex );
    }

    // Whether a node's mesh can join others: skinned meshes, and those attached to a rig, move on their own. Morph targets
    // belong to the vertices of one mesh.
    static auto IsCombinable( const MeshNodeDescription &node ) -> bool {
        return node.mHasGeometry && node.mSkinBinding.mJoints.empty() && !node.mSkinBinding.mIsRigidAttachment &&
               !node.mIsPunctualLight && !node.mCamera && node.mMorphTargets.empty();
    }

    auto AppendMesh( const MeshNodeDescription &geometry, const float4x4 &transform, MeshNodeDescription &combined ) -> void {
        const auto first{ static_cast<u32>( combined.mVertices.size() ) };
        const float3x3 linear{ transform };

        // Normals follow the inverse transpose, so uneven scales keep them perpendicular.
        const auto normalTransform{ glm::transpose( glm::inverse( linear ) ) };
        combined.mVertices.reserve( combined.mVertices.size() + geometry.mVertices.size() );

        for ( auto vertex: geometry.mVertices ) {
            vertex.mPosition = float3{ transform * float4{ vertex.mPosition, 1.0f } };
            const auto normal{ normalTransform * vertex.mNormals };
            const auto length{ glm::length( normal ) };
            vertex.mNormals = length > 0.0f ? normal / length : vertex.mNormals;
            combined.mVertices.push_back( vertex );
        }

        // A mirroring transform turns triangles over: swap two corners to face them back.
        const bool isMirrored{ glm::determinant( linear ) < 0.0f };
        combined.mIndices.reserve( combined.mIndices.size() + geometry.mIndices.size() );

        for ( usize triangle{}; triangle + kCorners - 1 < geometry.mIndices.size(); triangle += kCorners ) {
            const auto a{ geometry.mIndices[triangle] };
            const auto b{ geometry.mIndices[triangle + 1] };
            const auto c{ geometry.mIndices[triangle + 2] };
            combined.mIndices.push_back( first + a );
            combined.mIndices.push_back( first + ( isMirrored ? c : b ) );
            combined.mIndices.push_back( first + ( isMirrored ? b : c ) );
        }
    }

    auto CombineMeshes( ModelDataDescription &data, const bool keepsBlocks ) -> eastl::vector<eastl::vector<MeshBlock>> {
        MKT_BEGIN_PROFILER();

        auto &nodes{ data.mMeshNodes };
        eastl::vector<MeshNodeDescription> result{};
        eastl::vector<eastl::vector<MeshBlock>> blocks{};
        eastl::vector<i32> combinedByMaterial( eastl::max<usize>( data.mMaterials.size(), 1 ), -1 );

        // What each mesh draws in all, and its place among the blocks once it is one.
        eastl::vector<u32> placeCounts( nodes.size() );
        eastl::vector<i32> blockOf( nodes.size(), -1 );

        // Joined meshes get levels of their own, so the file's are left out.
        const auto isJoined{ [&nodes]( const usize index ) { return IsCombinable( nodes[index] ) && nodes[index].mLevelOf < 0; } };

        for ( usize index{}; index < nodes.size(); ++index ) {
            placeCounts[GetGeometrySource( nodes[index], index )] += isJoined( index ) ? 1u : 0u;
        }

        for ( usize index{}; index < nodes.size(); ++index ) {
            if ( !isJoined( index ) ) {
                continue;
            }

            const auto &node{ nodes[index] };
            const auto material{ eastl::min<usize>( node.MaterialIndex, combinedByMaterial.size() - 1 ) };

            if ( combinedByMaterial[material] < 0 ) {
                combinedByMaterial[material] = static_cast<i32>( result.size() );
                auto &combined{ result.emplace_back() };
                combined.mName = string::Format( "{} {}", data.mName, material );
                combined.MaterialIndex = static_cast<u32>( material );
                blocks.emplace_back();
            }

            const auto target{ static_cast<usize>( combinedByMaterial[material] ) };
            const auto source{ GetGeometrySource( node, index ) };
            const auto &geometry{ nodes[source] };

            // Aliases share their mesh's material, so a block has one owner.
            const bool isBlock{ keepsBlocks && placeCounts[source] >= kFewestPlaces && geometry.mIndices.size() >= kFewestBlockTriangles * kCorners &&
                                node.MaterialIndex == geometry.MaterialIndex && glm::determinant( float3x3{ node.mTransform } ) != 0.0f };

            if ( !isBlock ) {
                AppendMesh( geometry, node.mTransform, result[target] );
                continue;
            }

            if ( blockOf[source] < 0 ) {
                blockOf[source] = static_cast<i32>( blocks[target].size() );
                auto &block{ blocks[target].emplace_back() };
                block.mMesh.mName = geometry.mName;
                block.mMesh.mVertices = geometry.mVertices;
                block.mMesh.mIndices = geometry.mIndices;
            }

            blocks[target][blockOf[source]].mPlaces.push_back( node.mTransform );
        }

        // Where each node's geometry went. The first kept node that draws a mesh owns it from now on.
        eastl::vector<i32> owners( nodes.size(), -1 );

        for ( usize index{}; index < nodes.size(); ++index ) {
            if ( IsCombinable( nodes[index] ) || nodes[index].mLevelOf >= 0 ) {
                continue;
            }

            auto kept{ nodes[index] };

            if ( kept.mHasGeometry ) {
                const auto source{ GetGeometrySource( kept, index ) };

                if ( owners[source] < 0 ) {
                    owners[source] = static_cast<i32>( result.size() );
                    kept.mGeometrySourceIndex = -1;
                    kept.mVertices = nodes[source].mVertices;
                    kept.mIndices = nodes[source].mIndices;
                }
                else {
                    kept.mGeometrySourceIndex = owners[source];
                }
            }

            result.push_back( eastl::move( kept ) );
        }

        nodes = eastl::move( result );

        if ( !keepsBlocks ) {
            blocks.clear();
        }

        return blocks;
    }
}// namespace mikoto::asset
