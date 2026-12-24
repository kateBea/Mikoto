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
// MaterialX export and validation.
//
// Export writes a Mikoto surface material as a .mtlx document for Blender, Houdini and USD
// tools: the OpenPBR Surface node becomes an OpenPBR or Standard Surface shader, the graph feeding it a node
// graph of MaterialX standard nodes ( the inverse of MaterialXImport's table ), parameters
// become node-graph inputs, and the material's own lobes ( coat, sheen, transmission,
// subsurface, thin film, specular ) become Standard Surface inputs.
//
// Validation imports every .mtlx under a folder, exports each result back and validates the
// exported document against the MaterialX data library, then writes a report beside the
// folder's documents. Rendering the set in raster and path tracing is the visual half.
// =================================================

#ifndef MIKOTO_EDITOR_APPLICATION_MATERIALX_EXPORT_HH
#define MIKOTO_EDITOR_APPLICATION_MATERIALX_EXPORT_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>

#include <Filesystem/Path.hh>

#include <Application/BackgroundTasks.hh>

namespace mikoto::editor {

    /** The surface shader an export writes: OpenPBR, whose lobes Mikoto's match, or Autodesk Standard Surface. */
    enum class MaterialXTarget {
        eOpenPbr,
        eStandardSurface,
    };

    /** The written file and what couldn't be expressed in MaterialX. */
    struct MaterialXExportResult {
        filesystem::Path mFile{};                 /**< The .mtlx document written. */
        eastl::vector<eastl::string> mMessages{}; /**< What MaterialX could not express, and validation. */
    };

    /**
     * Exports a Mikoto surface material ( .mktmtl ) as @p target, by default "<material>.mtlx"
     * next to it, with @p surface as its shader. Throws when the material cannot be read or the
     * MaterialX data library is missing.
     */
    MKT_NODISCARD auto ExportMaterialX( const filesystem::Path &material, const filesystem::Path &target = {},
        MaterialXTarget surface = MaterialXTarget::eOpenPbr ) -> MaterialXExportResult;

    /**
     * Round-trips every .mtlx under @p folder ( import beside each document, export into
     * "materialx-validation/", validate ) and writes "materialx-validation.txt" in it.
     * @param progress Optional: told the document count, then each document as it starts and ends.
     * @return The report's path.
     */
    MKT_NODISCARD auto ValidateMaterialXFolder( const filesystem::Path &folder, BackgroundTaskProgress *progress = nullptr ) -> filesystem::Path;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_MATERIALX_EXPORT_HH
