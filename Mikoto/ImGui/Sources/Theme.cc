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

#include <imgui.h>
#include <imgui_internal.h>

#include <ImGui/Theme.hh>

namespace mikoto::imgui {

    struct ThemeColorInfo {
        core::cstr mName{};
        core::cstr mGroup{};
        ImVec4 mDefault{};
    };

    MKT_NODISCARD static constexpr auto Rgb( const core::u32 red, const core::u32 green, const core::u32 blue, const core::u32 alpha = 255 ) -> ImVec4 {
        constexpr core::f32 kScale{ 1.0f / 255.0f };
        return { static_cast<core::f32>( red ) * kScale, static_cast<core::f32>( green ) * kScale, static_cast<core::f32>( blue ) * kScale, static_cast<core::f32>( alpha ) * kScale };
    }

    // By ThemeColor.
    static constexpr eastl::array<ThemeColorInfo, kThemeColorCount> kColors{ {
        { "Accent", "Widgets", Rgb( 232, 191, 124 ) },
        { "AccentText", "Widgets", Rgb( 47, 41, 32 ) },
        { "Checkbox", "Widgets", Rgb( 11, 11, 11 ) },
        { "PopupBorder", "Widgets", Rgb( 18, 18, 18 ) },
        { "Shadow", "Widgets", Rgb( 0, 0, 0 ) },

        { "Success", "States", Rgb( 89, 209, 117 ) },
        { "Info", "States", Rgb( 77, 163, 245 ) },
        { "Warning", "States", Rgb( 255, 176, 82 ) },
        { "Error", "States", Rgb( 242, 89, 89 ) },

        { "Folder", "Lists", Rgb( 255, 184, 51 ) },
        { "FolderClosed", "Lists", Rgb( 217, 153, 38 ) },
        { "File", "Lists", Rgb( 166, 179, 199 ) },
        { "Prefab", "Lists", Rgb( 158, 219, 153 ) },
        { "TreeGuide", "Lists", Rgb( 82, 82, 82 ) },

        { "AxisX", "Axes", Rgb( 240, 80, 85 ) },
        { "AxisY", "Axes", Rgb( 120, 205, 80 ) },
        { "AxisZ", "Axes", Rgb( 80, 145, 245 ) },
        { "AxisText", "Axes", Rgb( 17, 22, 28 ) },

        { "GizmoActive", "Over the scene", Rgb( 255, 206, 91 ) },
        { "GizmoGuide", "Over the scene", Rgb( 230, 230, 230, 160 ) },
        { "Frustum", "Over the scene", Rgb( 80, 215, 255 ) },
        { "Volume", "Over the scene", Rgb( 255, 176, 64 ) },
        { "Probe", "Over the scene", Rgb( 96, 200, 255 ) },
        { "ProbeProxy", "Over the scene", Rgb( 255, 255, 255, 160 ) },
        { "SnapSource", "Over the scene", Rgb( 255, 170, 40 ) },
        { "SnapTarget", "Over the scene", Rgb( 60, 220, 255 ) },

        { "ViewportBackground", "Viewport tools", Rgb( 0, 0, 0 ) },
        { "ViewportEmpty", "Viewport tools", Rgb( 28, 28, 30 ) },
        { "OverlayBackground", "Viewport tools", Rgb( 37, 39, 42, 230 ) },
        { "OverlayOutline", "Viewport tools", Rgb( 18, 22, 27, 230 ) },
        { "OverlayText", "Viewport tools", Rgb( 240, 240, 240 ) },

        { "GraphHeader", "Graphs", Rgb( 46, 77, 107 ) },
        { "GraphEventHeader", "Graphs", Rgb( 128, 38, 46 ) },
        { "GraphErrorHeader", "Graphs", Rgb( 153, 38, 38 ) },
        { "GraphNodeBorder", "Graphs", Rgb( 115, 115, 120 ) },
        { "GraphNodeActive", "Graphs", Rgb( 110, 184, 130 ) },
        { "GraphLink", "Graphs", Rgb( 235, 235, 235 ) },
        { "GraphLinkDisabled", "Graphs", Rgb( 87, 87, 89 ) },
        { "GraphRead", "Graphs", Rgb( 102, 173, 176 ) },
        { "GraphWrite", "Graphs", Rgb( 194, 166, 117 ) },
        { "PinBool", "Graphs", Rgb( 230, 41, 46 ) },
        { "PinInteger", "Graphs", Rgb( 56, 204, 173 ) },
        { "PinFloat", "Graphs", Rgb( 140, 219, 51 ) },
        { "PinVector", "Graphs", Rgb( 242, 184, 51 ) },
        { "PinColor", "Graphs", Rgb( 242, 115, 51 ) },
        { "PinTexture", "Graphs", Rgb( 38, 166, 242 ) },
        { "PinClosure", "Graphs", Rgb( 77, 217, 115 ) },
        { "PinAny", "Graphs", Rgb( 179, 179, 191 ) },

        { "TimelineBackground", "Timelines", Rgb( 23, 24, 27 ) },
        { "TimelineRuler", "Timelines", Rgb( 36, 38, 42 ) },
        { "TimelineSelectedRow", "Timelines", Rgb( 41, 49, 57 ) },
        { "TimelineLine", "Timelines", Rgb( 52, 55, 60 ) },
        { "TimelineText", "Timelines", Rgb( 165, 173, 184 ) },
        { "TimelineKey", "Timelines", Rgb( 104, 175, 206 ) },
        { "TimelineSelectedKey", "Timelines", Rgb( 255, 192, 92 ) },
        { "TimelinePlayhead", "Timelines", Rgb( 246, 111, 94 ) },

        { "MapEmpty", "Maps", Rgb( 40, 42, 46 ) },
        { "MapContent", "Maps", Rgb( 70, 74, 82 ) },
        { "MapLoaded", "Maps", Rgb( 60, 120, 90 ) },
    } };

    static constexpr eastl::array kSizes{
        ThemeSize{ .mName = "FramePadding", .mPair = &ImGuiStyle::FramePadding, .mMaximum = 20.0f },
        ThemeSize{ .mName = "ItemSpacing", .mPair = &ImGuiStyle::ItemSpacing, .mMaximum = 20.0f },
        ThemeSize{ .mName = "WindowBorderSize", .mValue = &ImGuiStyle::WindowBorderSize, .mMaximum = 2.0f },
        ThemeSize{ .mName = "ChildBorderSize", .mValue = &ImGuiStyle::ChildBorderSize, .mMaximum = 2.0f },
        ThemeSize{ .mName = "FrameBorderSize", .mValue = &ImGuiStyle::FrameBorderSize, .mMaximum = 2.0f },
        ThemeSize{ .mName = "PopupBorderSize", .mValue = &ImGuiStyle::PopupBorderSize, .mMaximum = 2.0f },
        ThemeSize{ .mName = "TabBorderSize", .mValue = &ImGuiStyle::TabBorderSize, .mMaximum = 2.0f },
        ThemeSize{ .mName = "TabBarBorderSize", .mValue = &ImGuiStyle::TabBarBorderSize, .mMaximum = 2.0f },
        ThemeSize{ .mName = "TabBarOverlineSize", .mValue = &ImGuiStyle::TabBarOverlineSize, .mMaximum = 3.0f },
        ThemeSize{ .mName = "TabMinWidthBase", .mValue = &ImGuiStyle::TabMinWidthBase, .mMaximum = 200.0f },
        ThemeSize{ .mName = "WindowRounding", .mValue = &ImGuiStyle::WindowRounding, .mMaximum = 12.0f },
        ThemeSize{ .mName = "ChildRounding", .mValue = &ImGuiStyle::ChildRounding, .mMaximum = 12.0f },
        ThemeSize{ .mName = "FrameRounding", .mValue = &ImGuiStyle::FrameRounding, .mMaximum = 12.0f },
        ThemeSize{ .mName = "PopupRounding", .mValue = &ImGuiStyle::PopupRounding, .mMaximum = 12.0f },
        ThemeSize{ .mName = "GrabRounding", .mValue = &ImGuiStyle::GrabRounding, .mMaximum = 12.0f },
        ThemeSize{ .mName = "ScrollbarRounding", .mValue = &ImGuiStyle::ScrollbarRounding, .mMaximum = 12.0f },
        ThemeSize{ .mName = "TabRounding", .mValue = &ImGuiStyle::TabRounding, .mMaximum = 12.0f },
        ThemeSize{ .mName = "MenuItemRounding", .mValue = &ImGuiStyle::MenuItemRounding, .mMaximum = 12.0f },
        ThemeSize{ .mName = "SelectableRounding", .mValue = &ImGuiStyle::SelectableRounding, .mMaximum = 12.0f },
        ThemeSize{ .mName = "DragDropTargetRounding", .mValue = &ImGuiStyle::DragDropTargetRounding, .mMaximum = 12.0f },
    };

    MKT_NODISCARD static auto MakeDefaultColors() -> eastl::array<ImVec4, kThemeColorCount> {
        eastl::array<ImVec4, kThemeColorCount> colors{};

        for ( core::usize index{}; index < kThemeColorCount; ++index ) {
            colors[index] = kColors[index].mDefault;
        }

        return colors;
    }

    // Engine thread only, like all of the interface.
    static auto ActiveColors() -> eastl::array<ImVec4, kThemeColorCount> & {
        static eastl::array<ImVec4, kThemeColorCount> colors{ MakeDefaultColors() };
        return colors;
    }

    auto Theme::ApplyTo( ImGuiStyle &style ) const -> void {
        for ( int color{}; color < ImGuiCol_COUNT; ++color ) {
            style.Colors[color] = mStyle.Colors[color];
        }

        for ( const auto &size: kSizes ) {
            if ( size.mPair ) {
                style.*size.mPair = mStyle.*size.mPair;
            }
            else {
                style.*size.mValue = mStyle.*size.mValue;
            }
        }
    }

    auto MakeDefaultTheme() -> Theme {
        Theme theme{ .mName = "Mikoto", .mColors = MakeDefaultColors() };
        auto &style{ theme.mStyle };
        ImGui::StyleColorsDark( &style );
        auto *colors{ style.Colors };

        // Neutral gray surfaces, with brighter shades for selection and keyboard focus.
        constexpr ImVec4 panel{ 0.19f, 0.19f, 0.19f, 1.0f };
        constexpr ImVec4 toolbar{ 0.15f, 0.15f, 0.15f, 1.0f };
        constexpr ImVec4 tabStrip{ 0.11f, 0.11f, 0.11f, 1.0f };
        constexpr ImVec4 field{ 0.13f, 0.13f, 0.13f, 1.0f };
        constexpr ImVec4 selection{ 0.28f, 0.28f, 0.28f, 1.0f };
        constexpr ImVec4 selectionHovered{ 0.34f, 0.34f, 0.34f, 1.0f };
        constexpr ImVec4 accent{ 0.52f, 0.52f, 0.52f, 1.0f };

        colors[ImGuiCol_Text] = { 0.86f, 0.86f, 0.86f, 1.0f };
        colors[ImGuiCol_TextDisabled] = { 0.55f, 0.55f, 0.55f, 1.0f };
        colors[ImGuiCol_WindowBg] = panel;
        colors[ImGuiCol_ChildBg] = { 0, 0, 0, 0 };
        colors[ImGuiCol_PopupBg] = { 0.17f, 0.17f, 0.17f, 0.98f };
        colors[ImGuiCol_MenuBarBg] = toolbar;
        colors[ImGuiCol_TitleBg] = tabStrip;
        colors[ImGuiCol_TitleBgActive] = tabStrip;
        colors[ImGuiCol_TitleBgCollapsed] = tabStrip;
        colors[ImGuiCol_Border] = { 0.0f, 0.0f, 0.0f, 1.0f };
        colors[ImGuiCol_BorderShadow] = { 0, 0, 0, 0 };

        colors[ImGuiCol_FrameBg] = field;
        // Checkboxes also use these states: keep checked frames visible on hover/press.
        colors[ImGuiCol_FrameBgHovered] = { 0.30f, 0.30f, 0.30f, 1.0f };
        colors[ImGuiCol_FrameBgActive] = { 0.27f, 0.27f, 0.27f, 1.0f };
        colors[ImGuiCol_Button] = selection;
        colors[ImGuiCol_ButtonHovered] = selectionHovered;
        colors[ImGuiCol_ButtonActive] = selection;
        colors[ImGuiCol_CheckMark] = colors[ImGuiCol_Text];
        colors[ImGuiCol_CheckboxSelectedBg] = selection;
        colors[ImGuiCol_SliderGrab] = { 0.48f, 0.48f, 0.48f, 1.0f };
        colors[ImGuiCol_SliderGrabActive] = accent;

        colors[ImGuiCol_Header] = selection;
        colors[ImGuiCol_HeaderHovered] = selectionHovered;
        colors[ImGuiCol_HeaderActive] = selection;
        colors[ImGuiCol_TableHeaderBg] = { 0.22f, 0.22f, 0.22f, 1.0f };

        // The picked tab is a part of its panel, with a line of the highlight on top: a quiet one where another window has the
        // focus. A hovered tab is in between.
        static constexpr float kHoveredTab{ 0.5f };
        static constexpr float kQuietLine{ 0.45f };
        constexpr ImVec4 highlight{ Rgb( 232, 191, 124 ) };

        colors[ImGuiCol_Tab] = toolbar;
        colors[ImGuiCol_TabHovered] = ImLerp( toolbar, panel, kHoveredTab );
        colors[ImGuiCol_TabActive] = panel;
        colors[ImGuiCol_TabUnfocused] = toolbar;
        colors[ImGuiCol_TabUnfocusedActive] = panel;
        colors[ImGuiCol_TabSelectedOverline] = highlight;
        colors[ImGuiCol_TabDimmedSelectedOverline] = ImLerp( toolbar, highlight, kQuietLine );

        colors[ImGuiCol_ScrollbarBg] = toolbar;
        colors[ImGuiCol_ScrollbarGrab] = { 0.34f, 0.34f, 0.34f, 1.0f };
        colors[ImGuiCol_ScrollbarGrabHovered] = { 0.42f, 0.42f, 0.42f, 1.0f };
        colors[ImGuiCol_ScrollbarGrabActive] = { 0.48f, 0.48f, 0.48f, 1.0f };
        colors[ImGuiCol_Separator] = { 0.12f, 0.12f, 0.12f, 1.0f };
        colors[ImGuiCol_SeparatorHovered] = accent;
        colors[ImGuiCol_SeparatorActive] = accent;
        colors[ImGuiCol_ResizeGrip] = { 0, 0, 0, 0 };
        colors[ImGuiCol_ResizeGripHovered] = selection;
        colors[ImGuiCol_ResizeGripActive] = accent;
        colors[ImGuiCol_NavCursor] = accent;
        colors[ImGuiCol_TextSelectedBg] = selection;
        colors[ImGuiCol_DragDropTarget] = accent;
        colors[ImGuiCol_DockingPreview] = { accent.x, accent.y, accent.z, 0.45f };
        colors[ImGuiCol_DockingEmptyBg] = toolbar;
        colors[ImGuiCol_ModalWindowDimBg] = { 0, 0, 0, 0.65f };

        // Fields, buttons and checkbox squares share the viewport settings' height.
        // ImGui::GetFrameHeight() is font size plus twice the vertical padding.
        style.FramePadding = { 6.0f, 4.0f };
        style.ItemSpacing = { 8.0f, 6.0f };

        // Outline panels while keeping the controls inside them visually lighter.
        style.WindowBorderSize = 1.0f;
        style.ChildBorderSize = 1.0f;
        style.FrameBorderSize = 0.0f;
        style.PopupBorderSize = 1.0f;
        style.TabBorderSize = 0.0f;
        style.TabBarBorderSize = 0.0f;
        style.TabBarOverlineSize = 2.0f;
        style.TabMinWidthBase = 96.0f;

        // Use small corner radii without rounding row selections or drag targets.
        style.FrameRounding = 4.0f;
        style.GrabRounding = 2.0f;
        style.ChildRounding = 0.0f;
        style.WindowRounding = 3.0f;
        style.PopupRounding = 3.0f;
        style.ScrollbarRounding = 1.0f;
        style.TabRounding = 2.0f;
        style.MenuItemRounding = 0.0f;
        style.SelectableRounding = 0.0f;
        style.DragDropTargetRounding = 0.0f;

        return theme;
    }

    auto GetThemeColorName( const ThemeColor color ) -> core::cstr {
        return kColors[static_cast<core::usize>( color )].mName;
    }

    auto GetThemeColorGroup( const ThemeColor color ) -> core::cstr {
        return kColors[static_cast<core::usize>( color )].mGroup;
    }

    auto GetThemeSizes() -> eastl::span<const ThemeSize> {
        return { kSizes.data(), kSizes.size() };
    }

    auto SetActiveThemeColors( const Theme &theme ) -> void {
        ActiveColors() = theme.mColors;
    }

    auto GetColor( const ThemeColor color ) -> const ImVec4 & {
        return ActiveColors()[static_cast<core::usize>( color )];
    }

    auto GetColorU32( const ThemeColor color, const core::f32 alpha ) -> ImU32 {
        auto value{ GetColor( color ) };
        value.w *= alpha;
        return ImGui::GetColorU32( value );
    }

}// namespace mikoto::imgui
