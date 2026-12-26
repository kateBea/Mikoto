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

#ifndef MIKOTO_RENDERER_CLOUDS_CLOUD_VOLUME_IO_HH
#define MIKOTO_RENDERER_CLOUDS_CLOUD_VOLUME_IO_HH

#include <Filesystem/Path.hh>

#include <Renderer/Clouds/CloudDensityBaker.hh>

namespace mikoto::renderer {

    /** Owns sampled voxels, source-space bounds and a density restoration factor. */
    struct CloudImportedVolume {
        CloudLayerGrid mGrid{};
        /** Source bounds describe voxel spacing; runtime placement is independent. */
        core::float3 mWorldMinimum{};
        core::float3 mWorldMaximum{ 1 };
        core::f32 mDensityMultiplier{ 1 }; /**< Restores density values above the normalized voxel range. */
    };

    /** Where the values of a VDB file are, in its own space. */
    struct VdbExtent {
        core::float3 mMinimum{};
        core::float3 mMaximum{};
        core::f32 mVoxelSize{};              /**< the finest channel's */
        eastl::vector<core::f32> mPeaks{};   /**< the highest value of each channel */
        bool mIsEmpty{ true };
    };

    /** A box of voxels to fill from a VDB file. */
    struct VdbSampling {
        core::float3 mOrigin{}; /**< the middle of the first voxel, in the file's space */
        core::float3 mStepX{};  /**< from one voxel to the next along each side of the box */
        core::float3 mStepY{};
        core::float3 mStepZ{};
        core::uint3 mSize{};
    };

    /**
     * CPU authoring interchange; imported grids retain no VDB trees or file storage.
     * VDB operations require MIKOTO_ENABLE_OPENVDB (cloud-authoring); TGA import does not.
     * @see https://www.openvdb.org/documentation/doxygen/codeExamples.html
     */
    class CloudVolumeIO final {
    public:
        /**
         * Returns all VDB grid names from metadata without loading voxel trees.
         * @throws If OpenVDB is disabled or the file cannot be read.
         */
        MKT_NODISCARD static auto ListVdbGrids( const filesystem::Path &path ) -> eastl::vector<eastl::string>;

        /**
         * Resamples float/double fog channels into a shared Y-up world-space grid.
         * Preserves aspect ratio and channel transforms; density is required when no profile grid is found.
         * @param settings Channel selection and maximum per-axis resolution (1..256).
         * @return Owned voxels, source bounds and a multiplier restoring normalized density.
         * @throws On read errors, missing required channels, level sets, non-affine transforms or disabled OpenVDB.
         */
        MKT_NODISCARD static auto ImportVdb( const filesystem::Path &path, const CloudVolumeImportSettings &settings = {} ) -> CloudImportedVolume;

        /** @throws As ImportVdb does. A file without any values is empty, not an error. */
        MKT_NODISCARD static auto GetVdbExtent( const filesystem::Path &path, const eastl::vector<eastl::string> &grids ) -> VdbExtent;

        /** The channels' values at the voxels of a box, x fastest, then y; not below 0. @throws As ImportVdb does. */
        MKT_NODISCARD static auto SampleVdb( const filesystem::Path &path, const eastl::vector<eastl::string> &grids, const VdbSampling &sampling ) -> eastl::vector<eastl::vector<core::f32>>;

        /**
         * Imports matching numbered TGA siblings of path in numeric order, without gamma conversion.
         * settings.mSliceLayout selects RGB profile/type/density or RGBA distance/profile/type/density; distance is discarded.
         * Image X/Y map to volume X/Y, respecting TGA orientation; slice order maps to Z.
         * @return Owned voxels with unit spacing and bounds [0, dimensions].
         * @throws On unreadable slices, duplicate/missing indices, invalid layouts or dimensions beyond settings.mMaxResolution.
         */
        MKT_NODISCARD static auto ImportSlices( const filesystem::Path &path, const CloudVolumeImportSettings &settings = {} ) -> CloudImportedVolume;

        /**
         * Writes dimensional_profile, detail_type and density_scale as float fog grids.
         * Uses volume bounds for physical spacing/origin and restores density with mDensityMultiplier.
         * @throws If OpenVDB is disabled or the destination cannot be written.
         */
        static auto ExportVdb( const filesystem::Path &path, const CloudImportedVolume &volume ) -> void;
    };

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CLOUDS_CLOUD_VOLUME_IO_HH
