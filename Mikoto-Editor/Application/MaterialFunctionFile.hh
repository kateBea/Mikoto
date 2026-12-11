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

#ifndef MIKOTO_APPLICATION_MATERIAL_FUNCTION_FILE_HH
#define MIKOTO_APPLICATION_MATERIAL_FUNCTION_FILE_HH

#include <EASTL/optional.h>

#include <Core/Core.hh>

#include <Filesystem/Path.hh>

#include <Material/Graph/MaterialDocument.hh>

namespace mikoto::editor {
    /** Reads a material function file.
     * @return The function, or nullopt when the file cannot be read or holds a material.
     */
    MKT_NODISCARD auto ReadMaterialFunction( const filesystem::Path &path ) -> eastl::optional<material::graph::MaterialDocument>;

    /** Writes a material function, adding the extension when the path has none.
     * @return The path written; throws when the file cannot be written.
     */
    auto WriteMaterialFunction( const material::graph::MaterialDocument &function, const filesystem::Path &path ) -> filesystem::Path;
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_MATERIAL_FUNCTION_FILE_HH
