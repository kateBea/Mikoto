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

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <future>
#include <sstream>

#include <imgui.h>

#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <assimp/Importer.hpp>

#include <Application/MaterialProperties.hh>
#include <Application/PropertyWidgets.hh>

#include <Assets/AssetRegistryService.hh>

#include <Text/LocalizationService.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/ImGuiWidget.hh>

#include <Logging/Logger.hh>

#include <Material/SurfaceMaterial.hh>
#include <Material/VolumeMaterial.hh>

#include <Renderer/Clouds/CloudDensityBaker.hh>
#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::material;

    static auto EffectPropertyRow( core::cstr label ) -> void {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::PushTextWrapPos( ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x );
        ImGui::TextUnformatted( label );
        ImGui::PopTextWrapPos();
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth( -1.0f );
    }

    auto DrawColorGradient( ColorGradientSettings &settings, GradientDomain domain ) -> bool {
        if ( !ImGui::CollapsingHeader( MKT_LOC( "fx_gradient" ).c_str() ) ) {
            return false;
        }
        bool changed{};
        if ( ImGui::BeginTable( "##GradientProperties", 2, ImGuiTableFlags_SizingStretchSame ) ) {
            EffectPropertyRow( MKT_LOC( "fx_enabled" ).c_str() );
            bool enabled{ settings.mOptions.x != 0 };
            if ( imgui::widget::ToggleSwitch( "##Enabled", enabled ) ) {
                settings.mOptions.x = enabled ? 1u : 0u;
                changed = true;
            }
            EffectPropertyRow( MKT_LOC( "fx_coordinate" ).c_str() );
            const core::cstr names[]{
                MKT_LOC( "fx_source_0" ).c_str(),
                MKT_LOC( "fx_source_1" ).c_str(),
                MKT_LOC( "fx_source_2" ).c_str(),
                MKT_LOC( "fx_source_3" ).c_str(),
                MKT_LOC( "fx_source_4" ).c_str(),
                MKT_LOC( "fx_source_5" ).c_str(),
                MKT_LOC( "fx_source_6" ).c_str(),
                MKT_LOC( "fx_source_7" ).c_str(),
                MKT_LOC( "fx_source_8" ).c_str()
            };
            const auto allows{ [domain]( core::u32 source ) {
                switch ( domain ) {
                    case GradientDomain::eSurface: {
                        return source <= 4;
                    }
                    case GradientDomain::eParticle: {
                        return source == 5;
                    }
                    case GradientDomain::eTerrain: {
                        return source == 3;
                    }
                    case GradientDomain::eVolume: {
                        return source == 3 || source == 6;
                    }
                    case GradientDomain::ePostProcess: {
                        return source == 7 || source == 8;
                    }
                }
                return false;
            } };
            if ( ImGui::BeginCombo( "##Coordinate", names[std::min( settings.mOptions.y, 8u )] ) ) {
                for ( core::u32 source{}; source < 9; ++source ) {
                    if ( allows( source ) && ImGui::Selectable( names[source], settings.mOptions.y == source ) ) {
                        settings.mOptions.y = source;
                        changed = true;
                    }
                }
                ImGui::EndCombo();
            }
            EffectPropertyRow( MKT_LOC( "fx_range_start" ).c_str() );
            changed |= DrawFloatProperty( "##range_start", &settings.mRange.x, { -100000.0f, 100000.0f }, "%.3f", false );
            EffectPropertyRow( MKT_LOC( "fx_range_end" ).c_str() );
            changed |= DrawFloatProperty( "##range_end", &settings.mRange.y, { -100000.0f, 100000.0f }, "%.3f", false );
            EffectPropertyRow( MKT_LOC( "fx_strength" ).c_str() );
            changed |= DrawFloatProperty( "##strength", &settings.mRange.z, { 0.0f, 1.0f }, "%.3f", false );
            EffectPropertyRow( MKT_LOC( "fx_repeat" ).c_str() );
            bool repeat{ settings.mOptions.w != 0 };
            if ( imgui::widget::ToggleSwitch( "##Repeat", repeat ) ) {
                settings.mOptions.w = repeat ? 1u : 0u;
                changed = true;
            }
            EffectPropertyRow( MKT_LOC( "fx_stops" ).c_str() );
            int count{ core::as<int>( settings.mOptions.z ) };
            if ( ImGui::SliderInt( "##StopCount", &count, 2, 8 ) ) {
                const auto oldCount{ settings.mOptions.z };
                settings.mOptions.z = core::as<core::u32>( count );
                for ( auto stop{ oldCount }; stop < settings.mOptions.z; ++stop ) {
                    settings.mColors[stop] = settings.mColors[oldCount - 1];
                    settings.mPositions[stop / 4][stop % 4] = 1.0f;
                }
                changed = true;
            }
            ImGui::EndTable();
        }
        if ( ImGui::BeginTable( "##GradientStops", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg ) ) {
            ImGui::TableSetupColumn( MKT_LOC( "fx_stop_position" ).c_str(), ImGuiTableColumnFlags_WidthStretch, .35f );
            ImGui::TableSetupColumn( MKT_LOC( "fx_stop_color" ).c_str(), ImGuiTableColumnFlags_WidthStretch, .65f );
            ImGui::TableHeadersRow();
            for ( core::u32 stop{}; stop < settings.mOptions.z; ++stop ) {
                ImGui::PushID( core::as<int>( stop ) );
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth( -1.0f );
                changed |= DrawFloatProperty( "##Position", &settings.mPositions[stop / 4][stop % 4], { 0.0f, 1.0f }, "%.3f", false );
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth( -1.0f );
                changed |= ImGui::ColorEdit4( "##Color", &settings.mColors[stop].x, ImGuiColorEditFlags_Float );
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        SanitizeColorGradient( settings );
        const auto start{ ImGui::GetCursorScreenPos() };
        const auto width{ ImGui::GetContentRegionAvail().x };
        constexpr core::u32 kPreviewSegments{ 64 };
        for ( core::u32 segment{}; segment < kPreviewSegments; ++segment ) {
            const auto t{ core::as<float>( segment ) / kPreviewSegments };
            const auto next{ core::as<float>( segment + 1 ) / kPreviewSegments };
            const auto a{ EvaluateColorGradient( settings, glm::mix( settings.mRange.x, settings.mRange.y, t ) ) };
            const auto b{ EvaluateColorGradient( settings, glm::mix( settings.mRange.x, settings.mRange.y, next ) ) };
            const auto ca{ ImGui::ColorConvertFloat4ToU32( ImVec4{ a.x, a.y, a.z, a.w } ) };
            const auto cb{ ImGui::ColorConvertFloat4ToU32( ImVec4{ b.x, b.y, b.z, b.w } ) };
            ImGui::GetWindowDrawList()->AddRectFilledMultiColor( ImVec2{ start.x + t * width, start.y },
            ImVec2{ start.x + next * width, start.y + ImGui::GetFrameHeight() }, ca, cb, cb, ca );
        }
        ImGui::Dummy( ImVec2{ width, ImGui::GetFrameHeight() } );
        return changed;
    }

    auto DrawFilmGrainSettings( FilmGrainSettings &settings ) -> bool {
        bool changed{};
        if ( ImGui::BeginTable( "##FilmGrainProperties", 2, ImGuiTableFlags_SizingStretchSame ) ) {
            EffectPropertyRow( MKT_LOC( "fx_grain_amount" ).c_str() );
            changed |= DrawFloatProperty( "##grain_amount", &settings.mAmount, { 0.0f, 1.0f }, "%.3f", false );
            EffectPropertyRow( MKT_LOC( "fx_grain_radius" ).c_str() );
            changed |= DrawFloatProperty( "##grain_radius", &settings.mRadius, { .1f, 4.0f }, "%.3f", false );
            EffectPropertyRow( MKT_LOC( "fx_grain_variation" ).c_str() );
            changed |= DrawFloatProperty( "##grain_variation", &settings.mRadiusVariation, { 0.0f, .5f }, "%.3f", false );
            EffectPropertyRow( MKT_LOC( "fx_grain_filter" ).c_str() );
            changed |= DrawFloatProperty( "##grain_filter", &settings.mFilterSigma, { .05f, 2.0f }, "%.3f", false );
            EffectPropertyRow( MKT_LOC( "fx_grain_chroma" ).c_str() );
            changed |= DrawFloatProperty( "##grain_chroma", &settings.mChromaticity, { 0.0f, 1.0f }, "%.3f", false );
            EffectPropertyRow( MKT_LOC( "fx_grain_fps" ).c_str() );
            changed |= DrawFloatProperty( "##grain_fps", &settings.mFrameRate, { 0.0f, 120.0f }, "%.3f", false );
            EffectPropertyRow( MKT_LOC( "fx_grain_samples" ).c_str() );
            int samples{ core::as<int>( settings.mSamples ) };
            if ( ImGui::SliderInt( "##Samples", &samples, 1, 32 ) ) {
                settings.mSamples = core::as<core::u32>( samples );
                changed = true;
            }
            EffectPropertyRow( MKT_LOC( "fx_grain_seed" ).c_str() );
            changed |= ImGui::InputScalar( "##Seed", ImGuiDataType_U32, &settings.mSeed );
            ImGui::EndTable();
        }
        return changed;
    }

    auto DrawPostProcessAdjustments( PostProcessMaterial &material ) -> bool {
        bool changed{};
        auto gradient{ material.GetColorGradient() };
        if ( DrawColorGradient( gradient, GradientDomain::ePostProcess ) ) {
            material.SetColorGradient( gradient );
            changed = true;
        }
        if ( ImGui::CollapsingHeader( MKT_LOC( "fx_correction" ).c_str() ) ) {
            auto settings{ material.GetColorCorrectionSettings() };
            bool edited{};
            if ( ImGui::BeginTable( "##CorrectionProperties", 2, ImGuiTableFlags_SizingStretchSame ) ) {
                EffectPropertyRow( MKT_LOC( "fx_enabled" ).c_str() );
                edited |= imgui::widget::ToggleSwitch( "##Enabled", settings.mEnabled );
                EffectPropertyRow( MKT_LOC( "fx_temperature" ).c_str() );
                edited |= DrawFloatProperty( "##temperature", &settings.mTemperature, { -1.0f, 1.0f }, "%.3f", false );
                EffectPropertyRow( MKT_LOC( "fx_tint" ).c_str() );
                edited |= DrawFloatProperty( "##tint", &settings.mTint, { -1.0f, 1.0f }, "%.3f", false );
                EffectPropertyRow( MKT_LOC( "fx_red_mix" ).c_str() );
                edited |= DrawFloatVectorProperty( "##red_mix", &settings.mRed.x, 3, { -2.0f, 2.0f }, "%.3f", false );
                EffectPropertyRow( MKT_LOC( "fx_green_mix" ).c_str() );
                edited |= DrawFloatVectorProperty( "##green_mix", &settings.mGreen.x, 3, { -2.0f, 2.0f }, "%.3f", false );
                EffectPropertyRow( MKT_LOC( "fx_blue_mix" ).c_str() );
                edited |= DrawFloatVectorProperty( "##blue_mix", &settings.mBlue.x, 3, { -2.0f, 2.0f }, "%.3f", false );
                ImGui::EndTable();
            }
            if ( edited ) {
                material.SetColorCorrectionSettings( settings );
                changed = true;
            }
        }
        if ( ImGui::CollapsingHeader( MKT_LOC( "fx_grading" ).c_str() ) ) {
            auto settings{ material.GetColorGradingSettings() };
            bool edited{};
            if ( ImGui::BeginTable( "##GradingProperties", 2, ImGuiTableFlags_SizingStretchSame ) ) {
                EffectPropertyRow( MKT_LOC( "fx_enabled" ).c_str() );
                edited |= imgui::widget::ToggleSwitch( "##Enabled", settings.mEnabled );
                EffectPropertyRow( MKT_LOC( "fx_slope" ).c_str() );
                edited |= DrawFloatVectorProperty( "##slope", &settings.mSlope.x, 3, { 0.0f, 4.0f }, "%.3f", false );
                EffectPropertyRow( MKT_LOC( "fx_offset" ).c_str() );
                edited |= DrawFloatVectorProperty( "##offset", &settings.mOffset.x, 3, { -1.0f, 1.0f }, "%.3f", false );
                EffectPropertyRow( MKT_LOC( "fx_power" ).c_str() );
                edited |= DrawFloatVectorProperty( "##power", &settings.mPower.x, 3, { .01f, 4.0f }, "%.3f", false );
                EffectPropertyRow( MKT_LOC( "fx_shadows" ).c_str() );
                edited |= DrawFloatVectorProperty( "##shadows", &settings.mShadows.x, 3, { 0.0f, 4.0f }, "%.3f", false );
                EffectPropertyRow( MKT_LOC( "fx_midtones" ).c_str() );
                edited |= DrawFloatVectorProperty( "##midtones", &settings.mMidtones.x, 3, { 0.0f, 4.0f }, "%.3f", false );
                EffectPropertyRow( MKT_LOC( "fx_highlights" ).c_str() );
                edited |= DrawFloatVectorProperty( "##highlights", &settings.mHighlights.x, 3, { 0.0f, 4.0f }, "%.3f", false );
                EffectPropertyRow( MKT_LOC( "fx_shadow_start" ).c_str() );
                edited |= DrawFloatProperty( "##shadow_start", &settings.mRanges.x, { 0.0f, 1.0f }, "%.3f", false );
                EffectPropertyRow( MKT_LOC( "fx_shadow_end" ).c_str() );
                edited |= DrawFloatProperty( "##shadow_end", &settings.mRanges.y, { 0.0f, 1.0f }, "%.3f", false );
                EffectPropertyRow( MKT_LOC( "fx_highlight_start" ).c_str() );
                edited |= DrawFloatProperty( "##highlight_start", &settings.mRanges.z, { 0.0f, 1.0f }, "%.3f", false );
                EffectPropertyRow( MKT_LOC( "fx_highlight_end" ).c_str() );
                edited |= DrawFloatProperty( "##highlight_end", &settings.mRanges.w, { 0.0f, 1.0f }, "%.3f", false );
                EffectPropertyRow( MKT_LOC( "fx_contrast" ).c_str() );
                edited |= DrawFloatProperty( "##contrast", &settings.mContrast, { 0.0f, 2.0f }, "%.3f", false );
                EffectPropertyRow( MKT_LOC( "fx_vibrance" ).c_str() );
                edited |= DrawFloatProperty( "##vibrance", &settings.mVibrance, { 0.0f, 2.0f }, "%.3f", false );
                EffectPropertyRow( MKT_LOC( "fx_saturation" ).c_str() );
                edited |= DrawFloatProperty( "##saturation", &settings.mSaturation, { 0.0f, 2.0f }, "%.3f", false );
                ImGui::EndTable();
            }
            if ( edited ) {
                material.SetColorGradingSettings( settings );
                changed = true;
            }
        }
        if ( ImGui::CollapsingHeader( MKT_LOC( "fx_lens" ).c_str() ) ) {
            auto settings{ material.GetLensDistortionSettings() };
            bool edited{};
            if ( ImGui::BeginTable( "##LensProperties", 2, ImGuiTableFlags_SizingStretchSame ) ) {
                EffectPropertyRow( MKT_LOC( "fx_enabled" ).c_str() );
                edited |= imgui::widget::ToggleSwitch( "##Enabled", settings.mEnabled );
                EffectPropertyRow( MKT_LOC( "fx_lens_fine_controls" ).c_str() );
                edited |= imgui::widget::ToggleSwitch( "##FineLensControls", settings.mUseCalibration );
                if ( ImGui::IsItemHovered() ) {
                    ImGui::SetTooltip( "%s", MKT_LOC( "fx_lens_fine_help" ).c_str() );
                }
                if ( settings.mUseCalibration ) {
                    EffectPropertyRow( MKT_LOC( "fx_radial" ).c_str() );
                    edited |= DrawFloatVectorProperty( "##radial", &settings.mRadial.x, 3, { -2.0f, 2.0f }, "%.3f", false );
                    EffectPropertyRow( MKT_LOC( "fx_tangential" ).c_str() );
                    edited |= DrawFloatVectorProperty( "##tangential", &settings.mTangential.x, 2, { -.5f, .5f }, "%.3f", false );
                    EffectPropertyRow( MKT_LOC( "fx_center" ).c_str() );
                    edited |= DrawFloatVectorProperty( "##center", &settings.mCenter.x, 2, { 0.0f, 1.0f }, "%.3f", false );
                    EffectPropertyRow( MKT_LOC( "fx_focal" ).c_str() );
                    edited |= DrawFloatVectorProperty( "##focal", &settings.mFocalScale.x, 2, { .1f, 4.0f }, "%.3f", false );
                    EffectPropertyRow( MKT_LOC( "fx_crop" ).c_str() );
                    edited |= DrawFloatProperty( "##crop", &settings.mScale, { .1f, 4.0f }, "%.3f", false );
                }
                else {
                    auto strength{ settings.mIntensity * 100.0f };
                    EffectPropertyRow( MKT_LOC( "fx_lens_strength" ).c_str() );
                    if ( DrawFloatProperty( "##Strength", &strength, { -100.0f, 100.0f }, "%.1f %%", false ) ) {
                        settings.mIntensity = strength * 0.01f;
                        edited = true;
                    }
                    if ( ImGui::IsItemHovered() ) {
                        ImGui::SetTooltip( "%s", MKT_LOC( "fx_lens_strength_help" ).c_str() );
                    }
                    EffectPropertyRow( MKT_LOC( "fx_lens_horizontal" ).c_str() );
                    edited |= DrawFloatProperty( "##Horizontal", &settings.mAxisMultiplier.x, { 0.0f, 1.0f }, "%.2f", false );
                    EffectPropertyRow( MKT_LOC( "fx_lens_vertical" ).c_str() );
                    edited |= DrawFloatProperty( "##Vertical", &settings.mAxisMultiplier.y, { 0.0f, 1.0f }, "%.2f", false );
                    EffectPropertyRow( MKT_LOC( "fx_lens_auto_crop" ).c_str() );
                    edited |= imgui::widget::ToggleSwitch( "##AutoCrop", settings.mAutoCrop );
                    if ( ImGui::IsItemHovered() ) {
                        ImGui::SetTooltip( "%s", MKT_LOC( "fx_lens_auto_crop_help" ).c_str() );
                    }
                    EffectPropertyRow( MKT_LOC( "fx_lens_center_x" ).c_str() );
                    edited |= DrawFloatProperty( "##CenterX", &settings.mCenter.x, { 0.0f, 1.0f }, "%.2f", false );
                    EffectPropertyRow( MKT_LOC( "fx_lens_center_y" ).c_str() );
                    edited |= DrawFloatProperty( "##CenterY", &settings.mCenter.y, { 0.0f, 1.0f }, "%.2f", false );
                    EffectPropertyRow( MKT_LOC( "fx_lens_zoom" ).c_str() );
                    edited |= DrawFloatProperty( "##Zoom", &settings.mScale, { settings.mAutoCrop ? 1.0f : .1f, 4.0f }, "%.2f x", false );
                }
                ImGui::EndTable();
            }
            if ( edited ) {
                material.SetLensDistortionSettings( settings );
                changed = true;
            }
        }
        if ( ImGui::CollapsingHeader( MKT_LOC( "fx_grain" ).c_str() ) ) {
            bool enabled{ material.IsFilmGrainEnabled() };
            if ( DrawSwitchProperty( MKT_LOC( "fx_enabled" ), enabled ) ) {
                material.SetFilmGrainEnabled( enabled );
                changed = true;
            }
            auto settings{ material.GetFilmGrainSettings() };
            if ( DrawFilmGrainSettings( settings ) ) {
                material.SetFilmGrainSettings( settings );
                changed = true;
            }
        }
        return changed;
    }

    // The EV100 scenes have, brightest first; each name holds down to its value.
    struct SceneBrightness {
        core::f32 mEv{};
        core::cstr mNameKey{};
    };

    static constexpr SceneBrightness kSceneBrightnesses[]{
        { 14.5f, "exposure_scene_sunny" },
        { 12.0f, "exposure_scene_cloudy" },
        { 9.0f, "exposure_scene_overcast" },
        { 6.0f, "exposure_scene_office" },
        { 4.0f, "exposure_scene_room" },
        { 1.0f, "exposure_scene_street" },
        { -24.0f, "exposure_scene_moonlight" },
    };

    static auto GetSceneBrightnessName( const core::f32 ev ) -> eastl::string {
        for ( const auto &brightness: kSceneBrightnesses ) {
            if ( ev >= brightness.mEv ) {
                return MKT_LOC( brightness.mNameKey );
            }
        }

        return MKT_LOC( "exposure_scene_moonlight" );
    }

    static auto DrawEvProperty( const core::cstr labelKey, core::f32 &ev ) -> bool {
        EffectPropertyRow( MKT_LOC( labelKey ).c_str() );
        const bool changed{ DrawFloatProperty( string::Format( "##{}", labelKey ), &ev, { -24.0f, 32.0f }, "EV %.1f", false ) };
        imgui::widget::ItemTooltip( "%s", GetSceneBrightnessName( ev ).c_str() );
        return changed;
    }

    // A slider for each brightness of the curve, dark scenes on the left.
    static auto DrawNightAndDay( scene::ExposureSettings &settings ) -> bool {
        static constexpr core::f32 kHeight{ 72.0f };
        static constexpr core::float2 kStops{ -4.0f, 2.0f };

        bool changed{};
        const auto spacing{ ImGui::GetStyle().ItemInnerSpacing.x };
        const auto count{ static_cast<core::f32>( scene::kNightAndDayPoints ) };
        const auto width{ glm::max( ( ImGui::GetContentRegionAvail().x - spacing * ( count - 1.0f ) ) / count, 1.0f ) };

        for ( core::usize index{}; index < scene::kNightAndDayPoints; ++index ) {
            const auto ev{ scene::kNightAndDayFirstEv + scene::kNightAndDayEvStep * static_cast<core::f32>( index ) };
            auto &stops{ settings.mNightAndDay[index] };

            if ( index != 0 ) {
                ImGui::SameLine( 0.0f, spacing );
            }

            ImGui::PushID( static_cast<int>( index ) );
            changed |= ImGui::VSliderFloat( "##Stops", { width, kHeight }, &stops, kStops.x, kStops.y, "%.1f" );
            imgui::widget::ItemTooltip( "EV %.0f, %s: %+.1f", ev, GetSceneBrightnessName( ev ).c_str(), stops );
            ImGui::PopID();
        }

        return changed;
    }

    // The volumes an automatic camera takes its settings from.
    static auto DrawExposureScope( scene::ExposureSettings &settings, const scene::World *scene ) -> bool {
        bool changed{};
        EffectPropertyRow( MKT_LOC( "fx_scope" ).c_str() );
        const core::cstr scopes[]{ MKT_LOC( "fx_local" ).c_str(), MKT_LOC( "fx_global" ).c_str(), MKT_LOC( "fx_overlap" ).c_str() };
        int scope{ core::as<int>( settings.mScope ) };

        if ( ImGui::Combo( "##Scope", &scope, scopes, 3 ) ) {
            settings.mScope = core::as<scene::ExposureScope>( scope );
            changed = true;
        }

        if ( settings.mScope != scene::ExposureScope::eLocalZone ) {
            return changed;
        }

        EffectPropertyRow( MKT_LOC( "fx_volume" ).c_str() );
        const auto *selected{ scene ? scene->FindByID( settings.mVolumeEntityID ) : nullptr };
        const auto preview{ selected ? selected->GetComponent<scene::TagComponent>().GetTag() : MKT_LOC( "fx_none" ) };

        if ( ImGui::BeginCombo( "##Volume", preview.c_str() ) ) {
            if ( ImGui::Selectable( MKT_LOC( "fx_none" ).c_str(), !selected ) ) {
                settings.mVolumeEntityID = 0;
                changed = true;
            }

            if ( scene ) {
                for ( const auto [entity, tag, volume]: scene->GetRegistry().view<scene::TagComponent, scene::PostProcessVolumeComponent>().each() ) {
                    if ( volume.GetSettings().mUnbound ) {
                        continue;
                    }

                    ImGui::PushID( core::as<int>( entity ) );

                    if ( ImGui::Selectable( tag.GetTag().c_str(), tag.GetGuid() == settings.mVolumeEntityID ) ) {
                        settings.mVolumeEntityID = tag.GetGuid();
                        changed = true;
                    }

                    ImGui::PopID();
                }
            }

            ImGui::EndCombo();
        }

        return changed;
    }

    auto DrawExposureSettings( scene::ExposureSettings &settings, const scene::World *scene, const eastl::optional<core::f32> meteredEv, const bool showScope ) -> bool {
        static constexpr core::float2 kCompensation{ -5.0f, 5.0f };

        bool changed{};

        if ( !ImGui::BeginTable( "##ExposureProperties", 2, ImGuiTableFlags_SizingStretchSame ) ) {
            return changed;
        }

        // The options follow ExposureMode.
        EffectPropertyRow( MKT_LOC( "exposure_mode" ).c_str() );
        int mode{ core::as<int>( settings.mMode ) };

        if ( ImGui::Combo( "##Mode", &mode, MKT_LOC( "exposure_modes" ).c_str() ) ) {
            settings.mMode = core::as<scene::ExposureMode>( mode );
            changed = true;
        }

        EffectPropertyRow( MKT_LOC( "fx_compensation" ).c_str() );
        changed |= DrawFloatProperty( "##compensation", &settings.mCompensation, kCompensation, "%.2f stops", true );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "exposure_compensation_help" ).c_str() );

        if ( settings.mMode == scene::ExposureMode::eManual ) {
            changed |= DrawEvProperty( "exposure_manual_ev", settings.mManualEv );
        }

        if ( settings.mMode == scene::ExposureMode::eCamera ) {
            EffectPropertyRow( MKT_LOC( "fx_shutter" ).c_str() );
            changed |= DrawFloatProperty( "##shutter", &settings.mShutterSeconds, { .00003125f, 60.0f }, "%.5f s", false );
            EffectPropertyRow( MKT_LOC( "fx_iso" ).c_str() );
            changed |= DrawFloatProperty( "##iso", &settings.mIso, { 1.0f, 204800.0f }, "%.0f", false );
        }

        if ( settings.mMode == scene::ExposureMode::eAutomatic ) {
            if ( meteredEv ) {
                EffectPropertyRow( MKT_LOC( "exposure_scene_now" ).c_str() );
                ImGui::Text( "EV %.1f (%s)", *meteredEv, GetSceneBrightnessName( *meteredEv ).c_str() );
            }

            EffectPropertyRow( MKT_LOC( "exposure_night_and_day" ).c_str() );
            changed |= DrawNightAndDay( settings );

            changed |= DrawEvProperty( "fx_ev_min", settings.mMinimumEv );
            changed |= DrawEvProperty( "fx_ev_max", settings.mMaximumEv );
        }

        EffectPropertyRow( MKT_LOC( "exposure_local_shadows" ).c_str() );
        changed |= DrawFloatProperty( "##local_shadows", &settings.mLocalShadows, { 0.0f, 1.0f }, "%.2f", true );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "exposure_local_shadows_help" ).c_str() );
        EffectPropertyRow( MKT_LOC( "exposure_local_highlights" ).c_str() );
        changed |= DrawFloatProperty( "##local_highlights", &settings.mLocalHighlights, { 0.0f, 1.0f }, "%.2f", true );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "exposure_local_highlights_help" ).c_str() );

        ImGui::EndTable();

        if ( settings.mMode == scene::ExposureMode::eAutomatic && ImGui::TreeNodeEx( MKT_LOC( "fx_metering" ).c_str(), ImGuiTreeNodeFlags_SpanAvailWidth ) ) {
            if ( ImGui::BeginTable( "##Metering", 2, ImGuiTableFlags_SizingStretchSame ) ) {
                EffectPropertyRow( MKT_LOC( "fx_center_weighted" ).c_str() );
                changed |= imgui::widget::ToggleSwitch( "##center_weighted", settings.mCenterWeighted );
                EffectPropertyRow( MKT_LOC( "fx_percentile_low" ).c_str() );
                changed |= DrawFloatProperty( "##percentile_low", &settings.mLowPercentile, { 0.0f, .99f }, "%.2f", true );
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "exposure_percentile_help" ).c_str() );
                EffectPropertyRow( MKT_LOC( "fx_percentile_high" ).c_str() );
                changed |= DrawFloatProperty( "##percentile_high", &settings.mHighPercentile, { .001f, 1.0f }, "%.2f", true );
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "exposure_percentile_help" ).c_str() );
                EffectPropertyRow( MKT_LOC( "fx_perceived_lightness" ).c_str() );
                changed |= DrawFloatProperty( "##perceived_lightness", &settings.mPerceivedLightness, { 0.0f, 1.0f }, "%.2f", true );
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "fx_perceived_lightness_help" ).c_str() );
                EffectPropertyRow( MKT_LOC( "fx_adapt_up" ).c_str() );
                changed |= DrawFloatProperty( "##adapt_up", &settings.mSpeedUp, { .01f, 20.0f }, "%.2f", false );
                EffectPropertyRow( MKT_LOC( "fx_adapt_down" ).c_str() );
                changed |= DrawFloatProperty( "##adapt_down", &settings.mSpeedDown, { .01f, 20.0f }, "%.2f", false );

                if ( showScope ) {
                    changed |= DrawExposureScope( settings, scene );
                }

                ImGui::EndTable();
            }

            ImGui::TreePop();
        }

        return changed;
    }

    auto DrawCameraExposure( scene::Camera &camera, const scene::World *scene, const eastl::optional<core::f32> meteredEv ) -> bool {
        if ( !ImGui::CollapsingHeader( MKT_LOC( "inspector_exposure" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            return false;
        }

        auto settings{ camera.GetExposureSettings() };
        const bool changed{ DrawExposureSettings( settings, scene, meteredEv ) };

        if ( changed ) {
            camera.SetExposureSettings( settings );
        }

        return changed;
    }


    auto DrawBloomRows( renderer::BloomSettings &settings, void ( *startRow )( const char *name ) ) -> bool {
        static constexpr core::f32 kPercent{ 100.0f };
        static constexpr core::float2 kSpreadPercent{ 0.0f, 30.0f };
        static constexpr core::float2 kThresholdStops{ -4.0f, 8.0f };

        bool changed{};

        const auto slider{ [&]( const core::cstr key, core::f32 &value, const core::float2 range, const core::cstr format ) -> void {
            startRow( MKT_LOC( key ).c_str() );
            ImGui::PushID( key );
            changed |= imgui::widget::Slider( "##Value", value, range, format );
            ImGui::PopID();
        } };

        startRow( MKT_LOC( "renderer_enabled" ).c_str() );
        changed |= imgui::widget::ToggleSwitch( "##renderer_bloom_enabled", settings.mEnabled );

        ImGui::BeginDisabled( !settings.mEnabled );
        startRow( MKT_LOC( "bloom_method" ).c_str() );
        auto method{ static_cast<int>( settings.mMethod ) };

        if ( ImGui::Combo( "##bloom_method", &method, MKT_LOC( "bloom_methods" ).c_str() ) ) {
            settings.mMethod = static_cast<renderer::BloomMethod>( method );
            changed = true;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "bloom_method_help" ).c_str() );

        if ( settings.mMethod == renderer::BloomMethod::eLens ) {
            auto percent{ settings.mSpread * kPercent };
            slider( "bloom_spread", percent, kSpreadPercent, "%.1f %%" );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "bloom_spread_help" ).c_str() );
            settings.mSpread = percent / kPercent;
        } else {
            slider( "renderer_threshold", settings.mThreshold, kThresholdStops, "%.1f" );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "bloom_threshold_help" ).c_str() );
            slider( "renderer_intensity", settings.mIntensity, { 0.0f, 10.0f }, "%.2f" );
        }

        slider( "renderer_scatter", settings.mScatter, { 0.0f, 1.0f }, "%.2f" );
        slider( "renderer_radius", settings.mRadius, { 0.5f, 3.0f }, "%.2f" );
        ImGui::EndDisabled();
        return changed;
    }

    auto DrawPostProcessBloom( material::PostProcessMaterial &material ) -> bool {
        ImGui::SeparatorText( MKT_LOC( "renderer_bloom" ).c_str() );

        auto settings{ material.GetBloomSettings() };
        bool changed{};

        if ( BeginPropertyTable( "##PostProcessBloomParameters" ) ) {
            changed = DrawBloomRows( settings, []( const char *name ) -> void { NextProperty( name ); } );
            ImGui::EndTable();
        }

        if ( changed ) {
            material.SetBloomSettings( settings );
        }

        return changed;
    }

    auto DrawPostProcessChromaticAberration( material::PostProcessMaterial &material ) -> bool {
        ImGui::SeparatorText( MKT_LOC( "renderer_chromatic_aberration" ).c_str() );
        ImGui::PushID( "PostProcessChromaticAberration" );

        auto settings{ material.GetChromaticAberrationSettings() };
        bool changed{ DrawSwitchProperty( imgui::widget::LocalizedLabel( "renderer_enabled", "ChromaticAberrationEnabled" ), settings.mEnabled ) };

        ImGui::SameLine();
        if ( ImGui::SmallButton( imgui::widget::LocalizedLabel( "renderer_defaults", "ChromaticAberrationDefaults" ).c_str() ) ) {
            settings = renderer::ChromaticAberrationSettings{ .mEnabled = settings.mEnabled };
            changed = true;
        }

        using renderer::ChromaticAberrationSettings;
        ImGui::BeginDisabled( !settings.mEnabled );

        if ( ImGui::BeginTable( "##Parameters", 2, ImGuiTableFlags_SizingStretchSame ) ) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( MKT_LOC( "renderer_aberration_width" ).c_str() );
            imgui::widget::TooltipText( MKT_LOC( "renderer_aberration_width_tooltip" ) );
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth( -1.0f );
            changed |= DrawFloatProperty( "##Width", &settings.mIntensity, { 0.0f, ChromaticAberrationSettings::kMaxIntensity }, "%.2f %%", false );

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( MKT_LOC( "renderer_aberration_start" ).c_str() );
            imgui::widget::TooltipText( MKT_LOC( "renderer_aberration_start_tooltip" ) );
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth( -1.0f );
            changed |= DrawFloatProperty( "##Start", &settings.mStartOffset, { 0.0f, ChromaticAberrationSettings::kMaxStartOffset }, "%.2f", false );

            ImGui::EndTable();
        }

        ImGui::EndDisabled();
        ImGui::PopID();

        if ( changed ) {
            material.SetChromaticAberrationSettings( settings );
        }

        return changed;
    }

    static auto ReadCloudGeometry( const renderer::CloudAuthoringLayer &layer ) -> renderer::CloudLayerGrid {
        const filesystem::Path path{ layer.mAssetPath };
        eastl::vector<core::float3> positions{};
        eastl::vector<core::u32> indices{};
        const bool points{ layer.mSource == renderer::CloudLayerSource::ePointCloud };
        if ( points && path.IsExtension( ".xyz" ) ) {
            std::ifstream file{ path.GetPathTyped<std::filesystem::path>() };
            if ( !file ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot open cloud point source." );
            }
            std::string line{};
            while ( std::getline( file, line ) ) {
                std::istringstream values{ line };
                values >> std::ws;
                if ( values.eof() || values.peek() == '#' ) {
                    continue;
                }
                core::float3 p{};
                if ( !( values >> p.x >> p.y >> p.z ) ) {
                    MKT_THROW_RUNTIME_ERROR( "Point source requires one XYZ point per line." );
                }
                positions.push_back( p );
                if ( positions.size() > 2000000 ) {
                    MKT_THROW_RUNTIME_ERROR( "Cloud point source exceeds the two-million-point budget." );
                }
            }
        }
        else {
            // Import bind-pose geometry on the authoring worker, without assets,
            // scene registration, GPU allocations or material/texture loading.
            Assimp::Importer importer{};
            const auto *scene{ importer.ReadFile( path.GetC_Str(), aiProcess_Triangulate | aiProcess_PreTransformVertices | aiProcess_JoinIdenticalVertices ) };
            if ( !scene ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot read cloud mesh/point source." );
            }
            for ( core::u32 meshIndex{}; meshIndex < scene->mNumMeshes; ++meshIndex ) {
                const auto &mesh{ *scene->mMeshes[meshIndex] };
                if ( positions.size() + mesh.mNumVertices > 2000000 ) {
                    MKT_THROW_RUNTIME_ERROR( "Cloud geometry exceeds the two-million-vertex budget." );
                }
                const core::u32 first{ static_cast<core::u32>( positions.size() ) };
                for ( core::u32 i{}; i < mesh.mNumVertices; ++i ) {
                    positions.push_back( { mesh.mVertices[i].x, mesh.mVertices[i].y, mesh.mVertices[i].z } );
                }
                if ( points ) {
                    continue;
                }
                for ( core::u32 i{}; i < mesh.mNumFaces; ++i ) {
                    const auto &face{ mesh.mFaces[i] };
                    if ( face.mNumIndices != 3 ) {
                        continue;
                    }
                    if ( indices.size() + 3 > 6000000 ) {
                        MKT_THROW_RUNTIME_ERROR( "Cloud geometry exceeds the triangle budget." );
                    }
                    for ( core::u32 corner{}; corner < 3; ++corner ) {
                        indices.push_back( first + face.mIndices[corner] );
                    }
                }
            }
        }
        if ( !points && indices.empty() ) {
            MKT_THROW_RUNTIME_ERROR( "Mesh cloud sources require closed triangle geometry." );
        }
        return renderer::CloudDensityBaker::Voxelize( positions, indices, core::uint3{ layer.mFluid.mResolution },
            layer.mPointRadius, layer.mFluid.mDetailType, layer.mFluid.mProfileDepth );
    }

    static auto DrawCloudImportOptions( renderer::CloudVolumeImportSettings &settings,
        const eastl::vector<eastl::string> &grids, bool slices ) -> bool {
        bool changed{};
        i32 resolution{ as<i32>( settings.mMaxResolution ) };
        if ( imgui::widget::CircleInt( "Maximum import axis", &resolution, 16, 256 ) ) {
            settings.mMaxResolution = as<u32>( resolution );
            changed = true;
        }
        if ( slices ) {
            i32 layout{ as<i32>( settings.mSliceLayout ) };
            if ( ImGui::Combo( PropertyLabel( "Slice channels" ).c_str(), &layout, "Profile / type / density (RGB)\0Distance / profile / type / density (RGBA)\0" ) ) {
                settings.mSliceLayout = as<renderer::CloudSliceLayout>( layout );
                changed = true;
            }
        }
        else {
            const auto channel{ [&]( const char *label, eastl::string &selection ) {
                if ( ImGui::BeginCombo( PropertyLabel( label ).c_str(), selection.empty() ? "Automatic" : selection.c_str() ) ) {
                    if ( ImGui::Selectable( "Automatic", selection.empty() ) ) {
                        selection.clear();
                        changed = true;
                    }
                    for ( const auto &name: grids ) {
                        if ( ImGui::Selectable( name.c_str(), selection == name ) ) {
                            selection = name;
                            changed = true;
                        }
                    }
                    ImGui::EndCombo();
                }
            } };
            channel( "Profile grid", settings.mProfileGrid );
            channel( "Detail grid", settings.mDetailGrid );
            channel( "Density grid", settings.mDensityGrid );
            changed |= DrawFloatProperty( "Imported detail default", &settings.mDetailType, { 0, 1 }, "%.2f", true );
            changed |= DrawFloatProperty( "Imported profile depth", &settings.mProfileDepth, { .001f, 1 }, "%.3f", true );
        }
        return changed;
    }

    auto DrawVolumeMaterial( VolumeMaterial &material ) -> bool {
        auto gradient{ material.GetColorGradient() };
        const bool gradientChanged{ DrawColorGradient( gradient, GradientDomain::eVolume ) };
        if ( gradientChanged ) {
            material.SetColorGradient( gradient );
        }
        auto settings{ material.GetSettings() };
        i32 model{ as<i32>( settings.mDensityModel ) };
        bool changed{ ImGui::Combo( PropertyLabel( MKT_LOC( "volume_density_model" ) ).c_str(), &model, MKT_LOC( "volume_density_models" ).c_str() ) };
        changed |= gradientChanged;
        settings.mDensityModel = as<VolumeDensityModel>( model );
        changed |= DrawFloatProperty( MKT_LOC( "volume_density" ).c_str(), &settings.mDensity, { 0, 10000 }, "%.3f", true );
        changed |= DrawFloatVectorProperty( MKT_LOC( "volume_absorption" ).c_str(), &settings.mAbsorption.x, 3, { 0, 10000 }, "%.5f", true );
        changed |= DrawFloatVectorProperty( MKT_LOC( "volume_scattering" ).c_str(), &settings.mScattering.x, 3, { 0, 10000 }, "%.5f", true );
        changed |= DrawFloatProperty( MKT_LOC( "volume_anisotropy" ), &settings.mAnisotropy, { -0.99f, 0.99f }, "%.3f", true );

        if ( settings.mDensityModel == VolumeDensityModel::eExponentialHeight ) {
            changed |= DrawFloatProperty( MKT_LOC( "volume_height_falloff" ).c_str(), &settings.mHeightFalloff, { 0, 10000 }, "%.4f", true );
            ImGui::TextWrapped( "%s", MKT_LOC( "volume_height_help" ).c_str() );
        }
        const bool cloudscape{ settings.mDensityModel == VolumeDensityModel::eCloudscape };

        if ( settings.mDensityModel == VolumeDensityModel::eProceduralCloud || cloudscape ) {
            i32 form{ as<i32>( settings.mCloudForm ) };
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( MKT_LOC( "cloud_form" ).c_str() );
            ImGui::SameLine();
            ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x );
            if ( ImGui::Combo( "##CloudForm", &form, MKT_LOC( "cloud_form_options" ).c_str() ) ) {
                settings.mCloudForm = as<renderer::CloudForm>( form );
                changed = true;
            }
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( "Pattern seed" );
            ImGui::SameLine();
            ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x );
            changed |= ImGui::InputScalar( "##CloudPatternSeed", ImGuiDataType_U32, &settings.mCloudSeed );
            if ( ImGui::IsItemHovered() ) {
                ImGui::SetTooltip( "Use the same nonzero seed to reproduce a cloud pattern. Zero uses the entity seed." );
            }
            // Cloudscapes take their shape from the weather map, not from seeded formations.
            if ( !cloudscape ) {
                i32 formations{ as<i32>( settings.mCloudFormationCount ) };
                if ( imgui::widget::CircleInt( "Cloud formations", &formations, 1, 64 ) ) {
                    settings.mCloudFormationCount = as<u32>( formations );
                    changed = true;
                }
                changed |= DrawFloatProperty( "Formation scale", &settings.mCloudFormationScale, { .2f, 3 }, "%.2f", true );
                changed |= DrawFloatProperty( "Formation variation", &settings.mCloudFormationVariation, { 0, 1 }, "%.2f", true );
                changed |= DrawFloatProperty( MKT_LOC( "cloud_profile_depth" ), &settings.mCloudProfileDepth, { .001f, 1.0f }, "%.3f", true );
            }
            changed |= DrawFloatProperty( MKT_LOC( "volume_coverage" ), &settings.mCoverage, { 0, 1 }, "%.3f", true );
            changed |= DrawFloatProperty( MKT_LOC( "cloud_weather_scale" ), &settings.mWeatherScale, { .000001f, .01f }, "%.6f /m", true );
            changed |= DrawFloatProperty( MKT_LOC( "cloud_coverage_variation" ), &settings.mCoverageVariation, { 0, 1 }, "%.2f", true );
            changed |= DrawFloatProperty( MKT_LOC( "cloud_type_variation" ), &settings.mCloudTypeVariation, { 0, 1 }, "%.2f", true );
            changed |= DrawFloatProperty( MKT_LOC( "cloud_height_variation" ), &settings.mCloudHeightVariation, { 0, 1 }, "%.2f", true );
            changed |= DrawFloatProperty( MKT_LOC( "cloud_wind_shear" ), &settings.mWindShear, { 0, 2000 }, "%.1f m", true );
            changed |= DrawFloatProperty( MKT_LOC( "volume_noise_scale" ).c_str(), &settings.mNoiseScale, { 0.000001f, 10000 }, "%.5f", true );
            changed |= DrawFloatProperty( MKT_LOC( "volume_erosion_scale" ).c_str(), &settings.mErosionScale, { 0.000001f, 10000 }, "%.5f", true );
            changed |= DrawFloatProperty( MKT_LOC( "volume_erosion" ), &settings.mErosion, { 0, 1 }, "%.3f", true );
            i32 octaves{ as<i32>( settings.mOctaves ) };
            if ( ImGui::SliderInt( PropertyLabel( MKT_LOC( "volume_octaves" ) ).c_str(), &octaves, 1, 8 ) ) {
                settings.mOctaves = as<u32>( octaves );
                changed = true;
            }
        }
        if ( settings.mDensityModel == VolumeDensityModel::eProceduralCloud || settings.mDensityModel == VolumeDensityModel::eDensityGrid || cloudscape ) {
            changed |= DrawFloatProperty( MKT_LOC( "cloud_droplet_diameter" ), &settings.mDropletDiameter, { 5.0f, 50.0f }, "%.1f um", true );

            if ( material.GetCloudGrid().empty() || settings.mDensityModel != VolumeDensityModel::eDensityGrid ) {
                changed |= DrawFloatProperty( "Wispy / billowy", &settings.mCloudDetailType, { 0, 1 }, "%.2f", true );
            }
            if ( settings.mDensityModel == VolumeDensityModel::eDensityGrid ) {
                changed |= DrawFloatProperty( "Detail frequency", &settings.mErosionScale, { .00001f, 1.0f }, "%.5f", true );
                changed |= DrawFloatProperty( "Detail erosion", &settings.mErosion, { 0, 1 }, "%.3f", true );
            }
        }
        if ( settings.mDensityModel == VolumeDensityModel::eDensityGrid ) {
            static std::future<void> volumeExport{};
            if ( volumeExport.valid() && volumeExport.wait_for( std::chrono::seconds{ 0 } ) == std::future_status::ready ) {
                try {
                    volumeExport.get();
                    MKT_CORE_LOGGER_INFO( "Cloud VDB export completed." );
                } catch ( const std::exception &error ) {
                    MKT_CORE_LOGGER_ERROR( "Cloud export: {}", error.what() );
                }
            }
            static std::future<renderer::CloudImportedVolume> volumeImport{};
            static core::Ref<VolumeMaterial> importTarget{};
            static filesystem::Path importPath{};
            static renderer::CloudVolumeImportSettings importSettings{};
            static eastl::vector<eastl::string> gridNames{};
            if ( volumeImport.valid() && importTarget.GetPtr() == &material &&
                 volumeImport.wait_for( std::chrono::seconds{ 0 } ) == std::future_status::ready ) {
                try {
                    auto imported{ volumeImport.get() };
                    material.SetCloudGrid( imported.mGrid.mDimensions, imported.mGrid.mVoxels );
                    settings.mDensity = imported.mDensityMultiplier;
                    settings.mDensityModel = VolumeDensityModel::eDensityGrid;
                    changed = true;
                    MKT_CORE_LOGGER_INFO( "Imported cloud domain: {} x {} x {} world units.",
                        imported.mWorldMaximum.x - imported.mWorldMinimum.x, imported.mWorldMaximum.y - imported.mWorldMinimum.y,
                        imported.mWorldMaximum.z - imported.mWorldMinimum.z );
                } catch ( const std::exception &error ) {
                    MKT_CORE_LOGGER_ERROR( "Cloud import: {}", error.what() );
                }
                importTarget.Reset();
            }
            ImGui::BeginDisabled( volumeImport.valid() );
            if ( ImGui::Button( MKT_LOC( "volume_import_grid" ).c_str() ) ) {
                const auto path{ filesystem::OpenFileDialog( { { "Cloud volume / TGA slice", "vdb;tga;mktvol" } } ) };
                if ( !path.IsEmpty() ) {
                    importPath = path;
                    gridNames.clear();
                    if ( path.IsExtension( ".vdb" ) ) {
                        try {
                            gridNames = renderer::CloudVolumeIO::ListVdbGrids( path );
                        } catch ( const std::exception &error ) {
                            MKT_CORE_LOGGER_ERROR( "{}", error.what() );
                        }
                    }
                }
            }
            if ( !importPath.IsEmpty() ) {
                ImGui::TextWrapped( "%s", importPath.GetC_Str() );
                DrawCloudImportOptions( importSettings, gridNames, importPath.IsExtension( ".tga" ) );
                if ( ImGui::Button( "Import selected volume" ) ) {
                    importTarget = core::Ref<VolumeMaterial>{ &material };
                    volumeImport = std::async( std::launch::async, [path = importPath, options = importSettings]() {
                        if ( path.IsExtension( ".vdb" ) ) {
                            return renderer::CloudVolumeIO::ImportVdb( path, options );
                        }
                        if ( path.IsExtension( ".tga" ) ) {
                            return renderer::CloudVolumeIO::ImportSlices( path, options );
                        }
                        auto source{ core::Ref<VolumeMaterial>::New() };
                        source->ImportDensityGrid( path );
                        renderer::CloudImportedVolume result{};
                        result.mDensityMultiplier = source->GetSettings().mDensity;
                        result.mGrid.mDimensions = source->GetGridDimensions();
                        result.mGrid.mVoxels = source->GetCloudGrid().empty() ? renderer::CloudDensityBaker::BuildVolume(
                                                                                    source->GetGridDimensions(), source->GetDensityGrid() )
                                                                              : source->GetCloudGrid();
                        return result;
                    } );
                }
            }
            ImGui::EndDisabled();
            if ( volumeImport.valid() ) {
                ImGui::TextDisabled( "Volume import pending..." );
            }
            ImGui::BeginDisabled( volumeExport.valid() );
            if ( !material.GetCloudGrid().empty() && ImGui::Button( "Export VDB..." ) ) {
                const auto path{ filesystem::SaveFileDialog( "cloud.vdb", { { "OpenVDB volume", "vdb" } } ) };
                if ( !path.IsEmpty() ) {
                    try {
                        renderer::CloudImportedVolume output{};
                        output.mGrid = { material.GetGridDimensions(), material.GetCloudGrid() };
                        output.mWorldMaximum = material.GetCloudAuthoring().mDomainAspect;
                        output.mDensityMultiplier = settings.mDensity;
                        volumeExport = std::async( std::launch::async, [path, snapshot = eastl::move( output )]() {
                            renderer::CloudVolumeIO::ExportVdb( path, snapshot );
                        } );
                    } catch ( const std::exception &error ) {
                        MKT_CORE_LOGGER_ERROR( "Cloud export: {}", error.what() );
                    }
                }
            }
            ImGui::EndDisabled();
            if ( volumeExport.valid() ) {
                ImGui::TextDisabled( "Volume export pending..." );
            }
            const auto dimensions{ material.GetGridDimensions() };
            ImGui::Text( "%s: %u x %u x %u", MKT_LOC( "volume_grid" ).c_str(), dimensions.x, dimensions.y, dimensions.z );
            ImGui::TextWrapped( "%s", MKT_LOC( material.GetCloudGrid().empty() ? "volume_grid_help" : "cloud_grid_help" ).c_str() );
            if ( material.GetDensityGrid().empty() ) {
                ImGui::TextDisabled( "%s", MKT_LOC( "volume_empty_grid" ).c_str() );
            }
        }
        static std::future<renderer::CloudDensityBake> cloudBake{};
        static core::Ref<VolumeMaterial> cloudBakeTarget{};
        if ( cloudBake.valid() && cloudBakeTarget.GetPtr() == &material &&
             cloudBake.wait_for( std::chrono::seconds{ 0 } ) == std::future_status::ready ) {
            try {
                auto result{ cloudBake.get() };
                material.SetCloudGrid( result.mDimensions, result.mVoxels );
                settings.mDensityModel = VolumeDensityModel::eDensityGrid;
                changed = true;
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "Cloud authoring: {}", error.what() );
            }
            cloudBakeTarget.Reset();
        }

        if ( ImGui::CollapsingHeader( "Cloud authoring" ) ) {
            ImGui::PushID( &material );
            auto recipe{ material.GetCloudAuthoring() };
            bool recipeChanged{};
            static i32 selection{};
            ImGui::TextWrapped( "Grow fluid shapes, assemble transformed layers, cut holes and bake a cloudscape. Save the material to retain the recipe and baked fields." );
            ImGui::BeginDisabled( cloudBake.valid() );
            if ( ImGui::Button( "Cumulus sky recipe" ) ) {
                recipe = renderer::CloudDensityBaker::CreateCumulusSkyRecipe();
                recipeChanged = true;
                selection = 0;
            }
            auto size{ recipe.mDimensions == core::uint3{} ? core::uint3{ recipe.mResolution } : recipe.mDimensions };
            const char *axes[]{ "Output voxels X", "Output voxels Y", "Output voxels Z" };
            for ( core::u32 axis{}; axis < 3; ++axis ) {
                i32 value{ as<i32>( size[axis] ) };
                if ( imgui::widget::CircleInt( axes[axis], &value, 16, 256 ) ) {
                    size[axis] = as<u32>( value );
                    recipe.mDimensions = size;
                    recipeChanged = true;
                }
            }
            recipeChanged |= DrawFloatVectorProperty( "Domain proportions", &recipe.mDomainAspect.x, 3, { .001f, 1000 }, "%.3f", true );
            recipeChanged |= DrawFloatProperty( "Profile depth", &recipe.mProfileDepth, { .001f, 1 }, "%.3f", true );
            ImGui::BeginDisabled( recipe.mLayers.size() >= 32 );
            if ( ImGui::Button( "Add layer" ) ) {
                recipe.mLayers.push_back( {} );
                selection = as<i32>( recipe.mLayers.size() ) - 1;
                recipeChanged = true;
            }
            ImGui::EndDisabled();
            if ( !recipe.mLayers.empty() ) {
                selection = glm::clamp( selection, 0, as<i32>( recipe.mLayers.size() ) - 1 );
                for ( i32 index{}; index < as<i32>( recipe.mLayers.size() ); ++index ) {
                    ImGui::PushID( index );
                    const auto label{ string::Format( "Layer {}{}", index + 1, recipe.mLayers[index].mEnabled ? "" : " (disabled)" ) };
                    if ( ImGui::Selectable( label.c_str(), selection == index ) ) {
                        selection = index;
                    }
                    ImGui::PopID();
                }
                ImGui::BeginDisabled( selection == 0 );
                if ( ImGui::Button( "Move up" ) ) {
                    eastl::swap( recipe.mLayers[selection], recipe.mLayers[selection - 1] );
                    --selection;
                    recipeChanged = true;
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::BeginDisabled( selection + 1 >= as<i32>( recipe.mLayers.size() ) );
                if ( ImGui::Button( "Move down" ) ) {
                    eastl::swap( recipe.mLayers[selection], recipe.mLayers[selection + 1] );
                    ++selection;
                    recipeChanged = true;
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if ( ImGui::Button( "Remove" ) ) {
                    recipe.mLayers.erase( recipe.mLayers.begin() + selection );
                    selection = glm::max( selection - 1, 0 );
                    recipeChanged = true;
                }
            }
            if ( !recipe.mLayers.empty() ) {
                auto &layer{ recipe.mLayers[selection] };
                recipeChanged |= DrawSwitchProperty( "Layer enabled", layer.mEnabled );
                i32 source{ as<i32>( layer.mSource ) }, operation{ as<i32>( layer.mOperation ) };
                if ( ImGui::Combo( PropertyLabel( "Source" ).c_str(), &source, "Fluid simulation\0Ellipsoid\0Box\0Imported grid\0Closed mesh\0Point cloud\0" ) ) {
                    layer.mSource = as<renderer::CloudLayerSource>( source );
                    recipeChanged = true;
                }
                if ( ImGui::Combo( PropertyLabel( "Operation" ).c_str(), &operation, "Union\0Subtract\0Intersect\0Replace\0" ) ) {
                    layer.mOperation = as<renderer::CloudLayerOperation>( operation );
                    recipeChanged = true;
                }
                recipeChanged |= DrawFloatVectorProperty( "Offset", &layer.mOffset.x, 3, { -2, 2 }, "%.3f", true );
                recipeChanged |= DrawFloatVectorProperty( "Scale", &layer.mScale.x, 3, { .01f, 4 }, "%.3f", true );
                recipeChanged |= DrawFloatVectorProperty( "Rotation", &layer.mRotation.x, 3, { -180, 180 }, "%.1f", true );
                recipeChanged |= DrawFloatProperty( "Opacity", &layer.mOpacity, { 0, 1 }, "%.3f", true );
                recipeChanged |= DrawFloatProperty( "Erosion / cutout", &layer.mErosion, { 0, 1 }, "%.3f", true );
                recipeChanged |= DrawFloatProperty( "Edge softness", &layer.mSoftness, { .001f, 1 }, "%.3f", true );
                if ( layer.mSource == renderer::CloudLayerSource::eGrid || layer.mSource == renderer::CloudLayerSource::eMesh ||
                     layer.mSource == renderer::CloudLayerSource::ePointCloud ) {
                    const char *hint{ layer.mSource == renderer::CloudLayerSource::eMesh ? "Choose a closed, watertight mesh." : layer.mSource == renderer::CloudLayerSource::ePointCloud ? "Choose a point cloud (.xyz or mesh vertices)."
                                                                                                                                                                                          : "Choose a VDB, numbered TGA slice, .mktvol grid or baked volume material." };
                    ImGui::TextWrapped( "%s", layer.mAssetPath.empty() ? hint : layer.mAssetPath.c_str() );
                    if ( ImGui::Button( "Choose cloud source..." ) ) {
                        const auto path{ layer.mSource == renderer::CloudLayerSource::eGrid ? filesystem::OpenFileDialog( { { "Cloud grid / material", "vdb;tga;mktvol;mktmtl" } } ) : filesystem::OpenFileDialog( { { "Geometry / points", "gltf;glb;fbx;obj;ply;xyz" } } ) };
                        if ( !path.IsEmpty() ) {
                            layer.mAssetPath = path.ToAbsolute().GetC_Str();
                            recipeChanged = true;
                        }
                    }
                }
                if ( layer.mSource == renderer::CloudLayerSource::eGrid && !layer.mAssetPath.empty() ) {
                    const filesystem::Path path{ layer.mAssetPath };
                    static eastl::string inspectedPath{};
                    static eastl::vector<eastl::string> inspectedGrids{};
                    if ( path.IsExtension( ".vdb" ) && inspectedPath != layer.mAssetPath ) {
                        inspectedPath = layer.mAssetPath;
                        inspectedGrids.clear();
                        try {
                            inspectedGrids = renderer::CloudVolumeIO::ListVdbGrids( path );
                        } catch ( const std::exception &error ) {
                            MKT_CORE_LOGGER_ERROR( "{}", error.what() );
                        }
                    }
                    if ( path.IsExtension( ".vdb" ) || path.IsExtension( ".tga" ) ) {
                        recipeChanged |= DrawCloudImportOptions( layer.mImport, inspectedGrids, path.IsExtension( ".tga" ) );
                    }
                }
                if ( layer.mSource == renderer::CloudLayerSource::eMesh || layer.mSource == renderer::CloudLayerSource::ePointCloud ) {
                    i32 resolution{ as<i32>( layer.mFluid.mResolution ) };
                    if ( imgui::widget::CircleInt( "Source voxels", &resolution, 16, 256 ) ) {
                        layer.mFluid.mResolution = as<u32>( resolution );
                        recipeChanged = true;
                    }
                    if ( layer.mSource == renderer::CloudLayerSource::ePointCloud ) {
                        recipeChanged |= DrawFloatProperty( "Point radius", &layer.mPointRadius, { .001f, .5f }, "%.3f", true );
                    }
                }
                auto &fluid{ layer.mFluid };
                if ( layer.mSource != renderer::CloudLayerSource::eGrid ) {
                    recipeChanged |= DrawFloatProperty( "Wispy / billowy", &fluid.mDetailType, { 0, 1 }, "%.2f", true );
                }
                if ( layer.mSource == renderer::CloudLayerSource::eFluid ) {
                    i32 form{ as<i32>( fluid.mCloudForm ) };
                    if ( ImGui::Combo( PropertyLabel( "Cloud form" ).c_str(), &form, MKT_LOC( "cloud_form_options" ).c_str() ) ) {
                        fluid.mCloudForm = as<renderer::CloudForm>( form );
                        recipeChanged = true;
                    }
                    i32 cells{ as<i32>( fluid.mResolution ) }, steps{ as<i32>( fluid.mSteps ) }, pressure{ as<i32>( fluid.mPressureIterations ) };
                    if ( imgui::widget::CircleInt( "Fluid resolution", &cells, 16, 96 ) ) {
                        fluid.mResolution = as<u32>( cells );
                        recipeChanged = true;
                    }
                    if ( imgui::widget::CircleInt( "Bake steps", &steps, 1, 128 ) ) {
                        fluid.mSteps = as<u32>( steps );
                        recipeChanged = true;
                    }
                    if ( imgui::widget::CircleInt( "Pressure iterations", &pressure, 8, 128 ) ) {
                        fluid.mPressureIterations = as<u32>( pressure );
                        recipeChanged = true;
                    }
                    recipeChanged |= ImGui::InputScalar( PropertyLabel( "Bake seed" ).c_str(), ImGuiDataType_U32, &fluid.mSeed );
                    recipeChanged |= DrawFloatProperty( "Buoyancy", &fluid.mBuoyancy, { 0, 4 }, "%.2f", true );
                    recipeChanged |= DrawFloatProperty( "Vorticity", &fluid.mVorticity, { 0, 4 }, "%.2f", true );
                    recipeChanged |= DrawFloatProperty( "Humidity", &fluid.mHumidity, { 0, 1 }, "%.2f", true );
                    recipeChanged |= DrawFloatProperty( "Cooling", &fluid.mCooling, { 0, 4 }, "%.2f", true );
                    recipeChanged |= DrawFloatProperty( "Condensation", &fluid.mCondensation, { 0, 4 }, "%.2f", true );
                    recipeChanged |= DrawFloatProperty( "Evaporation", &fluid.mEvaporation, { 0, 4 }, "%.2f", true );
                    recipeChanged |= DrawFloatProperty( "Wind shear", &fluid.mWindShear, { -8, 8 }, "%.2f", true );
                }
            }
            if ( recipeChanged ) {
                try {
                    material.SetCloudAuthoring( recipe );
                    changed = true;
                } catch ( const std::exception &error ) {
                    MKT_CORE_LOGGER_ERROR( "Cloud recipe: {}", error.what() );
                    recipe = material.GetCloudAuthoring();
                }
            }
            ImGui::BeginDisabled( recipe.mLayers.empty() );
            if ( ImGui::Button( "Bake cloudscape" ) ) {
                cloudBakeTarget = core::Ref<VolumeMaterial>{ &material };
                cloudBake = std::async( std::launch::async, [recipe = eastl::move( recipe )]() {
                    eastl::vector<renderer::CloudLayerGrid> grids( recipe.mLayers.size() );
                    for ( usize index{}; index < recipe.mLayers.size(); ++index ) {
                        const auto &layer{ recipe.mLayers[index] };
                        if ( !layer.mEnabled ) {
                            continue;
                        }
                        if ( layer.mSource == renderer::CloudLayerSource::eMesh || layer.mSource == renderer::CloudLayerSource::ePointCloud ) {
                            grids[index] = ReadCloudGeometry( layer );
                            continue;
                        }
                        if ( layer.mSource != renderer::CloudLayerSource::eGrid ) {
                            continue;
                        }
                        auto source{ core::Ref<VolumeMaterial>::New() };
                        const filesystem::Path path{ layer.mAssetPath };
                        if ( path.IsExtension( ".mktvol" ) || path.IsExtension( ".vdb" ) || path.IsExtension( ".tga" ) ) {
                            source->ImportDensityGrid( path, layer.mImport );
                        }
                        else {
                            source->Deserialize( path );
                        }
                        grids[index].mDimensions = source->GetGridDimensions();
                        grids[index].mVoxels = source->GetCloudGrid().empty() ? renderer::CloudDensityBaker::BuildVolume( source->GetGridDimensions(), source->GetDensityGrid(), layer.mFluid.mDetailType ) : source->GetCloudGrid();
                    }
                    return renderer::CloudDensityBaker::Compose( recipe, grids );
                } );
            }
            ImGui::EndDisabled();
            ImGui::EndDisabled();
            if ( cloudBake.valid() ) {
                ImGui::TextDisabled( "Bake pending: %s", cloudBakeTarget->GetName().c_str() );
            }
            ImGui::PopID();
        }

        if ( changed ) {
            material.SetSettings( settings );
        }
        return changed;
    }

    // In the order of "material_checkerboard_patterns".
    enum class CheckerboardPattern {
        eSquares,
        eLines,
        eLinesAndSmallSquares,
        eCount,
    };

    // What a pattern starts with, a floor that doesn't distract from what stands on it.
    MKT_NODISCARD static auto MakeCheckerboard( const CheckerboardPattern pattern ) -> material::CheckerboardSettings {
        switch ( pattern ) {
            case CheckerboardPattern::eLines:
                return material::CheckerboardSettings{
                    .mColorA = core::float3{ 0.22f, 0.22f, 0.2244f },
                    .mColorB = core::float3{ 0.13f, 0.13f, 0.1326f },
                    .mLineWidth = 0.02f,
                };
            case CheckerboardPattern::eLinesAndSmallSquares:
                return material::CheckerboardSettings{
                    .mHasSmallSquares = true,
                    .mColorA = core::float3{ 0.235f, 0.238f, 0.246f },
                    .mColorB = core::float3{ 0.075f, 0.077f, 0.082f },
                    .mLineWidth = 0.022f,
                };
            default:
                return material::CheckerboardSettings{};
        }
    }

    MKT_NODISCARD static auto GetCheckerboardPattern( const material::CheckerboardSettings &settings ) -> CheckerboardPattern {
        if ( settings.mHasSmallSquares ) {
            return CheckerboardPattern::eLinesAndSmallSquares;
        }

        return settings.mLineWidth > 0.0f ? CheckerboardPattern::eLines : CheckerboardPattern::eSquares;
    }

    auto MakeDefaultCheckerboard() -> material::CheckerboardSettings {
        return MakeCheckerboard( CheckerboardPattern::eLinesAndSmallSquares );
    }

    // Colors that someone chose stay; those a pattern came with make way for the next one's.
    static auto SetCheckerboardPattern( material::CheckerboardSettings &settings, const CheckerboardPattern pattern ) -> void {
        const auto old{ MakeCheckerboard( GetCheckerboardPattern( settings ) ) };
        const auto next{ MakeCheckerboard( pattern ) };

        if ( settings.mColorA == old.mColorA && settings.mColorB == old.mColorB ) {
            settings.mColorA = next.mColorA;
            settings.mColorB = next.mColorB;
        }

        settings.mHasSmallSquares = next.mHasSmallSquares;
        settings.mLineWidth = next.mLineWidth * settings.mCellSize;
    }

    // Switched off, and as every material starts.
    MKT_NODISCARD static auto IsUntouched( const material::CheckerboardSettings &settings ) -> bool {
        const material::CheckerboardSettings initial{};
        return !settings.mEnabled && GetCheckerboardPattern( settings ) == CheckerboardPattern::eSquares &&
               settings.mCellSize == initial.mCellSize && settings.mOffset == initial.mOffset &&
               settings.mColorA == initial.mColorA && settings.mColorB == initial.mColorB;
    }

    auto DrawSurfaceDetail( SurfaceMaterial &material ) -> bool {
        auto gradient{ material.GetColorGradient() };
        bool changed{ DrawColorGradient( gradient, GradientDomain::eSurface ) };
        if ( changed ) {
            material.SetColorGradient( gradient );
        }
        if ( ImGui::CollapsingHeader( MKT_LOC( "material_checkerboard" ).c_str() ) ) {
            auto checker{ IsUntouched( material.GetCheckerboard() ) ? MakeDefaultCheckerboard() : material.GetCheckerboard() };
            bool edited{};

            if ( ImGui::BeginTable( "##Checkerboard", 2, ImGuiTableFlags_SizingStretchSame ) ) {
                const auto row{ []( core::cstr key ) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextUnformatted( MKT_LOC( key ).c_str() );
                    ImGui::TableNextColumn();
                    ImGui::SetNextItemWidth( -1.0f );
                } };

                row( "material_checkerboard_enabled" );
                edited |= imgui::widget::ToggleSwitch( "##CheckerboardEnabled", checker.mEnabled );
                ImGui::BeginDisabled( !checker.mEnabled );
                row( "material_checkerboard_pattern" );

                if ( auto pattern{ static_cast<int>( GetCheckerboardPattern( checker ) ) };
                     ImGui::Combo( "##CheckerboardPattern", &pattern, MKT_LOC( "material_checkerboard_patterns" ).c_str() ) ) {
                    SetCheckerboardPattern( checker, static_cast<CheckerboardPattern>( pattern ) );
                    edited = true;
                }

                row( "material_checkerboard_cell_size" );
                edited |= DrawFloatProperty( "##CheckerboardCellSize", &checker.mCellSize, { 0.01f, 100.0f }, "%.2f", false );
                row( "material_checkerboard_line_width" );
                edited |= DrawFloatProperty( "##CheckerboardLineWidth", &checker.mLineWidth, { 0.0f, 1.0f }, "%.3f", false );
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "material_checkerboard_line_width_description" ).c_str() );
                row( "material_checkerboard_color_a" );
                edited |= ImGui::ColorEdit3( "##CheckerboardColorA", &checker.mColorA.x );
                row( "material_checkerboard_color_b" );
                edited |= ImGui::ColorEdit3( "##CheckerboardColorB", &checker.mColorB.x );
                row( "material_checkerboard_offset" );
                edited |= DrawFloatVectorProperty( "##CheckerboardOffset", &checker.mOffset.x, 3, { 0, 0 }, "%.3f", false );
                ImGui::EndDisabled();
                ImGui::EndTable();
            }

            if ( edited ) {
                material.SetCheckerboard( checker );
                changed = true;
            }
        }

        if ( ImGui::CollapsingHeader( "Foliage wind" ) ) {
            auto wind{ material.GetFoliageWind() };
            bool edited{};
            ImGui::PushID( "FoliageWind" );
            edited |= DrawSwitchProperty( "Enabled", wind.mEnabled );
            ImGui::BeginDisabled( !wind.mEnabled );
            edited |= DrawFloatProperty( "Tree height (m)", &wind.mHeight, { .01f, 100.0f }, "%.2f", true );
            edited |= DrawFloatProperty( "Root height (m)", &wind.mRootHeight, { -100, 100 }, "%.3f", false );
            edited |= DrawFloatProperty( "Trunk bend", &wind.mTrunkBend, { 0, .25f }, "%.3f", true );
            edited |= DrawFloatProperty( "Branch motion (m)", &wind.mBranchMotion, { 0, 2 }, "%.3f", true );
            edited |= DrawFloatProperty( "Leaf flutter (m)", &wind.mLeafFlutter, { 0, .5f }, "%.3f", true );
            edited |= DrawFloatProperty( "Frequency", &wind.mFrequency, { 0, 10 }, "%.2f", true );
            ImGui::EndDisabled();
            ImGui::PopID();

            if ( edited ) {
                material.SetFoliageWind( wind );
                changed = true;
            }
        }

        if ( ImGui::CollapsingHeader( "Height mapping" ) ) {
            ImGui::PushID( "Height mapping" );
            auto height{ material.GetHeightMapping() };
            int mode{ static_cast<int>( height.mMode ) };
            bool edited{ ImGui::Combo( PropertyLabel( "Method" ).c_str(), &mode, "None\0Bump\0Parallax occlusion\0Displacement\0" ) };
            height.mMode = static_cast<HeightMappingMode>( mode );
            const auto path{ material.GetTexturePath( MapType::eHeight ) };
            ImGui::Button( path.IsEmpty() ? "Drop height texture here" : path.GetC_Str(), { ImGui::GetContentRegionAvail().x, 0 } );
            if ( ImGui::BeginDragDropTarget() ) {
                if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_IMAGE" ) } ) {
                    if ( payload->Data && payload->DataSize > 1 && static_cast<const char *>( payload->Data )[payload->DataSize - 1] == 0 ) {
                        material.SetTextureReference( MapType::eHeight, filesystem::Path{ static_cast<const char *>( payload->Data ) } );
                        changed = true;
                    }
                }
                ImGui::EndDragDropTarget();
            }
            if ( !path.IsEmpty() && ImGui::SmallButton( "Clear height texture" ) ) {
                material.SetTextureReference( MapType::eHeight, {} );
                changed = true;
            }
            edited |= DrawFloatProperty( "Height scale", &height.mScale, { -1000, 1000 }, "%.4f", false );
            edited |= DrawFloatProperty( "Midlevel", &height.mMidlevel, { 0, 1 }, "%.3f", false );
            int uv{ material.GetUvSet( MapType::eHeight ) };
            if ( ImGui::Combo( PropertyLabel( "Height UV set" ).c_str(), &uv, "UV0\0UV1\0" ) ) {
                material.SetUvSet( MapType::eHeight, uv );
                changed = true;
            }
            if ( height.mMode == HeightMappingMode::eParallax ) {
                int steps{ static_cast<int>( height.mSteps ) };
                edited |= ImGui::SliderInt( PropertyLabel( "Maximum steps" ).c_str(), &steps, 8, 128 );
                height.mSteps = static_cast<u32>( steps );
            }
            ImGui::TextWrapped( "Height is linear grayscale. Displacement moves existing vertices and needs a sufficiently subdivided mesh; it does not alter physics colliders." );
            if ( edited ) {
                material.SetHeightMapping( height );
                changed = true;
            }
            ImGui::PopID();
        }
        return changed;
    }
}// namespace mikoto::editor
