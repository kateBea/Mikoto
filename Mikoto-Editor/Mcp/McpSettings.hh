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


#ifndef MIKOTO_MCP_MCP_SETTINGS_HH
#define MIKOTO_MCP_MCP_SETTINGS_HH

#include <string>

#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor::mcp {

    inline constexpr core::u16 kDefaultPort{ 47800 };

    /** How agents may use the editor; saved in the editor preferences. */
    struct McpSettings {
        /** Starts the server with the editor; the Assistant panel starts it when it hosts an agent. */
        bool mAutoStart{};
        core::u16 mPort{ kDefaultPort };

        /** Only tools that read: nothing an agent does can change the project. */
        bool mReadOnly{};

        /** Tools that run code ( run_lua ) are offered only when allowed. */
        bool mAllowCode{};

        eastl::vector<std::string> mDisabledTools{};

        /** Agents see only the tool search, and load the tools they need from it. */
        bool mToolSearch{};

        /** The command lines that start agents in the Assistant panel, by agent key, where the user changed the default. */
        eastl::vector<eastl::pair<std::string, std::string>> mAgentCommands{};

        MKT_NODISCARD auto operator==( const McpSettings& ) const -> bool = default;
    };
}// namespace mikoto::editor::mcp

#endif// MIKOTO_MCP_MCP_SETTINGS_HH
