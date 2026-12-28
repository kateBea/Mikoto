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

#ifndef MIKOTO_ASSETS_GLTF_IMPORTER_HH
#define MIKOTO_ASSETS_GLTF_IMPORTER_HH

#include <Assets/Importer.hh>

namespace mikoto::asset {

    /** What a model file holds, without reading its vertices. */
    struct ModelSize {
        core::usize mMeshes{};
        core::usize mInstances{}; /**< how often they are placed, together */
        core::u64 mTriangles{};   /**< of all meshes, each counted once */
        bool mLooksDrawn{};       /**< a character whose textures show without any light, as drawn ones come */

        // Estimates, in bytes.
        core::u64 mClusterBytes{}; /**< on disk, with virtual geometry */
        core::u64 mWholeBytes{};   /**< in main memory while it is imported and kept whole */
    };

    /** Looks into a glTF or GLB file. Reads and parses it, so call it from a worker. */
    MKT_NODISCARD auto GetGltfSize( const filesystem::Path& path ) -> ModelSize;

    /** Reads glTF and GLB files. */
    class GLTFImporter final : public ModelImporter {
    public:
        explicit GLTFImporter( renderer::rhi::IGpuDevice* device );

        auto Import( const ModelLoadDescription& description, ImportedModel& out ) -> void override;
    };
}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_GLTF_IMPORTER_HH
