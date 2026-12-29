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

#ifndef MIKOTO_MATERIAL_GRAPH_MATERIAL_PATHS_HH
#define MIKOTO_MATERIAL_GRAPH_MATERIAL_PATHS_HH

#include <filesystem>

#include <Core/YamlParser.hh>

namespace mikoto::material::graph {
    /**
     * Rewrites the file paths a saved graph holds ( instance parent, function calls, collection
     * nodes, textures ) as filesystem::MakeSavedPath names them, before writing.
     *
     * @param graph The graph's document; may be missing.
     * @param directory The folder of the file being written.
     */
    auto RelativizeGraphPaths( yaml::Node graph, const std::filesystem::path &directory ) -> void;

    /** The inverse, after reading a file in @p directory: every path becomes absolute. */
    auto ResolveGraphPaths( yaml::Node graph, const std::filesystem::path &directory ) -> void;

    /** RelativizeGraphPaths for all of a material's saved properties, its graph included. */
    auto RelativizeMaterialPaths( yaml::Node properties, const std::filesystem::path &directory ) -> void;

    /** ResolveGraphPaths for all of a material's saved properties, its graph included. */
    auto ResolveMaterialPaths( yaml::Node properties, const std::filesystem::path &directory ) -> void;
}// namespace mikoto::material::graph

#endif// MIKOTO_MATERIAL_GRAPH_MATERIAL_PATHS_HH
