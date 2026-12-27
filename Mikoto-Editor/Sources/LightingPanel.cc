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
#include <EASTL/sort.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>
#include <Engine/RuntimeConsole.hh>
#include <Text/LocalizationService.hh>

#include <Memory/Allocator.hh>

#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>

#include <Scene/World.hh>

#include <ImGui/Utility.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/IconsMaterialDesign.h>

#include <Panels/LightingPanel.hh>

#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/SceneUndo.hh>
#include <Application/SkyProperties.hh>

namespace mikoto::editor {

    using namespace mikoto::imgui;
    using namespace mikoto::core;
    using namespace mikoto::renderer;
    using namespace mikoto::renderer::rhi;

    // Picks the scene's sun among its directional lights; Automatic takes the brightest.
    // The directional light's "Use as sun" box sets the same value.
    static auto DrawSunPicker( const scene::World &scene, AtmosphereSettings &settings ) -> bool {
        struct Choice {
            u32 mGuid{};
            eastl::string mName{};
        };

        eastl::vector<Choice> lights{};

        for ( const auto [entity, tag, light]: scene.GetRegistry().view<const scene::TagComponent, const scene::LightComponent>().each() ) {
            if ( light.GetActiveType() == LightType::eDirectional ) {
                lights.push_back( { .mGuid = tag.GetGuid(), .mName = tag.GetTag() } );
            }
        }

        eastl::sort( lights.begin(), lights.end(), []( const Choice &left, const Choice &right ) { return left.mName < right.mName; } );

        const auto current{ scene.FindSunLight() };
        const auto nameOf = [&lights]( const u32 guid ) -> eastl::string {
            const auto found{ eastl::find_if( lights.begin(), lights.end(), [guid]( const Choice &choice ) { return choice.mGuid == guid; } ) };
            return found != lights.end() ? found->mName : eastl::string{};
        };

        const eastl::string automatic{ MKT_LOC( "lighting_sun_automatic" ) };
        eastl::string preview{ settings.mSunActor != 0 ? nameOf( settings.mSunActor ) : automatic };

        // Automatic also says which light it found.
        if ( settings.mSunActor == 0 && current ) {
            preview += " · ";
            preview += nameOf( current->mGuid );
        }

        bool changed{};

        if ( ImGui::BeginCombo( PropertyLabel( widget::LocalizedLabel( "lighting_sun_light", "Sun light" ) ).c_str(), preview.c_str() ) ) {
            if ( ImGui::Selectable( automatic.c_str(), settings.mSunActor == 0 ) ) {
                settings.mSunActor = 0;
                changed = true;
            }

            for ( const auto &light: lights ) {
                ImGui::PushID( static_cast<int>( light.mGuid ) );

                if ( ImGui::Selectable( light.mName.c_str(), settings.mSunActor == light.mGuid ) ) {
                    settings.mSunActor = light.mGuid;
                    changed = true;
                }

                ImGui::PopID();
            }

            ImGui::EndCombo();
        }

        // A chosen light that is inactive or deleted falls back to Automatic.
        if ( settings.mSunActor != 0 && ( !current || current->mGuid != settings.mSunActor ) ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "lighting_sun_missing" ).c_str() );
        }

        return changed;
    }

    LightingPanel::LightingPanel( const LightingPanelCreateInfo& info )
        : Panel{ "Lighting", "Panel", info.mGroup, info.mIsToggleable },
          mEditorState{ info.mState } {
        MKT_BEGIN_PROFILER();
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_LIGHTBULB, mPanelName );
    }

    auto LightingPanel::OnRender( float timeStep ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mPanelIsVisible ) {
            return;
        }

        ImVec2 initialSize{ ImVec2( 400.0f, 300.0f ) };
        ImGui::SetNextWindowSize( initialSize, ImGuiCond_FirstUseEver );

        imgui::BeginWindow( GetHeaderName().data(), MKT_ADDRESSOF( mPanelIsVisible ),
            ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize );

        // Get the total width available in the current window
        core::f32 availableWidth{ ImGui::GetContentRegionAvail().x };

        core::i32 tabCount{ 3 };

        core::f32 itemSpacingX{ ImGui::GetStyle().ItemSpacing.x };
        core::f32 tabWidth{ ( availableWidth / tabCount ) - ( itemSpacingX * 0.5f ) };

        ImGui::PushStyleVar( ImGuiStyleVar_TabMinWidthBase, tabWidth );

        if ( ImGui::BeginTabBar( "LightingTabBar", ImGuiTabBarFlags_FittingPolicyResizeDown ) ) {
            if ( ImGui::BeginTabItem( MKT_LOC( "lighting_environment" ).c_str() ) ) {
                DrawEnvironment();
                ImGui::EndTabItem();
            }

            imgui::SetCursorHandOnLastItemHovered();

            if ( ImGui::BeginTabItem( MKT_LOC( "lighting_lights" ).c_str() ) ) {
                ImGui::EndTabItem();
            }

            imgui::SetCursorHandOnLastItemHovered();

            if ( ImGui::BeginTabItem( MKT_LOC( "lighting_scene" ).c_str() ) ) {
                ImGui::EndTabItem();
            }

            imgui::SetCursorHandOnLastItemHovered();

            ImGui::EndTabBar();
        }

        ImGui::PopStyleVar();
        ImGui::End();
    }

    auto LightingPanel::DrawEnvironment() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mEditorState->mActiveScene ) {
            return;
        }

        auto &scene{ *mEditorState->mActiveScene };
        ImGui::BeginDisabled( mEditorState->mRuntimeActive );

        if ( const auto *actor{ scene.GetSkyActor() } ) {
            DrawSky( *scene.FindByID( actor->GetComponent<scene::TagComponent>().GetGuid() ) );

            if ( scene.GetSkySource() == scene::SkyLightSource::eAtmosphere ) {
                DrawAtmosphere();
            }
        }
        else {
            ImGui::TextWrapped( "%s", MKT_LOC( "sky_missing" ).c_str() );

            if ( ImGui::Button( MKT_LOC( "sky_add" ).c_str() ) ) {
                AddSkyLight( *mEditorState );
            }
        }

        ImGui::EndDisabled();
    }

    auto LightingPanel::DrawSky( scene::Actor &actor ) -> void {
        // As the Inspector records its edits: one step from the first touch of a control to its release.
        const auto capture{ [this]() -> eastl::optional<ActorSnapshot> {
            if ( !mEditorState->mActiveScene || !mEditorState->mActiveScene->FindByID( mSkyActor ) ) {
                return eastl::nullopt;
            }

            return CaptureActors( *mEditorState->mActiveScene, eastl::span<const u64>{ &mSkyActor, 1 } );
        } };

        if ( const auto id{ actor.GetComponent<scene::TagComponent>().GetGuid() }; id != mSkyActor ) {
            mSkyActor = id;
            mUndoGesture.Reset();
        }

        mUndoGesture.Begin( mEditorState->mUndo, capture );
        ImGui::SeparatorText( actor.GetComponent<scene::TagComponent>().GetTag().c_str() );
        DrawSkyLight( *mEditorState, actor.GetComponent<scene::SkyLightComponent>() );

        mUndoGesture.End( mEditorState->mUndo, capture, [this]( ActorSnapshot before, ActorSnapshot after ) {
            mEditorState->mUndo.Push( *mEditorState, MKT_LOC( "sky_source" ), eastl::make_unique<ActorSnapshotCommand>( eastl::move( before ), eastl::move( after ) ) );
        } );
    }

    auto LightingPanel::DrawAtmosphere() -> void {
        auto& scene{ *mEditorState->mActiveScene };
        auto settings{ scene.GetAtmosphereSettings() };
        bool changed{};
        ImGui::SeparatorText( MKT_LOC( "lighting_atmosphere" ).c_str() );
        ImGui::TextWrapped( MKT_LOC( "lighting_physical_sky_atmospheric_haze_and_sky_reflections_set_the_camera" ).c_str() );

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "lighting_reset_earth_atmosphere", "Reset Earth atmosphere" ).c_str() ) ) {
            settings = renderer::AtmosphereSettings{};
            changed = true;
        }

        if ( ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "lighting_sun", "Sun" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            changed |= DrawSwitchProperty( imgui::widget::LocalizedLabel( "lighting_use_scene_directional_light", "Use scene directional light" ), settings.mUseDirectionalLight );

            if ( settings.mUseDirectionalLight ) {
                changed |= DrawSunPicker( scene, settings );
            }

            changed |= ImGui::SliderFloat( PropertyLabel( imgui::widget::LocalizedLabel( "lighting_fallback_elevation", "Fallback elevation" ) ).c_str(), &settings.mSunElevation, -90.0f, 90.0f, MKT_LOC( "lighting_degrees" ).c_str() );
            changed |= ImGui::SliderFloat( PropertyLabel( imgui::widget::LocalizedLabel( "lighting_fallback_azimuth", "Fallback azimuth" ) ).c_str(), &settings.mSunAzimuth, -180.0f, 180.0f, MKT_LOC( "lighting_degrees" ).c_str() );
            // In lux ( LightUnits.hh ); a directional light used as the sun brings its own.
            changed |= ImGui::SliderFloat( PropertyLabel( imgui::widget::LocalizedLabel( "lighting_fallback_illuminance", "Fallback illuminance" ) ).c_str(), &settings.mSunIlluminance, 0.0f,
                renderer::kMaxIlluminance, "%.0f lx", ImGuiSliderFlags_Logarithmic );
            imgui::widget::TooltipText( MKT_LOC( "lighting_fallback_illuminance_help" ) );
            changed |= ImGui::SliderFloat( PropertyLabel( imgui::widget::LocalizedLabel( "lighting_sun_angular_radius", "Sun angular radius" ) ).c_str(), &settings.mSunAngularRadius, 0.01f, 2.0f, MKT_LOC( "lighting_degrees" ).c_str() );
        }

        if ( ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "lighting_scattering", "Scattering" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            changed |= ImGui::SliderFloat( PropertyLabel( imgui::widget::LocalizedLabel( "lighting_rayleigh_density", "Rayleigh density" ) ).c_str(), &settings.mRayleighScale, 0.0f, 5.0f, "%.2f" );
            changed |= ImGui::SliderFloat( PropertyLabel( imgui::widget::LocalizedLabel( "lighting_mie_density", "Mie density" ) ).c_str(), &settings.mMieScale, 0.0f, 5.0f, "%.2f" );
            changed |= ImGui::SliderFloat( PropertyLabel( imgui::widget::LocalizedLabel( "lighting_mie_anisotropy", "Mie anisotropy" ) ).c_str(), &settings.mMieAnisotropy, -0.95f, 0.95f, "%.2f" );
            changed |= ImGui::SliderFloat( PropertyLabel( imgui::widget::LocalizedLabel( "lighting_ozone_absorption", "Ozone absorption" ) ).c_str(), &settings.mOzoneScale, 0.0f, 5.0f, "%.2f" );
            changed |= ImGui::SliderFloat( PropertyLabel( imgui::widget::LocalizedLabel( "lighting_ground_albedo", "Ground albedo" ) ).c_str(), &settings.mGroundAlbedo, 0.0f, 0.95f, "%.2f" );
            ImGui::TextWrapped( MKT_LOC( "lighting_rayleigh_controls_molecular_scattering_mie_adds_aerosol_haze_and_the" ).c_str() );
        }

        if ( ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "lighting_aerial_perspective", "Aerial perspective" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            changed |= DrawSwitchProperty( imgui::widget::LocalizedLabel( "lighting_distance_haze", "Distance haze" ), settings.mAerialPerspective );
            ImGui::BeginDisabled( !settings.mAerialPerspective );
            changed |= ImGui::SliderFloat( PropertyLabel( imgui::widget::LocalizedLabel( "lighting_haze_range", "Haze range" ) ).c_str(), &settings.mAerialDistance, 1.0f, 256.0f, "%.1f km" );
            ImGui::EndDisabled();
            ImGui::TextWrapped( MKT_LOC( "lighting_for_small_scenes_reduce_the_range_for_more_depth_precision" ).c_str() );
        }

        if ( ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "lighting_planet_and_scene_scale", "Planet and scene scale" ).c_str() ) ) {
            changed |= ImGui::DragFloat( PropertyLabel( imgui::widget::LocalizedLabel( "lighting_planet_radius", "Planet radius" ) ).c_str(), &settings.mPlanetRadius, 10.0f, 100.0f, 10000.0f, "%.1f km" );
            changed |= ImGui::DragFloat( PropertyLabel( imgui::widget::LocalizedLabel( "lighting_atmosphere_height", "Atmosphere height" ) ).c_str(), &settings.mAtmosphereHeight, 1.0f, 10.0f, 200.0f, "%.1f km" );
            changed |= ImGui::DragFloat( PropertyLabel( imgui::widget::LocalizedLabel( "lighting_world_units_per_kilometer", "World units per kilometer" ) ).c_str(), &settings.mWorldUnitsPerKilometer, 10.0f, 1.0f, 1000000.0f, "%.1f" );
            changed |= ImGui::DragFloat( PropertyLabel( imgui::widget::LocalizedLabel( "lighting_ground_y", "Ground Y" ) ).c_str(), &settings.mGroundHeight, 1.0f, -1000000.0f, 1000000.0f, "%.1f" );
            ImGui::TextWrapped( MKT_LOC( "lighting_1000_units_per_kilometer_means_one_world_unit_is_one" ).c_str() );
        }

        if ( changed ) {
            EditSceneSettings( *mEditorState, MKT_LOC( "undo_atmosphere" ), [&settings]( scene::World &world ) {
                world.SetAtmosphereSettings( settings );
            } );
        }
    }
}// namespace mikoto::editor
