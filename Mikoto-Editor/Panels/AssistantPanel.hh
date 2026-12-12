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

#ifndef MIKOTO_PANELS_ASSISTANT_PANEL_HH
#define MIKOTO_PANELS_ASSISTANT_PANEL_HH

#include <EASTL/array.h>
#include <EASTL/string.h>

#include <Panels/Panel.hh>

namespace mikoto::editor {
    /** @brief Coding agents the assistant can talk to. Only the interface exists so far. */
    enum class AssistantAgent : core::u8 {
        eMikoto,
        eClaudeCode,
        eCodex,
        eCursor,
        eOpenCode,
        eAntigravity,
        eCustom,
        COUNT,
    };

    struct AssistantPanelCreateInfo {
        eastl::string mGroup{ "Tools" };
        bool mIsToggleable{ true };
    };

    /** @brief Chat panel for an editor assistant: agent picker, chat list, prompt and empty state.
     *  Nothing is sent anywhere yet; the backend is wired up in a later change. */
    class AssistantPanel final : public Panel {
    public:
        static constexpr core::usize kPromptCapacity{ 4096 };

        explicit AssistantPanel( const AssistantPanelCreateInfo& info );
        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        /** @brief Draws the left column: agent picker and the chat list. */
        auto DrawSidebar() -> void;
        /** @brief Draws the agent button and its popup.
         * @param width Button width, or zero to fit the label.
         */
        auto DrawAgentPicker( core::f32 width ) -> void;
        /** @brief Draws the chat header: sidebar toggle, chat title and the options menu. */
        auto DrawHeader() -> void;
        /** @brief Draws the empty chat: agent title, prompt box and what the assistant can do. */
        auto DrawEmptyChat() -> void;
        /** @brief Draws the prompt box with its placeholder and send button.
         * @param width Width of the box.
         */
        auto DrawPrompt( core::f32 width ) -> void;
        /** @brief Draws the disclaimer pinned to the bottom of the chat. */
        auto DrawFooter() -> void;

        AssistantAgent mAgent{ AssistantAgent::eMikoto };
        eastl::array<char, kPromptCapacity> mPrompt{};
        bool mShowSidebar{ true };
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_ASSISTANT_PANEL_HH
