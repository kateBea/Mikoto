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

#include <mutex>

#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>

#include <ankerl/unordered_dense.h>
#include <imgui.h>

#include <Application/LightSourceWidgets.hh>
#include <Application/PropertyWidgets.hh>

#include <Assets/SkyIlluminance.hh>
#include <Assets/TextureCook.hh>

#include <Core/String.hh>

#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiWidget.hh>

#include <Logging/Logger.hh>

#include <Math/ColorTemperature.hh>

#include <Renderer/Core/LightUnits.hh>

#include <Text/LocalizationService.hh>

#include <Threading/TaskService.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    /** Something whose brightness everybody knows. */
    struct BrightnessPreset {
        cstr mIcon{};
        cstr mName{};
        f32 mValue{};
        f32 mElevation{}; // Suns only.
    };

    // Lumens.
    static constexpr BrightnessPreset kLamps[]{
        { ICON_MDI_CANDLE, "light_preset_candle", 12.0f },
        { ICON_MDI_FLASHLIGHT, "light_preset_flashlight", 300.0f },
        { ICON_MDI_DESK_LAMP, "light_preset_desk_lamp", 450.0f },
        { ICON_MDI_LIGHTBULB, "light_preset_bulb", 800.0f },
        { ICON_MDI_CAR_LIGHT_HIGH, "light_preset_headlight", 1'500.0f },
        { ICON_MDI_LIGHTBULB_FLUORESCENT_TUBE, "light_preset_tube", 2'600.0f },
        { ICON_MDI_OUTDOOR_LAMP, "light_preset_street_lamp", 10'000.0f },
        { ICON_MDI_SPOTLIGHT_BEAM, "light_preset_stage", 20'000.0f },
        { ICON_MDI_STADIUM, "light_preset_floodlight", 100'000.0f },
    };

    // Nits.
    static constexpr BrightnessPreset kSurfaces[]{
        { ICON_MDI_TELEVISION, "light_preset_television", 300.0f },
        { ICON_MDI_CELLPHONE, "light_preset_phone", 500.0f },
        { ICON_MDI_SIGN_TEXT, "light_preset_neon", 3'000.0f },
        { ICON_MDI_CEILING_LIGHT, "light_preset_panel", 5'000.0f },
        { ICON_MDI_LIGHTBULB_FLUORESCENT_TUBE, "light_preset_tube", 10'000.0f },
        { ICON_MDI_CANDLE, "light_preset_flame", 15'000.0f },
        { ICON_MDI_LIGHTBULB, "light_preset_frosted_bulb", 100'000.0f },
    };

    // Lux above the air, and degrees over the horizon.
    static constexpr BrightnessPreset kSuns[]{
        { ICON_MDI_WEATHER_SUNNY, "light_preset_noon", 120'000.0f, 60.0f },
        { ICON_MDI_WHITE_BALANCE_SUNNY, "light_preset_afternoon", 120'000.0f, 35.0f },
        { ICON_MDI_WEATHER_SUNSET_DOWN, "light_preset_golden_hour", 120'000.0f, 8.0f },
        { ICON_MDI_WEATHER_SUNSET, "light_preset_sunset", 120'000.0f, 2.0f },
        { ICON_MDI_WEATHER_CLOUDY, "light_preset_overcast", 5'000.0f, 45.0f },
        { ICON_MDI_WEATHER_NIGHT, "light_preset_moon", 0.3f, 40.0f },
    };

    // Lux on level ground.
    static constexpr BrightnessPreset kSkies[]{
        { ICON_MDI_WEATHER_SUNNY, "light_preset_sky_with_sun", 100'000.0f },
        { ICON_MDI_WEATHER_PARTLY_CLOUDY, "light_preset_blue_sky", 20'000.0f },
        { ICON_MDI_WEATHER_CLOUDY, "light_preset_overcast", 10'000.0f },
        { ICON_MDI_OFFICE_BUILDING, "light_preset_office", 500.0f },
        { ICON_MDI_WEATHER_SUNSET, "light_preset_dusk", 10.0f },
        { ICON_MDI_WEATHER_NIGHT, "light_preset_moonlit_night", 0.2f },
    };

    static auto GetPresetButtonWidth() -> f32 {
        return ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x;
    }

    // A button that opens the list, beside the number it sets.
    static auto DrawPresets( const cstr id, const eastl::span<const BrightnessPreset> presets, const cstr unit ) -> const BrightnessPreset * {
        const BrightnessPreset *picked{};
        ImGui::PushID( id );

        if ( imgui::widget::IconButton( "##Open", ICON_MDI_LAMPS, { ImGui::GetFrameHeight(), ImGui::GetFrameHeight() } ) ) {
            ImGui::OpenPopup( "Presets" );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "light_presets_help" ).c_str() );

        if ( ImGui::BeginPopup( "Presets" ) ) {
            for ( const auto &preset: presets ) {
                const auto name{ string::Format( "{}  {}", preset.mIcon, MKT_LOC( preset.mName ).c_str() ) };
                const auto value{ preset.mValue < 1.0f ? string::Format( "{:.1f} {}", preset.mValue, unit ) : string::Format( "{:.0f} {}", preset.mValue, unit ) };

                if ( ImGui::MenuItem( name.c_str(), value.c_str() ) ) {
                    picked = MKT_ADDRESSOF( preset );
                }
            }

            ImGui::EndPopup();
        }

        ImGui::PopID();
        return picked;
    }

    auto DrawLightIntensity( const cstr id, const renderer::LightType type, renderer::LightObject &light ) -> void {
        const auto maximum{ type == renderer::LightType::eDirectional ? renderer::kMaxIlluminance :
                            type == renderer::LightType::eAreaLight   ? renderer::kMaxLuminance :
                                                                        renderer::kMaxLuminousPower };
        const auto unit{ renderer::GetIntensityUnit( type ) };
        const auto format{ string::Format( "%.1f {}", unit ) };
        const bool hasPresets{ type != renderer::LightType::eDirectional };
        auto intensity{ light.GetIntensity() };

        if ( hasPresets ) {
            ImGui::SetNextItemWidth( -GetPresetButtonWidth() );
        }

        // A logarithmic track up to the type's limit, then the number, which also takes values beyond the track.
        if ( imgui::widget::CircleSlider( id, &intensity, 0.0f, maximum, format, false, true ) ) {
            light.SetIntensity( intensity );
        }

        if ( !hasPresets ) {
            return;
        }

        ImGui::SameLine( 0.0f, ImGui::GetStyle().ItemInnerSpacing.x );
        const auto presets{ type == renderer::LightType::eAreaLight ? eastl::span<const BrightnessPreset>{ kSurfaces } : eastl::span<const BrightnessPreset>{ kLamps } };

        if ( const auto *preset{ DrawPresets( id, presets, eastl::string{ unit }.c_str() ) } ) {
            light.SetIntensity( preset->mValue );
        }
    }

    auto DrawLuminancePresets( const cstr id, f32 &nits ) -> bool {
        const auto *preset{ DrawPresets( id, kSurfaces, "cd/m²" ) };

        if ( preset ) {
            nits = preset->mValue;
        }

        return preset;
    }

    auto DrawColorTemperature( const cstr id, float3 &color ) -> bool {
        auto kelvin{ math::FindColorTemperature( color ) };

        if ( !imgui::widget::CircleSlider( id, &kelvin, math::kLowestColorTemperature, math::kHighestColorTemperature, "%.0f K", true, true ) ) {
            return false;
        }

        color = math::GetTemperatureColor( kelvin ) * glm::max( color.x, glm::max( color.y, color.z ) );
        return true;
    }

    auto DrawSunPresets( const cstr id ) -> eastl::optional<SunPreset> {
        if ( const auto *preset{ DrawPresets( id, kSuns, "lx" ) } ) {
            return SunPreset{ .mElevation = preset->mElevation, .mIlluminance = preset->mValue };
        }

        return eastl::nullopt;
    }

    /** What a picture of the sky says about its light. */
    struct SkyLight {
        eastl::optional<f32> mIlluminance{}; /**< At a multiplier of one. */
        eastl::optional<float3> mToSun{};
    };

    /** What the background task found out about one picture. */
    struct SkyMeasurement {
        std::mutex mMutex{};
        SkyLight mLight{}; // Empty until it is done.
    };

    static auto GetPictures( const material::SkyboxMaterial &sky ) -> eastl::vector<filesystem::Path> {
        using material::SkyboxFace;

        if ( sky.IsType( material::SkyboxType::eEquirectangular ) ) {
            return { sky.GetEquirectangularAsset().GetRef().GetPath() };
        }

        eastl::vector<filesystem::Path> pictures{};

        // The order asset::FindSkySun takes the sides in.
        for ( const auto face: { SkyboxFace::eTop, SkyboxFace::eRight, SkyboxFace::eLeft, SkyboxFace::eBack, SkyboxFace::eFront } ) {
            pictures.push_back( sky.GetFaceAsset( face ).GetRef().GetPath() );
        }

        return pictures;
    }

    static auto Measure( const eastl::vector<filesystem::Path> &pictures ) -> SkyLight {
        eastl::vector<asset::ImageHandle> images{};

        for ( const auto &picture: pictures ) {
            images.push_back( asset::LoadTextureImage( picture ) );
        }

        const bool isPanorama{ images.size() == 1 };
        const auto sides{ eastl::span<const asset::ImageHandle>{ images }.subspan( 1 ) };
        const auto light{ isPanorama ? asset::MeasureSkyIlluminance( *images.front() ) : asset::MeasureSkyIlluminance( *images.front(), sides ) };

        return SkyLight{
            // A value of 1 in the picture is 1 / kPhotometricScale nits.
            .mIlluminance = light && *light > 0.0f ? eastl::make_optional( *light / renderer::kPhotometricScale ) : eastl::nullopt,
            .mToSun = isPanorama ? asset::FindSkySun( *images.front() ) : asset::FindSkySun( *images.front(), sides ),
        };
    }

    // The light of a sky's picture; nothing while it is measured, or when it can't be.
    static auto FindSkyLight( const material::SkyboxMaterial &sky ) -> SkyLight {
        static ankerl::unordered_dense::map<eastl::string, eastl::shared_ptr<SkyMeasurement>> measurements{};

        if ( !sky.HasRequiredTextures() ) {
            return {};
        }

        const auto pictures{ GetPictures( sky ) };
        eastl::string key{};

        for ( const auto &picture: pictures ) {
            if ( picture.IsEmpty() ) {
                return {};
            }

            key += picture.GetC_Str();
            key += '\n';
        }

        auto &measurement{ measurements[key] };

        if ( !measurement ) {
            measurement = eastl::make_shared<SkyMeasurement>();

            threading::TaskService::Get()->ExecuteWorkerTask( [measurement, pictures] {
                SkyLight light{};

                try {
                    light = Measure( pictures );
                } catch ( const std::exception &error ) {
                    MKT_CORE_LOGGER_WARN( "Could not measure the light of a sky picture: {}", error.what() );
                }

                std::lock_guard lock{ measurement->mMutex };
                measurement->mLight = light;
            } );
        }

        std::lock_guard lock{ measurement->mMutex };
        return measurement->mLight;
    }

    auto FindSkySun( const material::SkyboxMaterial &sky ) -> eastl::optional<float3> {
        return FindSkyLight( sky ).mToSun;
    }

    auto DrawSkyIlluminance( material::SkyboxMaterial &sky ) -> bool {
        /** The light last seen on a sky, so that another picture can take it over. */
        struct LastSeen {
            f32 mUnit{};
            f32 mLux{};
            i32 mFrame{};
        };

        static ankerl::unordered_dense::map<const material::SkyboxMaterial *, LastSeen> lastSeen{};

        const auto unit{ FindSkyLight( sky ).mIlluminance };
        auto scale{ sky.GetAmbientScale() };
        auto &last{ lastSeen[MKT_ADDRESSOF( sky )] };

        // One that wasn't shown a moment ago may be another sky at the same address: nothing to take over.
        if ( ImGui::GetFrameCount() - last.mFrame > 1 ) {
            last = {};
        }

        last.mFrame = ImGui::GetFrameCount();

        if ( !unit ) {
            static constexpr float2 kMultipliers{ 0.0f, 10.0f };

            if ( !DrawFloatProperty( MKT_LOC( "sky_light_multiplier" ), &scale, kMultipliers, "%.3f", false ) ) {
                return false;
            }

            sky.SetAmbientScale( glm::max( scale, 0.0f ) );
            return true;
        }

        bool changed{};

        if ( last.mUnit > 0.0f && last.mUnit != *unit ) {
            scale = last.mLux / *unit;
            changed = true;
        }

        auto lux{ scale * *unit };
        const auto label{ PropertyLabel( string::Format( "{}##SkyIlluminance", MKT_LOC( "sky_light_illuminance" ).c_str() ), GetPresetButtonWidth() ) };

        if ( imgui::widget::CircleSlider( label, &lux, 0.0f, renderer::kMaxIlluminance, "%.1f lx", false, true ) ) {
            lux = glm::max( lux, 0.0f );
            changed = true;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "sky_light_illuminance_help" ).c_str() );
        ImGui::SameLine( 0.0f, ImGui::GetStyle().ItemInnerSpacing.x );

        if ( const auto *preset{ DrawPresets( "SkyPresets", kSkies, "lx" ) } ) {
            lux = preset->mValue;
            changed = true;
        }

        last.mUnit = *unit;
        last.mLux = lux;

        if ( changed ) {
            sky.SetAmbientScale( lux / *unit );
        }

        return changed;
    }

}// namespace mikoto::editor
