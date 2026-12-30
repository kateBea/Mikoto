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

#include <EASTL/algorithm.h>
#include <EASTL/string.h>

#include <glm/gtc/color_space.hpp>

#include <Application/LightMeterOverlay.hh>

#include <Core/String.hh>
#include <Core/Types.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    // In font sizes.
    static constexpr f32 kPanelWidth{ 17.0f };
    static constexpr f32 kHistogramHeight{ 3.5f };
    static constexpr f32 kPadding{ 0.6f };
    static constexpr f32 kRingRadius{ 0.6f };

    static constexpr f32 kLineWidth{ 1.5f };
    static constexpr f32 kRounding{ 4.0f };
    static constexpr ImU32 kBackground{ IM_COL32( 12, 12, 14, 205 ) };
    static constexpr ImU32 kText{ IM_COL32( 235, 235, 235, 255 ) };
    static constexpr ImU32 kQuietText{ IM_COL32( 160, 160, 165, 255 ) };

    // Middle grey gets a line in the histogram, and the brightest shown value a line at its place.
    static constexpr ImU32 kMarker{ IM_COL32( 255, 255, 255, 220 ) };

    static auto FormatLight( const f32 value ) -> eastl::string {
        if ( value >= 1000.0f ) {
            return string::Format( "{:.0f}", value );
        }

        return value >= 10.0f ? string::Format( "{:.1f}", value ) : string::Format( "{:.3f}", value );
    }

    static auto GetScreenColor( const f32 stops ) -> ImU32 {
        const auto color{ glm::convertLinearToSRGB( renderer::GetExposureColor( stops ) ) };
        return ImGui::ColorConvertFloat4ToU32( { color.x, color.y, color.z, 1.0f } );
    }

    static auto DrawHistogram( ImDrawList &draw, const renderer::LightMeterReading &reading, const ImVec2 &minimum, const ImVec2 &maximum ) -> void {
        const auto largest{ glm::max( *eastl::max_element( reading.mHistogram.begin(), reading.mHistogram.end() ), 1u ) };
        const auto width{ ( maximum.x - minimum.x ) / static_cast<f32>( renderer::kLightMeterBins ) };
        const auto height{ maximum.y - minimum.y };

        // The EV that comes out as middle grey on this view.
        const auto greyEv{ renderer::GetEvOfLuminance( 1.0f ) - renderer::GetStopsOverMiddleGrey( 1.0f, reading.mExposure ) };

        for ( usize bin{}; bin < renderer::kLightMeterBins; ++bin ) {
            // The square root keeps small areas visible beside large ones.
            const auto share{ glm::sqrt( static_cast<f32>( reading.mHistogram[bin] ) / static_cast<f32>( largest ) ) };
            const auto ev{ renderer::kLightMeterFirstEv + ( static_cast<f32>( bin ) + 0.5f ) * renderer::kLightMeterBinStops };
            const auto x{ minimum.x + static_cast<f32>( bin ) * width };

            if ( share > 0.0f ) {
                draw.AddRectFilled( { x, maximum.y - share * height }, { x + width, maximum.y }, GetScreenColor( ev - greyEv ) );
            }
        }

        const auto addMarker{ [&]( const f32 ev, const f32 top ) -> void {
            const auto x{ minimum.x + ( ev - renderer::kLightMeterFirstEv ) / renderer::kLightMeterBinStops * width };

            if ( x >= minimum.x && x <= maximum.x ) {
                draw.AddLine( { x, minimum.y + top * height }, { x, maximum.y }, kMarker, kLineWidth );
            }
        } };

        addMarker( greyEv, 0.0f );
        addMarker( renderer::GetEvOfLuminance( reading.mNits ), 0.6f );
        draw.AddLine( { minimum.x, maximum.y }, maximum, kQuietText );
    }

    auto DrawLightMeter( const renderer::LightMeterReading &reading, const ImVec2 &minimum, const ImVec2 &maximum, const ImVec2 &point ) -> f32 {
        auto &draw{ *ImGui::GetWindowDrawList() };
        const auto unit{ ImGui::GetFontSize() };
        const auto line{ ImGui::GetTextLineHeightWithSpacing() };
        const auto padding{ kPadding * unit };

        const auto stops{ renderer::GetStopsOverMiddleGrey( reading.mNits, reading.mExposure ) };
        const auto ev{ renderer::GetEvOfLuminance( reading.mNits ) };

        struct Row {
            cstr mName{};
            eastl::string mValue{};
        };

        const Row rows[]{
            { "light_meter_luminance", FormatLight( reading.mNits ) + " cd/m²" },
            { "light_meter_illuminance", reading.mLux > 0.0f ? "≈ " + FormatLight( reading.mLux ) + " lx" : eastl::string{ "–" } },
            { "light_meter_ev", string::Format( "{:.1f}", ev ) },
            { "light_meter_stops", string::Format( "{:+.1f}", stops ) },
        };

        const auto height{ padding * 3.0f + line * static_cast<f32>( std::size( rows ) ) + kHistogramHeight * unit };
        const ImVec2 corner{ minimum.x + padding, maximum.y - height - padding };
        const ImVec2 end{ corner.x + kPanelWidth * unit, corner.y + height };

        draw.PushClipRect( minimum, maximum, true );
        draw.AddCircle( point, kRingRadius * unit, IM_COL32_BLACK, 0, kLineWidth * 2.0f );
        draw.AddCircle( point, kRingRadius * unit, IM_COL32_WHITE, 0, kLineWidth );

        draw.AddRectFilled( corner, end, kBackground, kRounding );

        ImVec2 cursor{ corner.x + padding, corner.y + padding };

        for ( const auto &[name, value]: rows ) {
            draw.AddText( cursor, kQuietText, MKT_LOC( name ).c_str() );
            draw.AddText( { end.x - padding - ImGui::CalcTextSize( value.c_str() ).x, cursor.y }, kText, value.c_str() );
            cursor.y += line;
        }

        // The color that this brightness has in the false-color view.
        draw.AddRectFilled( { corner.x, corner.y + kRounding }, { corner.x + kLineWidth * 2.0f, cursor.y }, GetScreenColor( stops ) );

        cursor.y += padding;
        DrawHistogram( draw, reading, cursor, { end.x - padding, cursor.y + kHistogramHeight * unit } );
        draw.PopClipRect();
        return corner.y;
    }

}// namespace mikoto::editor
