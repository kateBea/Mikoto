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

#ifndef MIKOTO_ASSETS_HEIGHTMAP_HH
#define MIKOTO_ASSETS_HEIGHTMAP_HH

#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <Assets/Image.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::asset {

    /** Heightmaps hold 2 to kMaxHeightmapSize samples per axis. */
    inline constexpr core::u32 kMinHeightmapSize{ 2 };
    inline constexpr core::u32 kMaxHeightmapSize{ 8192 };

    /** Height samples read from the red channel of an uncompressed RGBA image, in [0, 1] for
     * byte images. Terrain rendering, terrain editing and height field colliders share it.
     */
    struct Heightmap {
        explicit Heightmap( ImageHandle image );

        core::u32 mWidth{};
        core::u32 mHeight{};
        ImageHandle mImage{};

        /** Bilinear height at a normalized position; positions outside [0, 1] clamp to the edge. */
        MKT_NODISCARD auto Sample( core::float2 uv ) const -> core::f32;
    };

    using HeightmapHandle = eastl::shared_ptr<const Heightmap>;

    /** Builds a floating point heightmap from row-major samples. */
    MKT_NODISCARD auto CreateHeightmap( core::u32 width, core::u32 height, const eastl::vector<core::f32> &heights ) -> HeightmapHandle;

}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_HEIGHTMAP_HH
