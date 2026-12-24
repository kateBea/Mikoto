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

#ifndef MIKOTO_RENDERER_TERRAIN_TERRAIN_FILES_HH
#define MIKOTO_RENDERER_TERRAIN_TERRAIN_FILES_HH

#include <Assets/Heightmap.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Renderer/Terrain/TerrainMaps.hh>

namespace mikoto::renderer {

    /** Whether @p file holds bare 16-bit heights ( .r16, .raw ) rather than an image. */
    MKT_NODISCARD auto IsRawTerrainFile( const filesystem::Path &file ) -> bool;

    /** Reads heights as [0, 1]: an image's first channel, or a square of little-endian 16-bit values.
     * @throws core::RuntimeException When the file isn't one. */
    MKT_NODISCARD auto LoadTerrainHeights( const filesystem::Path &file ) -> asset::HeightmapHandle;

    /** Writes 16-bit heights, a grey PNG or bare values by the extension. The heightmap's range runs
     * from black to white. */
    auto SaveTerrainHeights( const filesystem::Path &file, const asset::Heightmap &heights ) -> void;

    /** Writes how much of one material layer every point has, as a grey PNG. */
    auto SaveTerrainLayer( const filesystem::Path &file, const TerrainPaintMap &paint, core::u32 layer ) -> void;

    /** @p paint with one layer taken from a grey image; the others share what it leaves. */
    MKT_NODISCARD auto LoadTerrainLayer( const filesystem::Path &file, const TerrainPaintMap &paint, core::u32 layer ) -> TerrainPaintMapHandle;
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_TERRAIN_TERRAIN_FILES_HH
