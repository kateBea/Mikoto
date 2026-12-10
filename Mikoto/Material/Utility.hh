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

#ifndef MIKOTO_MATERIAL_UTILITY_HH
#define MIKOTO_MATERIAL_UTILITY_HH

#include <yaml-cpp/yaml.h>

#include <Filesystem/Path.hh>
#include <Filesystem/File.hh>

#include <Material/Material.hh>
#include <Material/SurfaceMaterial.hh>

namespace mikoto::material {

    /**
     * @brief Creates the file's material type and loads it through ISerializable.
     * @param file Material file whose cached contents should be read.
     * @return The deserialized material.
     */
    auto LoadMaterial( filesystem::FileHandle file ) -> MaterialHandle;

    /**
     * @brief Returns the material's last successfully saved or loaded file.
     * @param material Material whose source is queried.
     * @return An empty path for a new or cloned material.
     */
    auto GetMaterialSourcePath( const IMaterial& material ) -> const filesystem::Path&;

    /**
     * Finds the shared material folder for a world or prefab without creating it.
     * @param ownerFile World/prefab path; Play snapshots inside .cache stay in that cache.
     * @return Assets/Materials in the owning project, or Assets beside a standalone file.
     */
    MKT_NODISCARD auto GetMaterialAssetDirectory( const filesystem::Path& ownerFile ) -> filesystem::Path;

    /**
     * Selects a material's save destination, rehoming old per-world companion assets.
     * No files are moved or created; existing world references remain readable.
     * @param material Material being saved; explicit non-companion source paths are retained.
     * @param ownerFile World/prefab establishing the project asset directory.
     * @return Existing source, a stable shared path for a legacy asset, or a fresh .mktmtl path.
     */
    MKT_NODISCARD auto GetMaterialSavePath( const IMaterial& material, const filesystem::Path& ownerFile ) -> filesystem::Path;

    /**
     * @brief Allocates a material through its concrete copy constructor without retaining the source file.
     * @param material Material to copy.
     * @return An independent material with no assigned file path.
     */
    auto CloneMaterial( const IMaterial& material ) -> MaterialHandle;

}// namespace mikoto::material

#endif// MIKOTO_MATERIAL_UTILITY_HH
