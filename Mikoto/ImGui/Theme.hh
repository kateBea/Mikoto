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

// The editor's look as data: Dear ImGui's colours and sizes, and the named colours the editor
// draws with itself ( the accent, states, axes, viewport tools, graphs and timelines ). One theme
// is active at a time; widgets and panels ask for its colours when they draw.

#ifndef MIKOTO_IMGUI_THEME_HH
#define MIKOTO_IMGUI_THEME_HH

#include <EASTL/array.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::imgui {

    /** The colours the editor draws with besides Dear ImGui's own. */
    enum class ThemeColor : core::u8 {
        // Selection and widgets.
        eAccent,
        eAccentText,
        eCheckbox,
        ePopupBorder,
        eShadow,

        // States.
        eSuccess,
        eInfo,
        eWarning,
        eError,

        // Lists of actors and files.
        eFolder,
        eFolderClosed,
        eFile,
        ePrefab,
        eTreeGuide,

        // Axes.
        eAxisX,
        eAxisY,
        eAxisZ,
        eAxisText,

        // Drawn over the scene.
        eGizmoActive,
        eGizmoGuide,
        eFrustum,
        eVolume,
        eProbe,
        eProbeProxy,
        eSnapSource,
        eSnapTarget,

        // The viewport's tools.
        eViewportBackground,
        eViewportEmpty,
        eOverlayBackground,
        eOverlayDivider,
        eOverlayOutline,
        eOverlayText,

        // Graph editors.
        eGraphHeader,
        eGraphEventHeader,
        eGraphErrorHeader,
        eGraphNodeBorder,
        eGraphNodeActive,
        eGraphLink,
        eGraphLinkDisabled,
        eGraphRead,
        eGraphWrite,
        ePinBool,
        ePinInteger,
        ePinFloat,
        ePinVector,
        ePinColor,
        ePinTexture,
        ePinClosure,
        ePinAny,

        // Timelines.
        eTimelineBackground,
        eTimelineRuler,
        eTimelineSelectedRow,
        eTimelineLine,
        eTimelineText,
        eTimelineKey,
        eTimelineSelectedKey,
        eTimelinePlayhead,

        // Top-down maps.
        eMapEmpty,
        eMapContent,
        eMapLoaded,

        eCount,
    };

    inline constexpr core::usize kThemeColorCount{ static_cast<core::usize>( ThemeColor::eCount ) };

    /** One number or pair of ImGuiStyle a theme sets. */
    struct ThemeSize {
        core::cstr mName{};// as ImGuiStyle names it
        float ImGuiStyle::*mValue{};
        ImVec2 ImGuiStyle::*mPair{};
        float mMaximum{};
    };

    struct Theme {
        eastl::string mName{};

        // Only its colours and the sizes GetThemeSizes lists belong to the theme.
        ImGuiStyle mStyle{};
        eastl::array<ImVec4, kThemeColorCount> mColors{};

        /** Puts the theme's colours and sizes into @p style and leaves the rest of it. */
        auto ApplyTo( ImGuiStyle &style ) const -> void;
    };

    /** The theme the editor starts with, and what a theme file leaves out. */
    MKT_NODISCARD auto MakeDefaultTheme() -> Theme;

    /** The colour's name in theme files: Accent, AxisX. */
    MKT_NODISCARD auto GetThemeColorName( ThemeColor color ) -> core::cstr;

    /** The heading a theme editor lists the colour under. */
    MKT_NODISCARD auto GetThemeColorGroup( ThemeColor color ) -> core::cstr;

    MKT_NODISCARD auto GetThemeSizes() -> eastl::span<const ThemeSize>;

    /** Makes @p theme's named colours the ones in use. Its style goes into ImGui's with ApplyTo,
     * between frames.
     */
    auto SetActiveThemeColors( const Theme &theme ) -> void;

    /** A colour of the active theme. */
    MKT_NODISCARD auto GetColor( ThemeColor color ) -> const ImVec4 &;

    /** The same for draw lists, its opacity times @p alpha and the style's global one. */
    MKT_NODISCARD auto GetColorU32( ThemeColor color, core::f32 alpha = 1.0f ) -> ImU32;

}// namespace mikoto::imgui

#endif// MIKOTO_IMGUI_THEME_HH
