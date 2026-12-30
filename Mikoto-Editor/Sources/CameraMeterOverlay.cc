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

#include <glm/glm.hpp>

#include <Application/CameraMeterOverlay.hh>

#include <Core/String.hh>

#include <ImGui/IconsMaterialDesignIcons.h>

#include <Scene/SceneCamera.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using scene::SceneCamera;

    // In font sizes.
    static constexpr f32 kWidth{ 2.9f };
    static constexpr f32 kBarWidth{ 0.28f };
    static constexpr f32 kBarHeight{ 11.0f };
    static constexpr f32 kPadding{ 0.7f };
    static constexpr f32 kLineGap{ 0.35f };
    static constexpr f32 kMargin{ 2.0f };
    static constexpr f32 kRounding{ 0.12f };
    static constexpr f32 kNumberSize{ 0.82f };
    static constexpr f32 kUnitSize{ 0.74f };
    static constexpr f32 kUnitOpacity{ 0.63f };

    static auto FormatNumber( const f32 value ) -> eastl::string {
        if ( value >= 100.0f ) {
            return string::Format( "{:.0f}", value );
        }

        return value >= 1.0f ? string::Format( "{:.1f}", value ) : string::Format( "{:.2f}", value );
    }

    // Every tenfold takes the same part of the bar.
    static auto GetShare( const f32 value, const f32 least, const f32 most ) -> f32 {
        return glm::clamp( glm::log( value / least ) / glm::log( most / least ), 0.0f, 1.0f );
    }

    auto GetSpeedMeter( const SceneCamera &camera ) -> CameraMeter {
        const auto speed{ camera.GetMovementSpeed() };

        return {
            .mIcon = ICON_MDI_RUN_FAST,
            .mNumber = FormatNumber( speed ),
            .mUnit = "u/s",
            .mColor = imgui::ThemeColor::eAccent,
            .mShare = GetShare( speed, SceneCamera::kSlowestMovement, SceneCamera::kFastestMovement ),
        };
    }

    auto GetDistanceMeter( const SceneCamera &camera ) -> CameraMeter {
        const auto distance{ camera.GetOrbitDistance() };

        return {
            .mIcon = ICON_MDI_MAGNIFY,
            .mNumber = FormatNumber( distance ),
            .mUnit = "u",
            .mColor = imgui::ThemeColor::eInfo,
            .mShare = GetShare( distance, SceneCamera::kShortestOrbit, SceneCamera::kLongestOrbit ),
        };
    }

    auto DrawCameraMeter( const CameraMeter &meter, const f32 opacity, const ImVec2 &minimum, const ImVec2 &maximum ) -> void {
        const auto unit{ ImGui::GetFontSize() };
        const auto padding{ kPadding * unit };
        const auto textHeight{ ( 1.0f + kNumberSize + kUnitSize + 2.0f * kLineGap ) * unit };

        const ImVec2 size{ kWidth * unit, kBarHeight * unit + textHeight + 3.0f * padding };
        const ImVec2 end{ maximum.x - kMargin * unit, maximum.y - kMargin * unit };
        const ImVec2 corner{ end.x - size.x, end.y - size.y };
        const auto center{ ( corner.x + end.x ) * 0.5f };

        const auto outline{ imgui::GetColorU32( imgui::ThemeColor::eOverlayOutline, opacity ) };
        const auto color{ imgui::GetColorU32( meter.mColor, opacity ) };

        auto &draw{ *ImGui::GetWindowDrawList() };
        draw.PushClipRect( minimum, maximum, true );
        draw.AddRectFilled( corner, end, imgui::GetColorU32( imgui::ThemeColor::eOverlayBackground, opacity ), kRounding * unit );
        draw.AddRect( corner, end, outline, kRounding * unit );

        const auto barWidth{ kBarWidth * unit };
        const ImVec2 barMinimum{ center - barWidth * 0.5f, corner.y + padding };
        const ImVec2 barMaximum{ center + barWidth * 0.5f, barMinimum.y + kBarHeight * unit };
        const auto filled{ meter.mShare * ( barMaximum.y - barMinimum.y ) };
        draw.AddRectFilled( barMinimum, barMaximum, outline );
        draw.AddRectFilled( { barMinimum.x, barMaximum.y - filled }, barMaximum, color );

        // One line below the other, each in the middle.
        auto top{ barMaximum.y + padding };
        const auto addText{ [&]( const cstr text, const f32 share, const ImU32 ink ) -> void {
            auto *font{ ImGui::GetFont() };
            const auto fontSize{ share * unit };
            const auto width{ font->CalcTextSizeA( fontSize, FLT_MAX, 0.0f, text ).x };
            draw.AddText( font, fontSize, { center - width * 0.5f, top }, ink, text );
            top += fontSize + kLineGap * unit;
        } };

        addText( meter.mIcon, 1.0f, color );
        addText( meter.mNumber.c_str(), kNumberSize, imgui::GetColorU32( imgui::ThemeColor::eOverlayText, opacity ) );
        addText( meter.mUnit, kUnitSize, imgui::GetColorU32( imgui::ThemeColor::eOverlayText, opacity * kUnitOpacity ) );
        draw.PopClipRect();
    }

}// namespace mikoto::editor
