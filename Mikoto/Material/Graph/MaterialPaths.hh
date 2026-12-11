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

#include <yaml-cpp/yaml.h>

namespace mikoto::material::graph {
    /** Rewrites the file paths a saved graph holds ( instance parent, function calls,
     * collection nodes, texture values ) relative to @p directory, the folder of the file
     * being written, so a project folder can move. Paths on another drive stay absolute.
     */
    auto RelativizeGraphPaths( YAML::Node graph, const std::filesystem::path &directory ) -> void;

    /** The inverse: relative paths in a loaded graph become absolute against @p directory,
     * the folder of the file that was read. Absolute paths are left alone.
     */
    auto ResolveGraphPaths( YAML::Node graph, const std::filesystem::path &directory ) -> void;
}// namespace mikoto::material::graph

#endif// MIKOTO_MATERIAL_GRAPH_MATERIAL_PATHS_HH
