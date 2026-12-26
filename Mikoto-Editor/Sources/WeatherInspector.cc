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


#include <EASTL/array.h>

#include <Core/String.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiWidget.hh>

#include <Material/SurfaceMaterial.hh>

#include <Text/LocalizationService.hh>

#include <Scene/Actor.hh>
#include <Scene/Components/WeatherComponent.hh>
#include <Scene/World.hh>

#include <Application/PropertyWidgets.hh>
#include <Application/WeatherInspector.hh>

namespace mikoto::editor {

    static constexpr core::f32 kMaxMetres{ 10'000.0f };
    static constexpr core::f32 kFirstPorosity{ 0.5f };
    static constexpr core::f32 kFirstCoverage{ 0.5f };

    struct WeatherPresetEntry {
        const char *mNameKey{};
        const char *mIcon{};
        scene::WeatherGround mGround{};
    };

    // By WeatherPreset. The ground is as such weather leaves it after some hours.
    static constexpr eastl::array<WeatherPresetEntry, static_cast<core::usize>( scene::WeatherPreset::eCount )> kPresets{
        WeatherPresetEntry{ .mNameKey = "weather_preset_clear", .mIcon = ICON_MDI_WEATHER_SUNNY },
        WeatherPresetEntry{ .mNameKey = "weather_preset_drizzle", .mIcon = ICON_MDI_WEATHER_PARTLY_RAINY, .mGround = { .mWetness = 0.7f, .mPuddles = 0.1f } },
        WeatherPresetEntry{ .mNameKey = "weather_preset_rain", .mIcon = ICON_MDI_WEATHER_RAINY, .mGround = { .mWetness = 1.0f, .mPuddles = 0.5f } },
        WeatherPresetEntry{ .mNameKey = "weather_preset_downpour", .mIcon = ICON_MDI_WEATHER_POURING, .mGround = { .mWetness = 1.0f, .mPuddles = 0.85f } },
        WeatherPresetEntry{ .mNameKey = "weather_preset_thunderstorm", .mIcon = ICON_MDI_WEATHER_LIGHTNING_RAINY, .mGround = { .mWetness = 1.0f, .mPuddles = 0.85f } },
        WeatherPresetEntry{ .mNameKey = "weather_preset_sleet", .mIcon = ICON_MDI_WEATHER_SNOWY_RAINY, .mGround = { .mWetness = 1.0f, .mPuddles = 0.4f, .mSnowDepth = 0.01f } },
        WeatherPresetEntry{ .mNameKey = "weather_preset_snow", .mIcon = ICON_MDI_WEATHER_SNOWY, .mGround = { .mSnowDepth = 0.12f } },
        WeatherPresetEntry{ .mNameKey = "weather_preset_blizzard", .mIcon = ICON_MDI_WEATHER_SNOWY_HEAVY, .mGround = { .mSnowDepth = 0.3f } },
        WeatherPresetEntry{ .mNameKey = "weather_preset_mist", .mIcon = ICON_MDI_WEATHER_FOG, .mGround = { .mWetness = 0.3f } },
        WeatherPresetEntry{ .mNameKey = "weather_preset_sandstorm", .mIcon = ICON_MDI_WEATHER_DUST },
    };

    static auto DrawFloat( const char *key, core::f32 &value, const core::float2 &bounds, const char *format ) -> bool {
        const bool isChanged{ DrawFloatProperty( MKT_LOC( key ), &value, bounds, format, true ) };
        imgui::widget::ItemTooltip( "%s", MKT_LOC( string::Format( "{}_help", key ) ).c_str() );
        return isChanged;
    }

    static auto DrawPresets( scene::WeatherComponent &weather ) -> bool {
        if ( !ImGui::BeginCombo( PropertyLabel( MKT_LOC( "weather_preset" ) ).c_str(), MKT_LOC( "fog_preset_choose" ).c_str() ) ) {
            return false;
        }

        bool isChosen{};

        for ( core::usize index{}; index < kPresets.size(); ++index ) {
            const auto &preset{ kPresets[index] };

            if ( ImGui::Selectable( string::Format( "{} {}", preset.mIcon, MKT_LOC( preset.mNameKey ) ).c_str() ) ) {
                weather.mState = scene::GetWeatherPreset( static_cast<scene::WeatherPreset>( index ) );
                weather.mGround = preset.mGround;
                weather.mTransition = {};
                isChosen = true;
            }
        }

        ImGui::EndCombo();
        return isChosen;
    }

    static auto DrawPlace( scene::WeatherComponent &weather ) -> bool {
        bool isChanged{ DrawSwitchProperty( MKT_LOC( "weather_everywhere" ), weather.mIsEverywhere ) };
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "weather_everywhere_help" ).c_str() );

        if ( weather.mIsEverywhere ) {
            return isChanged;
        }

        isChanged |= DrawFloatVectorProperty( MKT_LOC( "weather_size" ), &weather.mSize.x, 3, { 0.1f, kMaxMetres }, "%.2f", true );
        isChanged |= DrawFloat( "weather_blend_distance", weather.mBlendDistance, { 0.0f, kMaxMetres }, "%.1f m" );
        isChanged |= ImGui::DragInt( PropertyLabel( MKT_LOC( "weather_priority" ) ).c_str(), &weather.mPriority );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "weather_priority_help" ).c_str() );
        return isChanged;
    }

    static auto DrawSky( scene::WeatherState &state ) -> bool {
        bool isChanged{};
        ImGui::SeparatorText( MKT_LOC( "weather_sky" ).c_str() );
        isChanged |= DrawFloat( "weather_precipitation", state.mPrecipitation, { 0.0f, 300.0f }, "%.1f mm/h" );
        isChanged |= DrawFloat( "weather_temperature", state.mTemperature, { -60.0f, 60.0f }, "%.1f \xC2\xB0" "C" );
        isChanged |= DrawFloat( "weather_visibility", state.mVisibility, { 1.0f, scene::kClearVisibility }, "%.0f m" );
        isChanged |= DrawColorProperty( MKT_LOC( "weather_fog_color" ), &state.mFogColor.x );
        isChanged |= DrawFloat( "weather_lightning", state.mLightningPerMinute, { 0.0f, 60.0f }, "%.1f" );

        bool hasCoverage{ state.mCloudCoverage >= 0.0f };

        if ( DrawSwitchProperty( MKT_LOC( "weather_changes_clouds" ), hasCoverage ) ) {
            state.mCloudCoverage = hasCoverage ? kFirstCoverage : -1.0f;
            isChanged = true;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "weather_changes_clouds_help" ).c_str() );

        if ( hasCoverage ) {
            isChanged |= DrawFloat( "weather_cloud_coverage", state.mCloudCoverage, { 0.0f, 1.0f }, "%.2f" );
        }

        return isChanged;
    }

    static auto DrawGround( scene::WeatherComponent &weather ) -> bool {
        bool isChanged{};
        ImGui::SeparatorText( MKT_LOC( "weather_ground" ).c_str() );
        isChanged |= DrawFloat( "weather_wetness", weather.mGround.mWetness, { 0.0f, 1.0f }, "%.2f" );
        isChanged |= DrawFloat( "weather_puddles", weather.mGround.mPuddles, { 0.0f, 1.0f }, "%.2f" );
        isChanged |= DrawFloat( "weather_snow_depth", weather.mGround.mSnowDepth, { 0.0f, 2.0f }, "%.3f m" );
        isChanged |= DrawSwitchProperty( MKT_LOC( "weather_changes_ground" ), weather.mChangesGround );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "weather_changes_ground_help" ).c_str() );

        if ( weather.mChangesGround ) {
            isChanged |= DrawFloat( "weather_ground_speed", weather.mGroundSpeed, { 0.0f, 3'600.0f }, "%.0f x" );
            isChanged |= DrawFloat( "weather_drying", weather.mDryingMinutes, { 0.1f, 1'440.0f }, "%.0f min" );
        }

        return isChanged;
    }

    // In play: how the ground is by now.
    static auto DrawState( const scene::World &world, const scene::WeatherComponent &weather ) -> void {
        if ( !world.IsPlaying() ) {
            return;
        }

        const auto &ground{ weather.mLiveGround };
        ImGui::TextDisabled( "%s", string::Format( "{} {:.2f}, {} {:.2f}, {} {:.3f} m", MKT_LOC( "weather_wetness" ), ground.mWetness,
            MKT_LOC( "weather_puddles" ), ground.mPuddles, MKT_LOC( "weather_snow_depth" ), ground.mSnowDepth ).c_str() );
    }

    auto WeatherInspector::DrawWeather( const scene::World &world, scene::Actor &actor ) -> bool {
        auto &weather{ actor.GetComponent<scene::WeatherComponent>() };
        ImGui::PushID( "Weather" );

        bool isChanged{ DrawPresets( weather ) };
        isChanged |= DrawPlace( weather );
        isChanged |= DrawSky( weather.mState );
        isChanged |= DrawGround( weather );
        DrawState( world, weather );

        if ( isChanged ) {
            weather.Sanitize();
        }

        ImGui::PopID();
        return isChanged;
    }

    auto WeatherInspector::DrawWeatherResponse( material::SurfaceMaterial &material ) -> bool {
        const bool open{ ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "weather_response", "WeatherResponse" ).c_str() ) };
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "weather_response_help" ).c_str() );

        if ( !open ) {
            return false;
        }

        ImGui::PushID( "WeatherResponse" );
        bool isChanged{};
        bool isReceiver{ material.IsWeatherReceiver() };

        if ( DrawSwitchProperty( MKT_LOC( "weather_receives" ), isReceiver ) ) {
            material.SetIsWeatherReceiver( isReceiver );
            isChanged = true;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "weather_receives_help" ).c_str() );

        if ( isReceiver ) {
            auto porosity{ material.GetPorosity() };
            bool isAutomatic{ porosity > 1.0f };

            if ( DrawSwitchProperty( MKT_LOC( "weather_porosity_automatic" ), isAutomatic ) ) {
                material.SetPorosity( isAutomatic ? material::kAutomaticPorosity : kFirstPorosity );
                isChanged = true;
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "weather_porosity_automatic_help" ).c_str() );

            if ( !isAutomatic && DrawFloat( "weather_porosity", porosity, { 0.0f, 1.0f }, "%.2f" ) ) {
                material.SetPorosity( porosity );
                isChanged = true;
            }
        }

        ImGui::PopID();
        return isChanged;
    }
}// namespace mikoto::editor
