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


#ifndef MIKOTO_ASSETS_MESH_COMBINER_HH
#define MIKOTO_ASSETS_MESH_COMBINER_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Assets/AssetModel.hh>
#include <Assets/Importer.hh>

namespace mikoto::asset {

    /** A mesh that stands in a combined one more than once. */
    struct MeshBlock {
        MeshNodeDescription mMesh{}; /**< in its own space */
        eastl::vector<core::float4x4> mPlaces{};
    };

    /** Index of the node whose vertices and indices a node draws; aliases point at their canonical node. */
    MKT_NODISCARD auto GetGeometrySource( const MeshNodeDescription &node, core::usize index ) -> core::usize;

    /** Appends a mesh in the model's space: the combined node has no transform of its own. */
    auto AppendMesh( const MeshNodeDescription &geometry, const core::float4x4 &transform, MeshNodeDescription &combined ) -> void;

    /**
     * Joins the meshes that share a material. The combined ones come first; what can't join follows in its old order:
     * skinned meshes, those attached to a rig, lights and cameras.
     *
     * @param keepsBlocks Leaves out meshes that repeat, and gives them back with their places.
     * @return For each combined node what it left out, for the caller to add; empty without @p keepsBlocks.
     */
    auto CombineMeshes( ModelDataDescription &data, bool keepsBlocks ) -> eastl::vector<eastl::vector<MeshBlock>>;
}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_MESH_COMBINER_HH
