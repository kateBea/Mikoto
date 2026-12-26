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


#ifndef MIKOTO_RENDERER_CORE_VIRTUAL_GEOMETRY_TYPES_HH
#define MIKOTO_RENDERER_CORE_VIRTUAL_GEOMETRY_TYPES_HH

#include <EASTL/array.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/GeometryTypes.hh>

// Virtual geometry: a mesh as clusters of up to 128 triangles at every level of detail. What the GPU reads is
// mirrored in base/VirtualGeometry.slang.

namespace mikoto::renderer {

    // Sizes. A visibility identity names a triangle by group, cluster and place, so these fill its 31 bits.
    inline constexpr core::u32 kVirtualTriangleBits{ 7 };
    inline constexpr core::u32 kVirtualClusterBits{ 5 };
    inline constexpr core::u32 kVirtualGroupBits{ 31 - kVirtualTriangleBits - kVirtualClusterBits };
    inline constexpr core::u32 kVirtualMaxTriangles{ 1u << kVirtualTriangleBits };
    inline constexpr core::u32 kVirtualMaxVertices{ 128 };
    inline constexpr core::u32 kVirtualMaxClusters{ 1u << kVirtualClusterBits }; /**< in a group */
    inline constexpr core::u32 kVirtualMaxGroups{ 1u << kVirtualGroupBits };     /**< in a mesh */
    inline constexpr core::u32 kVirtualMaxWorldGroups{ 1u << 20 };               /**< in a world: views tell which they want with a bit each */
    inline constexpr core::u32 kVirtualNodeWidth{ 16 };                          /**< children of a node */

    /** Pages lie at multiples of this in a mesh and in the pool. */
    inline constexpr core::u32 kVirtualPageAlignment{ 16 };
    inline constexpr core::u32 kVirtualNoIndex{ ~core::u32{} };

    /** In a triangle's identity: it names one of a cluster, not of the mesh's index buffer. */
    inline constexpr core::u32 kVirtualTriangleFlag{ 1u << 31 };

    /** The identity of a cluster's first triangle; the others count up from it. */
    MKT_NODISCARD constexpr auto GetVirtualTriangle( const core::u32 group, const core::u32 cluster ) -> core::u32 {
        return kVirtualTriangleFlag | ( ( ( group << kVirtualClusterBits ) | cluster ) << kVirtualTriangleBits );
    }

    // VirtualMeshRecord::mFlags: what a vertex has besides position, normal and first texture coordinates.
    inline constexpr core::u32 kVirtualUv1Bit{ 1u << 0 };
    inline constexpr core::u32 kVirtualColorBit{ 1u << 1 };

    /**
     * Clusters that get simpler together. mError is what their simpler version is off by, so they are drawn where
     * that would be too much; its sphere encloses the spheres of every finer group it was made from.
     */
    struct alignas( 16 ) VirtualGroup {
        core::float3 mCenter{};
        core::f32 mRadius{};

        core::f32 mError{};
        core::u32 mClusterCount{};
        core::u32 mPage{ kVirtualNoIndex }; /**< where its clusters lie, in units of kVirtualPageAlignment; kVirtualNoIndex: not in memory */
        core::u32 mLevel{};
    };

    /** A node of the tree over a level's groups, with the largest sphere and error below it. */
    struct alignas( 16 ) VirtualNode {
        core::float3 mCenter{};
        core::f32 mRadius{};

        core::f32 mError{};
        core::u32 mFirstChild{};
        core::u32 mChildCount{};
        core::u32 mGroup{ kVirtualNoIndex }; /**< a leaf's */
    };

    /**
     * A cluster at the start of its group's page. Its vertices follow in the page: normals, texture coordinates and
     * colors of each, then the positions as a stream of bits, then three bytes per triangle.
     */
    struct alignas( 16 ) VirtualCluster {
        core::float3 mCenter{};
        core::u32 mFinerGroup{ kVirtualNoIndex }; /**< the group this is the simpler version of; none for the full mesh */

        core::float3 mExtent{};
        core::u32 mCone{}; /**< axis and cutoff of its normals, 8 bits each */

        core::uint2 mOrigin{};   /**< three numbers of 21 bits on the mesh's grid */
        core::u32 mLayout{};     /**< vertices 8, triangles 8, bits of x, y and z 5 each */
        core::u32 mVertices{};   /**< bytes from the page's start */

        core::float4 mUv0{}; /**< smallest, then size */
        core::float4 mUv1{};
    };

    /** A virtual mesh in the world's tables. */
    struct alignas( 16 ) VirtualMeshRecord {
        core::float3 mGridOrigin{};
        core::f32 mGridStep{};

        core::u32 mFirstNode{};
        core::u32 mRootCount{}; /**< nodes 0 to here: a tree per level */
        core::u32 mFirstGroup{};
        core::u32 mFlags{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_VIRTUAL_GEOMETRY_TYPES_HH
