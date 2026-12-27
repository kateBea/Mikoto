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


#ifndef MIKOTO_RENDERER_VIRTUAL_GEOMETRY_SURFACE_VOXELS_HH
#define MIKOTO_RENDERER_VIRTUAL_GEOMETRY_SURFACE_VOXELS_HH

#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/VirtualGeometry/ClusterDraft.hh>
#include <Renderer/VirtualGeometry/VirtualMeshBuilder.hh>

// Levels of detail for crowns, hedges and all else made of many loose pieces. Simplified triangles lose what such things
// cover, since pieces vanish one by one. Here space is cut into voxels instead, and each voxel keeps one triangle that
// stands for all the surface in it: as large as that, turned like one of its pieces, with that one's color and normal.
// Drawn where a voxel covers about a pixel, together they cover as much as the original, and light falls on them alike.
//
// The choice among pieces is that of Cook and others, "Stochastic Simplification of Aggregate Detail", 2007:
// https://graphics.pixar.com/library/StochasticSimplification/paper.pdf
// Voxels of about a pixel, where they are off by less than triangles, as in Nanite Foliage:
// https://dev.epicgames.com/documentation/en-us/unreal-engine/nanite-foliage

namespace mikoto::renderer {

    /** A piece of surface that stands for all of the surface around it. */
    struct SurfaceSample {
        core::float3 mPosition{};
        core::float3 mFacing{}; /**< the triangle's own normal */
        core::float3 mNormal{}; /**< for shading */
        core::float2 mUv0{};
        core::float2 mUv1{};
        core::float4 mColor{ 1.0f };
        core::f32 mArea{};
        core::f32 mUvStep{};     /**< how far the texture coordinates go along a meter */
        core::f32 mAlignment{ 1.0f }; /**< 1 where all that it stands for faces one way, 0 where it faces every way */
    };

    /** Spreads samples over a cluster, dense enough to merge them into voxels of @p size, and leaves out what is cut away. */
    auto SampleSurface( const ClusterDraft &cluster, core::f32 size, const VirtualMeshCutout &cutout, eastl::vector<SurfaceSample> &samples ) -> void;

    /** One sample for each voxel of @p size that has any. */
    MKT_NODISCARD auto MergeSamples( eastl::span<const SurfaceSample> samples, core::f32 size ) -> eastl::vector<SurfaceSample>;

    /** Clusters of voxels at every level of detail, each with voxels twice as large as the one before. */
    class VoxelLevels final {
    public:
        /** @param size Of the finest voxels. */
        explicit VoxelLevels( core::f32 size );

        /**
         * Voxels that take the place of a group.
         *
         * @param group What the group is called.
         * @param sphere The group's sphere in the mesh's space, a center and a radius.
         * @param error The group's error in that space.
         * @param size Of these voxels.
         */
        auto Add( eastl::span<const SurfaceSample> samples, core::u32 group, const core::float4 &sphere, core::f32 error, core::f32 size ) -> void;

        /**
         * @param firstGroup What the first of the new groups is called; the others count up from it.
         * @param firstLevel Of the new groups.
         */
        MKT_NODISCARD auto Build( core::u32 firstGroup, core::u32 firstLevel ) -> eastl::vector<GroupDraft>;

    private:
        // [Internal types]
        struct Cluster {
            eastl::vector<SurfaceSample> mSamples{};
            core::u32 mFinerGroup{ kVirtualNoIndex };
            core::float4 mSphere{}; /**< around the finer group's too */
            core::f32 mError{};     /**< of the finer group */
            core::f32 mSize{};
        };

    private:
        // [Internal usage]
        static auto Cut( eastl::span<const SurfaceSample> samples, const Cluster &like, eastl::vector<Cluster> &clusters ) -> void;
        MKT_NODISCARD static auto Draw( const Cluster &cluster ) -> ClusterDraft;

    private:
        core::f32 mSize{};
        eastl::vector<Cluster> mClusters{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_VIRTUAL_GEOMETRY_SURFACE_VOXELS_HH
