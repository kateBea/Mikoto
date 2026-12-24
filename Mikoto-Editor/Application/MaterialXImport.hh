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
// MaterialX import. A .mtlx document is translated into Mikoto's own material
// graph, so the result works everywhere a Mikoto material does: the raster interpreter, the
// compiled path, the path tracer and the compatibility renderer.
//
// - Pattern nodes map onto Mikoto's node library. A MaterialX node Mikoto has no node for is
//   expanded through its node-graph implementation in the MaterialX data library, when it has
//   one; otherwise it is reported and replaced by its default.
// - Surface shaders ( Standard Surface, OpenPBR Surface, glTF PBR, UsdPreviewSurface ) map
//   onto the OpenPBR Surface node. Their other parameters map onto the surface material's own
//   properties when they are constant, and onto the node's pins where a graph drives them.
//
// The importer only runs in the editor; the runtime reads Mikoto's material files.
// =================================================

#ifndef MIKOTO_EDITOR_APPLICATION_MATERIALX_IMPORT_HH
#define MIKOTO_EDITOR_APPLICATION_MATERIALX_IMPORT_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>

#include <Filesystem/Path.hh>

namespace mikoto::editor {

    /** The imported materials and what couldn't be read. */
    struct MaterialXImportResult {
        eastl::vector<filesystem::Path> mMaterials{}; /**< The surface materials written. */
        eastl::vector<eastl::string> mMessages{};    /**< What was approximated or left out, by MaterialX element path. */
    };

    /**
     * Imports every material of a .mtlx document as a Mikoto surface material, written next to
     * the document as "<document>_<material>.mktmtl".
     * Throws when the document or the MaterialX data library cannot be read.
     */
    MKT_NODISCARD auto ImportMaterialX( const filesystem::Path &file ) -> MaterialXImportResult;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_MATERIALX_IMPORT_HH
