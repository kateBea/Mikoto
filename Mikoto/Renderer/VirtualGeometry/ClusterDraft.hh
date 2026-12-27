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


#ifndef MIKOTO_RENDERER_VIRTUAL_GEOMETRY_CLUSTER_DRAFT_HH
#define MIKOTO_RENDERER_VIRTUAL_GEOMETRY_CLUSTER_DRAFT_HH

#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/VirtualGeometryTypes.hh>

// What a virtual mesh is made of before it is packed into pages ( VirtualMeshBuilder.cc ).

namespace mikoto::renderer {

    /** A vertex as clusters keep it. */
    struct ClusterVertex {
        core::float3 mPosition{};
        core::float3 mNormal{};
        core::float2 mUv0{};
        core::float2 mUv1{};
        core::float4 mColor{ 1.0f };
    };

    struct ClusterDraft {
        eastl::vector<ClusterVertex> mVertices{};
        eastl::vector<core::ubyte> mTriangles{}; /**< three corners each */
        core::u32 mFinerGroup{ kVirtualNoIndex };
        core::u32 mCone{};
        bool mIsSolid{}; /**< kVirtualSolidBit */
    };

    struct GroupDraft {
        VirtualGroup mRecord{};
        eastl::vector<ClusterDraft> mClusters{};
    };

    /** The smallest sphere around spheres, each a center and a radius. */
    MKT_NODISCARD auto MergeSpheres( eastl::span<const core::float4> spheres ) -> core::float4;
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_VIRTUAL_GEOMETRY_CLUSTER_DRAFT_HH
