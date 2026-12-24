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

#ifndef MIKOTO_APPLICATION_TOOLBAR_HH
#define MIKOTO_APPLICATION_TOOLBAR_HH

#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor {

    /**
     * One tool: an icon, a label beside it, and an arrow that opens a menu. Any but the icon can be left out.
     * Without mClick the whole tool opens the menu.
     */
    struct ToolbarItem {
        core::cstr mId{};
        eastl::string mIcon{};
        eastl::string mLabel{};
        eastl::string mWidestLabel{}; /**< Reserves room for a label that changes all the time. */
        eastl::string mTooltip{};

        eastl::function<void()> mClick{};
        eastl::function<void()> mMenu{};
        core::f32 mMenuWidth{}; /**< At the default font size; zero fits the contents. */

        bool mIsActive{};
        bool mIsEnabled{ true };
        bool mAlwaysShowsLabel{}; /**< Also when the toolbar is compact. */
    };

    /** Which way a toolbar's tools follow each other. */
    enum class ToolbarDirection : core::u8 {
        eHorizontal,
        eVertical /**< Icons only: a tool with a click and a menu opens the menu on a right click. */
    };

    /** A flat line of tools, over the viewport or on top of a window. Built every frame, so its size is known before it is drawn. */
    class Toolbar final {
    public:
        // Sizes at the default font size.
        static constexpr core::f32 kItemHeight{ 26.0f };
        static constexpr core::f32 kItemWidth{ 28.0f };
        static constexpr core::f32 kInset{ 3.0f };
        static constexpr core::f32 kRounding{ 3.0f }; /**< Of the tools and of what is behind them. */
        static constexpr core::f32 kHeight{ kItemHeight + 2.0f * kInset };

        explicit Toolbar( ToolbarDirection direction = ToolbarDirection::eHorizontal );

        auto Add( ToolbarItem item ) -> void;

        /** Dots that show where to drag the toolbar; whoever draws it moves it. */
        auto AddHandle() -> void;

        /** A line between the last tool and the next one. */
        auto AddDivider() -> void;

        /** Draws the tools, not what is behind them. @return Whether the mouse is on a tool or a menu is open. */
        auto Draw( const ImVec2 &minimum, bool compact ) const -> bool;

        /** @param compact Leaves out the labels, as a vertical toolbar always does. */
        MKT_NODISCARD auto GetSize( bool compact ) const -> ImVec2;

    private:
        // [Internal types]
        enum class EntryKind : core::u8 {
            eTool,
            eHandle,
            eDivider
        };

        struct Entry {
            EntryKind mKind{};
            ToolbarItem mItem{};
        };

    private:
        // [Internal usage]
        auto DrawItem( const ToolbarItem &item, const ImVec2 &minimum, bool compact ) const -> bool;
        auto DrawMenu( const ToolbarItem &item, const ImVec2 &minimum, const ImVec2 &maximum ) const -> bool;

        MKT_NODISCARD auto IsVertical() const -> bool;
        MKT_NODISCARD auto GetEntrySize( const Entry &entry, bool compact ) const -> ImVec2;

    private:
        eastl::vector<Entry> mEntries{};
        ToolbarDirection mDirection{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_TOOLBAR_HH
