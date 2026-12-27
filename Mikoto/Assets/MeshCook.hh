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


#ifndef MIKOTO_ASSETS_MESH_COOK_HH
#define MIKOTO_ASSETS_MESH_COOK_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Assets/AssetModel.hh>
#include <Assets/MeshCombiner.hh>
#include <Assets/MeshGeometry.hh>
#include <Assets/ModelCook.hh>
#include <Assets/ModelImportProgress.hh>

namespace mikoto::asset {

    /** What CookMeshes works from. The pointers may be none and outlive the call. */
    struct MeshCookDescription {
        filesystem::Path mSource{}; /**< the model's file */

        /** Where the vertices are read from; none when the nodes have them. */
        const IMeshGeometrySource* mGeometry{};

        bool mIsVirtual{};
        StandInSettings mStandIn{};

        /** What nodes are made of besides their own vertices, by node ( CombineMeshes ); may have fewer entries. */
        eastl::vector<eastl::vector<MeshBlock>> mBlocks{};

        /** Where clusters go as soon as they are made; else they stay in memory. */
        ModelPagesWriter* mPages{};

        ModelImportProgress* mProgress{};
        core::u64 mMemory{}; /**< bytes for all meshes at once; zero for no limit */
    };

    /** Coarser versions a file brings along, by name. They stop being meshes of their own. */
    auto FindFileLevels( ModelDataDescription& data ) -> void;

    /** Puts all vertices into the nodes, for what works on the whole model. */
    auto ReadAllMeshes( ModelDataDescription& data, const IMeshGeometrySource& geometry ) -> void;

    /**
     * Optimizes every mesh and builds its render data: the work a cooked model saves. Meshes are read, worked on and freed
     * side by side, the largest first, as many as the memory allows. Vertices stay only in nodes that a skeleton moves.
     */
    auto CookMeshes( CookedModel& model, MeshCookDescription description ) -> void;

    /** Models with more triangles aren't meant to be kept whole. */
    inline constexpr core::u64 kLargeModelTriangles{ 50'000'000 };

    /** What a mesh's clusters take on disk, about, in bytes. */
    MKT_NODISCARD auto EstimateClusterBytes( const MeshGeometrySize &size ) -> core::u64;

    /** What a mesh takes in main memory while its model is imported and kept whole, about, in bytes. */
    MKT_NODISCARD auto EstimateWholeBytes( const MeshGeometrySize &size ) -> core::u64;
}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_MESH_COOK_HH
