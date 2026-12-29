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
    static constexpr f32 kWidth{ 5.0f };
    static constexpr f32 kBarWidth{ 0.4f };
    static constexpr f32 kBarHeight{ 11.0f };
    static constexpr f32 kPadding{ 0.6f };
    static constexpr f32 kMargin{ 2.0f };
    static constexpr f32 kRounding{ 0.4f };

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
            .mText = FormatNumber( speed ) + " u/s",
            .mColor = imgui::ThemeColor::eAccent,
            .mShare = GetShare( speed, SceneCamera::kSlowestMovement, SceneCamera::kFastestMovement ),
        };
    }

    auto GetDistanceMeter( const SceneCamera &camera ) -> CameraMeter {
        const auto distance{ camera.GetOrbitDistance() };

        return {
            .mIcon = ICON_MDI_MAGNIFY,
            .mText = FormatNumber( distance ) + " u",
            .mColor = imgui::ThemeColor::eInfo,
            .mShare = GetShare( distance, SceneCamera::kShortestOrbit, SceneCamera::kLongestOrbit ),
        };
    }

    auto DrawCameraMeter( const CameraMeter &meter, const f32 opacity, const ImVec2 &minimum, const ImVec2 &maximum ) -> void {
        const auto unit{ ImGui::GetFontSize() };
        const auto padding{ kPadding * unit };
        const auto line{ ImGui::GetTextLineHeightWithSpacing() };

        const ImVec2 size{ kWidth * unit, kBarHeight * unit + 2.0f * line + 3.0f * padding };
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
        const auto filled{ glm::max( meter.mShare * ( barMaximum.y - barMinimum.y ), barWidth ) };
        draw.AddRectFilled( barMinimum, barMaximum, outline, barWidth * 0.5f );
        draw.AddRectFilled( { barMinimum.x, barMaximum.y - filled }, barMaximum, color, barWidth * 0.5f );

        const auto addText{ [&]( const cstr text, const f32 top, const ImU32 ink ) -> void {
            draw.AddText( { center - ImGui::CalcTextSize( text ).x * 0.5f, top }, ink, text );
        } };

        addText( meter.mIcon, barMaximum.y + padding, color );
        addText( meter.mText.c_str(), barMaximum.y + padding + line, imgui::GetColorU32( imgui::ThemeColor::eOverlayText, opacity ) );
        draw.PopClipRect();
    }

}// namespace mikoto::editor
