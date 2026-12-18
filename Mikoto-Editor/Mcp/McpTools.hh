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


#ifndef MIKOTO_MCP_MCP_TOOLS_HH
#define MIKOTO_MCP_MCP_TOOLS_HH

#include <Mcp/McpCatalog.hh>

namespace mikoto::editor {
    struct EditorContext;
}

// Each group registers its tools next to the editor code it uses.
namespace mikoto::editor::mcp {
    auto RegisterSessionTools( Catalog& catalog, EditorContext& context ) -> void;
    auto RegisterSceneTools( Catalog& catalog, EditorContext& context ) -> void;
    auto RegisterAssetTools( Catalog& catalog, EditorContext& context ) -> void;
    auto RegisterScriptTools( Catalog& catalog, EditorContext& context ) -> void;
    auto RegisterPlayTools( Catalog& catalog, EditorContext& context ) -> void;
    auto RegisterViewTools( Catalog& catalog, EditorContext& context ) -> void;
    auto RegisterDiagnosticTools( Catalog& catalog, EditorContext& context ) -> void;
    auto RegisterHistoryTools( Catalog& catalog, EditorContext& context ) -> void;

    /** @brief Documentation, project instructions and agent memory as resources. */
    auto RegisterResources( Catalog& catalog, EditorContext& context ) -> void;
}// namespace mikoto::editor::mcp

#endif// MIKOTO_MCP_MCP_TOOLS_HH
