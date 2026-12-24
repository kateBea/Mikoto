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
// pbrt-v4 scene export.
//
// Writes the active scene as a pbrt-v4 scene file with one binary PLY per mesh, so a reference
// render can be checked against pbrt itself: the same camera, meshes, lights and an approximation
// of each OpenPBR material in pbrt's own models ( diffuse under a dielectric interface, conductor,
// dielectric ). Lights keep their photometric units, which pbrt-v4 reads as such: an area light's
// "scale" is its luminance in nits, a point or spot light's its intensity in candela and a distant
// light's "illuminance" lux.
// https://pbrt.org/fileformat-v4
// =================================================

#ifndef MIKOTO_EDITOR_APPLICATION_PBRT_EXPORT_HH
#define MIKOTO_EDITOR_APPLICATION_PBRT_EXPORT_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::editor {

    /** The view a pbrt export renders: a pinhole camera and pbrt's sampling budget. */
    struct PbrtExportView {
        core::float3 mPosition{};
        core::float3 mForward{ 0.0f, 0.0f, -1.0f };
        core::f32 mVerticalFieldOfView{ 60.0f }; /**< degrees */
        core::uint2 mResolution{ 1280, 720 };
        core::u32 mSamples{ 1024 };
        core::u32 mMaxDepth{ 5 };
    };

    /** The written scene, and what pbrt can't show. */
    struct PbrtExportResult {
        filesystem::Path mScene{};                 /**< the .pbrt file written */
        core::u32 mMeshes{};                       /**< PLY files written */
        core::u32 mLights{};                       /**< light sources written, area lights included */
        eastl::vector<eastl::string> mMessages{};  /**< what pbrt cannot express, once per kind */
    };

    /**
     * Exports @p world seen from @p view into @p folder: "scene.pbrt" and a "geometry" folder of PLY
     * meshes. Material textures are referenced where they are, by absolute path. Throws when the
     * folder cannot be written.
     */
    MKT_NODISCARD auto ExportPbrtScene( const scene::World &world, const PbrtExportView &view, const filesystem::Path &folder ) -> PbrtExportResult;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_PBRT_EXPORT_HH
