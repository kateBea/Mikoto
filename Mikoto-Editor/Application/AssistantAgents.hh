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


#ifndef MIKOTO_EDITOR_APPLICATION_ASSISTANT_AGENTS_HH
#define MIKOTO_EDITOR_APPLICATION_ASSISTANT_AGENTS_HH

#include <EASTL/array.h>
#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>

#include <Panels/AssistantPanel.hh>

#include <Text/LocalizationService.hh>

// The agents that the Assistant panel can start.
namespace mikoto::editor {

    struct AssistantAgentInfo {
        core::cstr mIcon{};
        // Saved with chats and in the preferences.
        core::cstr mKey{};
        // Product names are not translated; the custom entry uses a localization key.
        core::cstr mName{};
        core::cstr mLabelKey{};
        // The ACP adapter or mode each agent ships; the user can change it.
        core::cstr mCommand{};
    };

    inline constexpr eastl::array<AssistantAgentInfo, static_cast<core::usize>( AssistantAgent::COUNT )> kAgents{ {
        { .mIcon = ICON_MD_TERMINAL, .mKey = "claude-code", .mName = "Claude Code", .mCommand = "npx -y @agentclientprotocol/claude-agent-acp" },
        { .mIcon = ICON_MD_CODE, .mKey = "codex", .mName = "Codex", .mCommand = "npx -y @agentclientprotocol/codex-acp" },
        { .mIcon = ICON_MD_DIAMOND, .mKey = "gemini", .mName = "Gemini CLI", .mCommand = "gemini --experimental-acp" },
        { .mIcon = ICON_MD_DATA_OBJECT, .mKey = "opencode", .mName = "OpenCode", .mCommand = "opencode acp" },
        { .mIcon = ICON_MD_EDIT_NOTE, .mKey = "cursor", .mName = "Cursor", .mCommand = "cursor-agent acp" },
        { .mIcon = ICON_MDI_ROBOT, .mKey = "custom", .mLabelKey = "assistant_panel_agent_custom" },
    } };

    MKT_NODISCARD inline auto GetAgentInfo( const AssistantAgent agent ) -> const AssistantAgentInfo & {
        return kAgents[static_cast<core::usize>( agent )];
    }

    MKT_NODISCARD inline auto GetAgentName( const AssistantAgentInfo &info ) -> eastl::string {
        return info.mLabelKey ? MKT_LOC( info.mLabelKey ) : eastl::string{ info.mName };
    }
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_ASSISTANT_AGENTS_HH
