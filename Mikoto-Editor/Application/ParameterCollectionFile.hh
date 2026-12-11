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

#ifndef MIKOTO_APPLICATION_PARAMETER_COLLECTION_FILE_HH
#define MIKOTO_APPLICATION_PARAMETER_COLLECTION_FILE_HH

#include <EASTL/optional.h>

#include <Core/Core.hh>

#include <Filesystem/Path.hh>

#include <Material/Graph/MaterialParameterCollection.hh>

namespace mikoto::editor {
    /** Reads a material parameter collection file.
     * @return The collection, or nullopt when the file cannot be read or is not a collection.
     */
    MKT_NODISCARD auto ReadParameterCollection( const filesystem::Path &path ) -> eastl::optional<material::graph::ParameterCollection>;

    /** Writes a collection, adding the extension when the path has none, and tells materials
     * reading collections to pick up the new values.
     * @return The path written; throws when the file cannot be written.
     */
    auto WriteParameterCollection( const material::graph::ParameterCollection &collection, const filesystem::Path &path ) -> filesystem::Path;
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_PARAMETER_COLLECTION_FILE_HH
