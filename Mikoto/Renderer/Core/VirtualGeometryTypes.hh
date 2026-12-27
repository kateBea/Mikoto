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
    inline constexpr core::u32 kVirtualMaxWorldGroups{ 1u << 22 };               /**< in a world, enough for five billion triangles: views tell which they want with a bit each */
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

    // VirtualMeshRecord::mFlags: what a vertex has besides position and normal.
    inline constexpr core::u32 kVirtualUv1Bit{ 1u << 0 };
    inline constexpr core::u32 kVirtualColorBit{ 1u << 1 };
    inline constexpr core::u32 kVirtualUv0Bit{ 1u << 2 };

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

    /**
     * A node of the tree over a level's groups, with the largest sphere and error below it. In a mesh with parts, one more
     * tree stands over those: a node without children and without a group names the part mFirstChild.
     */
    struct alignas( 16 ) VirtualNode {
        core::float3 mCenter{};
        core::f32 mRadius{};

        core::f32 mError{};
        core::u32 mFirstChild{};
        core::u32 mChildCount{};
        core::u32 mGroup{ kVirtualNoIndex }; /**< a leaf's */
    };

    /**
     * A part of a mesh made of building blocks: a block, and where it stands. Blocks have groups, nodes and pages in the
     * tables of the mesh like its own, but once for all of their parts, and in a space of their own.
     *
     * The groups of a mesh that a triangle's identity can name are those of every part, one part after the other, and then
     * the mesh's own. So parts share what is stored but not what they are called.
     */
    struct alignas( 16 ) VirtualPart {
        core::float4 mRows[3]{}; /**< from the block's space to the mesh's */

        core::u32 mFirstIdentity{}; /**< what its first group is called */
        core::u32 mFirstGroup{};    /**< of its block, in the mesh's table */
        core::u32 mFirstNode{};     /**< of its block; the roots come first */
        core::u32 mRootCount{};
    };

    // VirtualCluster::mLayout: what the material cuts out doesn't count here, since the triangles leave it out already.
    inline constexpr core::u32 kVirtualSolidBit{ 1u << 31 };

    /**
     * A cluster at the start of its group's page. Its vertices follow in the page: normals, texture coordinates and
     * colors of each, then the positions as a stream of bits, then three bytes per triangle.
     */
    struct alignas( 16 ) VirtualCluster {
        core::float3 mCenter{};
        core::u32 mFinerGroup{ kVirtualNoIndex }; /**< what this is the simpler version of; none for the full mesh. A block counts from its own first group */

        core::float3 mExtent{};
        core::u32 mCone{}; /**< axis and cutoff of its normals, 8 bits each */

        core::uint2 mOrigin{};   /**< three numbers of 21 bits on the mesh's grid */
        core::u32 mLayout{};     /**< vertices 8, triangles 8, bits of x, y and z 5 each, kVirtualSolidBit */
        core::u32 mVertices{};   /**< bytes from the page's start */

        core::float4 mUv0{}; /**< smallest, then size */
        core::float4 mUv1{};
    };

    /** A virtual mesh in the world's tables. */
    struct alignas( 16 ) VirtualMeshRecord {
        core::float3 mGridOrigin{};
        core::f32 mGridStep{};

        core::u32 mFirstNode{};
        core::u32 mRootCount{}; /**< nodes 0 to here: a tree per level, and one over the parts */
        core::u32 mFirstGroup{};
        core::u32 mFlags{};

        core::u32 mFirstPart{};      /**< in the table of parts */
        core::u32 mFirstOwner{};     /**< behind them, in rows of the same size: the part of each identity below mPartIdentities */
        core::u32 mPartIdentities{}; /**< from here on, identities name the mesh's own groups */
        core::u32 mBlockGroups{};    /**< rows before the mesh's own */
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_VIRTUAL_GEOMETRY_TYPES_HH
