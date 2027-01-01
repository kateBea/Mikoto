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

#include <cmath>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/sort.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/TimeService.hh>
#include <Core/Types.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Panels/LightingPanel.hh>

#include <Graphics/Core/Light.hh>
#include <Graphics/Modules/Atmosphere/AtmosphereParameters.hh>

#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

#include <Application/EditorState.hh>
#include <Application/SceneUndo.hh>
#include <Application/SettingsForm.hh>
#include <Application/SkyProperties.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using graphics::AtmosphereSettings;
    using graphics::LightType;

    // The picture of the sky, in font sizes and degrees.
    static constexpr f32 kSkyHeight{ 11.0f };
    static constexpr f32 kSunSize{ 0.6f };
    static constexpr f32 kGlowSize{ 4.0f };
    static constexpr u32 kGlowSteps{ 14 };
    static constexpr f32 kGlowStrength{ 0.05f };
    static constexpr f32 kLowestShown{ -20.0f };
    static constexpr f32 kHighestShown{ 90.0f };

    // The list of lights.
    static constexpr f64 kRefreshSeconds{ 0.5 };
    static constexpr f32 kUnlitAlpha{ 0.5f };

    /** What the sky's picture looks like at a height of the sun. */
    struct SkyTone {
        f32 mElevation{};
        ImU32 mTop{};
        ImU32 mHorizon{};
        ImU32 mGround{};
    };

    static constexpr eastl::array<SkyTone, 5> kSkyTones{
        SkyTone{ -12.0f, IM_COL32( 10, 15, 29, 255 ), IM_COL32( 24, 33, 58, 255 ), IM_COL32( 15, 16, 18, 255 ) },
        SkyTone{ 0.0f, IM_COL32( 51, 69, 111, 255 ), IM_COL32( 224, 138, 86, 255 ), IM_COL32( 43, 39, 36, 255 ) },
        SkyTone{ 14.0f, IM_COL32( 63, 111, 174, 255 ), IM_COL32( 239, 199, 154, 255 ), IM_COL32( 93, 84, 68, 255 ) },
        SkyTone{ 45.0f, IM_COL32( 44, 106, 178, 255 ), IM_COL32( 180, 211, 234, 255 ), IM_COL32( 122, 114, 96, 255 ) },
        SkyTone{ 90.0f, IM_COL32( 38, 97, 171, 255 ), IM_COL32( 169, 205, 233, 255 ), IM_COL32( 133, 124, 105, 255 ) },
    };

    static auto MixColors( const ImU32 from, const ImU32 to, const f32 share ) -> ImU32 {
        const auto first{ ImGui::ColorConvertU32ToFloat4( from ) };
        const auto second{ ImGui::ColorConvertU32ToFloat4( to ) };
        return ImGui::ColorConvertFloat4ToU32( {
            std::lerp( first.x, second.x, share ),
            std::lerp( first.y, second.y, share ),
            std::lerp( first.z, second.z, share ),
            1.0f,
        } );
    }

    static auto GetSkyTone( const f32 elevation ) -> SkyTone {
        if ( elevation <= kSkyTones.front().mElevation ) {
            return kSkyTones.front();
        }

        for ( usize index{ 1 }; index < kSkyTones.size(); ++index ) {
            const auto &to{ kSkyTones[index] };

            if ( elevation <= to.mElevation ) {
                const auto &from{ kSkyTones[index - 1] };
                const auto share{ ( elevation - from.mElevation ) / ( to.mElevation - from.mElevation ) };
                return {
                    .mElevation = elevation,
                    .mTop = MixColors( from.mTop, to.mTop, share ),
                    .mHorizon = MixColors( from.mHorizon, to.mHorizon, share ),
                    .mGround = MixColors( from.mGround, to.mGround, share ),
                };
            }
        }

        return kSkyTones.back();
    }

    LightingPanel::LightingPanel( const LightingPanelCreateInfo &info )
        : Panel{ "Lighting", "Panel", info.mGroup, info.mIsToggleable },
          mEditorState{ info.mState } {
        MKT_BEGIN_PROFILER();
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_LIGHTBULB, mPanelName );
    }

    auto LightingPanel::OnRender( const float ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mPanelIsVisible ) {
            return;
        }

        ImGui::SetNextWindowSize( { 460.0f, 900.0f }, ImGuiCond_FirstUseEver );

        if ( imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoCollapse ) ) {
            const eastl::array pages{ MKT_LOC( "lighting_sky" ).c_str(), MKT_LOC( "lighting_lights" ).c_str() };
            ( void )imgui::widget::TabStrip( "Pages", pages, mPage );

            if ( mEditorState->mActiveScene ) {
                ImGui::BeginDisabled( mEditorState->mRuntimeActive );

                if ( mPage == 0 ) {
                    DrawSkyPage();
                }
                else {
                    DrawLightsPage();
                }

                ImGui::EndDisabled();
            }
        }

        ImGui::End();
    }

    // =================================================
    // The sky

    auto LightingPanel::DrawSkyPage() -> void {
        auto &scene{ *mEditorState->mActiveScene };

        if ( const auto *actor{ scene.GetSkyActor() } ) {
            DrawSky( *scene.FindByID( actor->GetComponent<scene::TagComponent>().GetGuid() ) );
            return;
        }

        ImGui::TextWrapped( "%s", MKT_LOC( "sky_missing" ).c_str() );
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() };

        if ( ImGui::Button( MKT_LOC( "sky_add" ).c_str() ) ) {
            AddSkyLight( *mEditorState );
        }
    }

    auto LightingPanel::DrawSky( scene::Actor &actor ) -> void {
        // As the Inspector records its edits: one step from the first touch of a control to its release. The picture turns the sun.
        const auto capture{ [this]() -> eastl::optional<ActorSnapshot> {
            if ( !mEditorState->mActiveScene || !mEditorState->mActiveScene->FindByID( mSkyActors.front() ) ) {
                return eastl::nullopt;
            }

            return CaptureActors( *mEditorState->mActiveScene, mSkyActors );
        } };

        auto &sky{ actor.GetComponent<scene::SkyLightComponent>() };
        const auto &world{ *mEditorState->mActiveScene };
        const eastl::array actors{
            u64{ actor.GetComponent<scene::TagComponent>().GetGuid() },
            u64{ graphics::FindAtmosphereSun( world, world.GetAtmosphereSettings() ).mLight.value_or( 0 ) },
        };

        if ( actors != mSkyActors ) {
            mSkyActors = actors;
            mUndoGesture.Reset();
        }

        mUndoGesture.Begin( mEditorState->mUndo, capture );
        DrawSkySource( *mEditorState, sky );

        const bool hasAir{ sky.GetSource() == scene::SkyLightSource::eAtmosphere };

        if ( hasAir ) {
            DrawSunPicture();
        }

        DrawSkyCameraHint( *mEditorState );

        if ( hasAir ) {
            DrawSun();
        }

        if ( sky.GetSource() != scene::SkyLightSource::eNone && imgui::widget::Section( "sky_light", true ) ) {
            DrawSkyBrightness( sky );
        }

        if ( hasAir ) {
            DrawAir();
        }

        mUndoGesture.End( mEditorState->mUndo, capture, [this]( ActorSnapshot before, ActorSnapshot after ) {
            mEditorState->mUndo.Push( *mEditorState, MKT_LOC( "sky_source" ), eastl::make_unique<ActorSnapshotCommand>( eastl::move( before ), eastl::move( after ) ) );
        } );
    }

    // All around, from one edge to the other, with the sun where it stands.
    auto LightingPanel::DrawSunPicture() -> void {
        auto &scene{ *mEditorState->mActiveScene };
        const auto sun{ graphics::FindAtmosphereSun( scene, scene.GetAtmosphereSettings() ) };
        auto elevation{ glm::degrees( std::asin( glm::clamp( sun.mDirection.y, -1.0f, 1.0f ) ) ) };
        auto turn{ glm::degrees( std::atan2( sun.mDirection.x, -sun.mDirection.z ) ) };

        const auto fontSize{ ImGui::GetFontSize() };
        const auto minimum{ ImGui::GetCursorScreenPos() };
        const ImVec2 size{ glm::max( ImGui::GetContentRegionAvail().x, 1.0f ), fontSize * kSkyHeight };
        const ImVec2 maximum{ minimum.x + size.x, minimum.y + size.y };
        const auto getY{ [&]( const f32 angle ) { return std::lerp( maximum.y, minimum.y, ( angle - kLowestShown ) / ( kHighestShown - kLowestShown ) ); } };
        ImGui::InvisibleButton( "SunPicture", size );
        imgui::SetCursorHandOnLastItemHovered();

        if ( ImGui::IsItemActive() ) {
            const auto mouse{ ImGui::GetIO().MousePos };
            turn = glm::clamp( ( mouse.x - minimum.x ) / size.x, 0.0f, 1.0f ) * 360.0f - 180.0f;
            elevation = glm::clamp( std::lerp( kHighestShown, kLowestShown, ( mouse.y - minimum.y ) / size.y ), kLowestShown, kHighestShown );
            const auto cosine{ std::cos( glm::radians( elevation ) ) };
            const float3 toSun{ std::sin( glm::radians( turn ) ) * cosine, std::sin( glm::radians( elevation ) ), -std::cos( glm::radians( turn ) ) * cosine };

            // The scene's own sun turns; without one, the angles of the atmosphere do.
            if ( auto *actor{ sun.mLight ? scene.FindByID( *sun.mLight ) : nullptr } ) {
                PointSun( *actor, toSun );
            }
            else {
                auto settings{ scene.GetAtmosphereSettings() };
                settings.mSunElevation = elevation;
                settings.mSunAzimuth = glm::degrees( std::atan2( toSun.z, toSun.x ) );
                ApplyAtmosphere( settings );
            }
        }

        const auto tone{ GetSkyTone( elevation ) };
        const auto horizon{ getY( 0.0f ) };
        const ImVec2 center{ minimum.x + ( turn + 180.0f ) / 360.0f * size.x, getY( glm::max( elevation, kLowestShown ) ) };
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->PushClipRect( minimum, maximum, true );
        draw->AddRectFilledMultiColor( minimum, { maximum.x, horizon }, tone.mTop, tone.mTop, tone.mHorizon, tone.mHorizon );

        // Many faint disks make a soft glow.
        for ( u32 step{}; step < kGlowSteps; ++step ) {
            const auto radius{ fontSize * std::lerp( kGlowSize, kSunSize, as<f32>( step ) / as<f32>( kGlowSteps ) ) };
            draw->AddCircleFilled( center, radius, ImGui::ColorConvertFloat4ToU32( { 1.0f, 0.93f, 0.8f, kGlowStrength } ) );
        }

        draw->AddCircleFilled( center, fontSize * kSunSize, IM_COL32( 255, 250, 240, 255 ) );
        draw->AddRectFilled( { minimum.x, horizon }, maximum, tone.mGround );

        // Where one looks: along the world's axes.
        struct Heading {
            f32 mTurn{};
            cstr mName{};
        };

        static constexpr Heading kHeadings[]{
            { -90.0f, "-X" },
            { 0.0f, "-Z" },
            { 90.0f, "+X" },
        };

        for ( const auto &heading: kHeadings ) {
            const auto textSize{ ImGui::CalcTextSize( heading.mName ) };
            draw->AddText( { minimum.x + ( heading.mTurn + 180.0f ) / 360.0f * size.x - textSize.x * 0.5f, ( horizon + maximum.y - textSize.y ) * 0.5f }, IM_COL32( 255, 255, 255, 210 ), heading.mName );
        }

        draw->PopClipRect();
        ImGui::TextDisabled( "%s", string::Format( fmt::runtime( MKT_LOC( "lighting_sun_place" ).c_str() ), std::lround( elevation ), std::lround( turn ) ).c_str() );
    }

    auto LightingPanel::DrawSun() -> void {
        if ( !imgui::widget::Section( "lighting_sun", true ) ) {
            return;
        }

        static constexpr SettingRange kElevationRange{
            .mMinimum = -90.0f,
            .mMaximum = 90.0f,
            .mFormat = "%.1f°",
        };
        static constexpr SettingRange kAzimuthRange{
            .mMinimum = -180.0f,
            .mMaximum = 180.0f,
            .mFormat = "%.1f°",
        };
        static constexpr SettingRange kIlluminanceRange{
            .mMaximum = graphics::kMaxIlluminance,
            .mFormat = "%.0f lx",
            .mFlags = ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic,
        };
        static constexpr SettingRange kSizeRange{
            .mMinimum = 0.01f,
            .mMaximum = 2.0f,
            .mFormat = "%.3f°",
        };

        const auto &scene{ *mEditorState->mActiveScene };
        const AtmosphereSettings standard{};
        auto settings{ scene.GetAtmosphereSettings() };
        SettingsForm form{};
        form.BeginPage( "lighting_sun" );
        DrawSunChoice( form, settings );

        // Used without a light, also when the scene has none.
        if ( !settings.mUseDirectionalLight || !scene.FindSunLight() ) {
            ( void )form.Slider( "lighting_fallback_elevation", settings.mSunElevation, standard.mSunElevation, kElevationRange );
            ( void )form.Slider( "lighting_fallback_azimuth", settings.mSunAzimuth, standard.mSunAzimuth, kAzimuthRange );
            ( void )form.Slider( "lighting_fallback_illuminance", settings.mSunIlluminance, standard.mSunIlluminance, kIlluminanceRange, "lighting_fallback_illuminance_help" );
        }

        ( void )form.Slider( "lighting_sun_angular_radius", settings.mSunAngularRadius, standard.mSunAngularRadius, kSizeRange, "lighting_sun_size_help" );

        if ( form.HasChanged() ) {
            ApplyAtmosphere( settings );
        }
    }

    // The scene's directional lights, the brightest of them, or none. The light's "Use as sun" box sets the same value.
    auto LightingPanel::DrawSunChoice( SettingsForm &form, AtmosphereSettings &settings ) -> void {
        struct Choice {
            u32 mGuid{};
            eastl::string mName{};
        };

        const auto &scene{ *mEditorState->mActiveScene };
        eastl::vector<Choice> lights{};

        for ( const auto [entity, tag, light]: scene.GetRegistry().view<const scene::TagComponent, const scene::LightComponent>().each() ) {
            if ( light.GetActiveType() == LightType::eDirectional ) {
                lights.push_back( { .mGuid = tag.GetGuid(), .mName = tag.GetTag() } );
            }
        }

        eastl::sort( lights.begin(), lights.end(), []( const Choice &left, const Choice &right ) { return left.mName < right.mName; } );

        const auto current{ scene.FindSunLight() };
        const auto getName{ [&lights]( const u32 guid ) -> eastl::string {
            const auto found{ eastl::find_if( lights.begin(), lights.end(), [guid]( const Choice &choice ) { return choice.mGuid == guid; } ) };
            return found != lights.end() ? found->mName : eastl::string{};
        } };

        const auto &automatic{ MKT_LOC( "lighting_sun_automatic" ) };
        const auto &none{ MKT_LOC( "lighting_sun_none" ) };
        eastl::string shown{ !settings.mUseDirectionalLight ? none : settings.mSunActor != 0 ? getName( settings.mSunActor ) : automatic };

        // Automatic also says which light it found.
        if ( settings.mUseDirectionalLight && settings.mSunActor == 0 && current ) {
            shown += " · ";
            shown += getName( current->mGuid );
        }

        const auto pick{ [&settings]( const bool usesLight, const u32 guid ) {
            settings.mUseDirectionalLight = usesLight;
            settings.mSunActor = guid;
        } };

        ( void )form.Row( "lighting_sun_light", settings.mUseDirectionalLight && settings.mSunActor == 0, nullptr, [&] {
            if ( !imgui::widget::BeginDropdown( "##Value", shown.c_str() ) ) {
                return false;
            }

            bool isPicked{};

            if ( ImGui::Selectable( automatic.c_str(), settings.mUseDirectionalLight && settings.mSunActor == 0 ) ) {
                pick( true, 0 );
                isPicked = true;
            }

            for ( const auto &light: lights ) {
                ImGui::PushID( as<int>( light.mGuid ) );

                if ( ImGui::Selectable( light.mName.c_str(), settings.mUseDirectionalLight && settings.mSunActor == light.mGuid ) ) {
                    pick( true, light.mGuid );
                    isPicked = true;
                }

                ImGui::PopID();
            }

            ImGui::Separator();

            if ( ImGui::Selectable( none.c_str(), !settings.mUseDirectionalLight ) ) {
                pick( false, 0 );
                isPicked = true;
            }

            ImGui::EndCombo();
            return isPicked;
        }, [&] { pick( true, 0 ); } );

        // A chosen light that is inactive or deleted falls back to Automatic.
        if ( settings.mUseDirectionalLight && settings.mSunActor != 0 && ( !current || current->mGuid != settings.mSunActor ) ) {
            form.Warning( MKT_LOC( "lighting_sun_missing" ) );
        }
    }

    auto LightingPanel::DrawAir() -> void {
        static constexpr SettingRange kScaleRange{ .mMaximum = 5.0f };
        static constexpr SettingRange kAnisotropyRange{
            .mMinimum = -0.95f,
            .mMaximum = 0.95f,
        };
        static constexpr SettingRange kAlbedoRange{ .mMaximum = 0.95f };
        static constexpr SettingRange kHazeRange{
            .mMinimum = 1.0f,
            .mMaximum = 256.0f,
            .mFormat = "%.0f km",
        };
        static constexpr SettingRange kRadiusRange{
            .mMinimum = 100.0f,
            .mMaximum = 10000.0f,
            .mFormat = "%.0f km",
        };
        static constexpr SettingRange kHeightRange{
            .mMinimum = 10.0f,
            .mMaximum = 200.0f,
            .mFormat = "%.0f km",
        };
        static constexpr f32 kFarthestGround{ 1000000.0f };

        const AtmosphereSettings standard{};
        auto settings{ mEditorState->mActiveScene->GetAtmosphereSettings() };
        bool hasChanged{};

        if ( imgui::widget::Section( "lighting_scattering", true ) ) {
            static constexpr cstr kHelp{ "lighting_rayleigh_controls_molecular_scattering_mie_adds_aerosol_haze_and_the" };
            SettingsForm form{};
            form.BeginPage( "lighting_scattering" );
            ( void )form.Slider( "lighting_rayleigh_density", settings.mRayleighScale, standard.mRayleighScale, kScaleRange, kHelp );
            ( void )form.Slider( "lighting_mie_density", settings.mMieScale, standard.mMieScale, kScaleRange, kHelp );
            ( void )form.Slider( "lighting_mie_anisotropy", settings.mMieAnisotropy, standard.mMieAnisotropy, kAnisotropyRange, kHelp );
            ( void )form.Slider( "lighting_ozone_absorption", settings.mOzoneScale, standard.mOzoneScale, kScaleRange, kHelp );
            ( void )form.Slider( "lighting_ground_albedo", settings.mGroundAlbedo, standard.mGroundAlbedo, kAlbedoRange, "lighting_ground_albedo_help" );
            hasChanged |= form.HasChanged();
        }

        if ( imgui::widget::Section( "lighting_aerial_perspective", true ) ) {
            SettingsForm form{};
            form.BeginPage( "lighting_aerial_perspective" );
            ( void )form.Switch( "lighting_distance_haze", settings.mAerialPerspective, standard.mAerialPerspective );
            const SettingsForm::Enabled isOn{ form, settings.mAerialPerspective };
            ( void )form.Slider( "lighting_haze_range", settings.mAerialDistance, standard.mAerialDistance, kHazeRange, "lighting_for_small_scenes_reduce_the_range_for_more_depth_precision" );
            hasChanged |= form.HasChanged();
        }

        if ( imgui::widget::Section( "lighting_planet_and_scene_scale", false ) ) {
            static constexpr cstr kHelp{ "lighting_1000_units_per_kilometer_means_one_world_unit_is_one" };
            const auto drag{ []( f32 &value, const f32 speed, const f32 lowest, const f32 highest ) {
                return ImGui::DragFloat( "##Value", &value, speed, lowest, highest, "%.1f", ImGuiSliderFlags_AlwaysClamp );
            } };

            SettingsForm form{};
            form.BeginPage( "lighting_planet_and_scene_scale" );
            ( void )form.Slider( "lighting_planet_radius", settings.mPlanetRadius, standard.mPlanetRadius, kRadiusRange );
            ( void )form.Slider( "lighting_atmosphere_height", settings.mAtmosphereHeight, standard.mAtmosphereHeight, kHeightRange );
            ( void )form.Row( "lighting_world_units_per_kilometer", settings.mWorldUnitsPerKilometer == standard.mWorldUnitsPerKilometer, kHelp,
                [&] { return drag( settings.mWorldUnitsPerKilometer, 10.0f, 1.0f, kFarthestGround ); }, [&] { settings.mWorldUnitsPerKilometer = standard.mWorldUnitsPerKilometer; } );
            ( void )form.Row( "lighting_ground_y", settings.mGroundHeight == standard.mGroundHeight, kHelp,
                [&] { return drag( settings.mGroundHeight, 1.0f, -kFarthestGround, kFarthestGround ); }, [&] { settings.mGroundHeight = standard.mGroundHeight; } );
            hasChanged |= form.HasChanged();
        }

        ImGui::Spacing();
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() };

        if ( ImGui::Button( MKT_LOC( "lighting_reset_earth_atmosphere" ).c_str(), { -1.0f, 0.0f } ) ) {
            settings = standard;
            hasChanged = true;
        }

        if ( hasChanged ) {
            ApplyAtmosphere( settings );
        }
    }

    auto LightingPanel::ApplyAtmosphere( const AtmosphereSettings &settings ) -> void {
        EditSceneSettings( *mEditorState, MKT_LOC( "undo_atmosphere" ), [&settings]( scene::World &world ) {
            world.SetAtmosphereSettings( settings );
        } );
    }

    // =================================================
    // The lights

    auto LightingPanel::GetLightGroup( const LightType type ) -> LightGroup {
        return type == LightType::eDirectional ? LightGroup::eSuns : type == LightType::eAreaLight ? LightGroup::eAreas : LightGroup::eLamps;
    }

    auto LightingPanel::RefreshLights() -> void {
        const auto &registry{ mEditorState->mActiveScene->GetRegistry() };
        const auto view{ registry.view<const scene::TagComponent, const scene::LightComponent>() };
        mLightCount = 0;
        mLitCount = 0;

        for ( auto &lights: mLights ) {
            lights.clear();
        }

        for ( const auto [entity, tag, light]: view.each() ) {
            ++mLightCount;
            mLitCount += tag.IsActive() ? 1 : 0;

            if ( mSearch.PassFilter( tag.GetTag().c_str() ) ) {
                mLights[static_cast<usize>( GetLightGroup( light.GetActiveType() ) )].push_back( { .mActor = tag.GetGuid(), .mName = tag.GetTag() } );
            }
        }

        for ( auto &lights: mLights ) {
            eastl::sort( lights.begin(), lights.end(), []( const LightRow &left, const LightRow &right ) {
                return left.mName != right.mName ? left.mName < right.mName : left.mActor < right.mActor;
            } );
        }
    }

    auto LightingPanel::DrawLightsPage() -> void {
        // In the order of LightGroup.
        static constexpr eastl::array<cstr, kLightGroupCount> kNames{ "lighting_group_suns", "lighting_group_lamps", "lighting_group_areas" };

        if ( const auto now{ TimeService::Get()->GetTime() }; now - mRefreshTime >= kRefreshSeconds || now < mRefreshTime ) {
            RefreshLights();
            mRefreshTime = now;
        }

        const auto sun{ mEditorState->mActiveScene->FindSunLight() };
        mSun = sun ? sun->mGuid : 0;

        const auto capture{ [this]() -> eastl::optional<ActorSnapshot> {
            if ( !mEditorState->mActiveScene || !mEditorState->mActiveScene->FindByID( mTouchedLight ) ) {
                return eastl::nullopt;
            }

            return CaptureActors( *mEditorState->mActiveScene, eastl::span<const u64>{ &mTouchedLight, 1 } );
        } };

        mLightGesture.Begin( mEditorState->mUndo, capture );
        DrawLightHeader();

        if ( mLightCount == 0 ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "lighting_no_lights" ).c_str() );
        }

        for ( usize group{}; group < mLights.size(); ++group ) {
            if ( !mLights[group].empty() ) {
                ImGui::Spacing();
                ImGui::TextDisabled( "%s", MKT_LOC( kNames[group] ).c_str() );
                DrawLightGroup( mLights[group] );
            }
        }

        mLightGesture.End( mEditorState->mUndo, capture, [this]( ActorSnapshot before, ActorSnapshot after ) {
            mEditorState->mUndo.Push( *mEditorState, MKT_LOC( "undo_edit_light" ), eastl::make_unique<ActorSnapshotCommand>( eastl::move( before ), eastl::move( after ) ) );
        } );
    }

    auto LightingPanel::DrawLightHeader() -> void {
        struct NewLight {
            LightType mType{};
            cstr mNameKey{};
            cstr mActorNameKey{};
        };

        static constexpr NewLight kNewLights[]{
            { LightType::eDirectional, "lighting_add_sun", "hierarchy_directional_light" },
            { LightType::ePoint, "lighting_add_point", "hierarchy_point_light" },
            { LightType::eSpot, "lighting_add_spot", "hierarchy_spot_light" },
            { LightType::eAreaLight, "lighting_add_area", "hierarchy_area_light" },
        };

        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() };

        if ( imgui::widget::SearchFilter( "##Search", mSearch, MKT_LOC( "lighting_search" ), -1.0f ) ) {
            RefreshLights();
        }

        for ( const auto &light: kNewLights ) {
            const auto label{ string::Format( "{} {}##{}", ICON_MD_ADD, MKT_LOC( light.mNameKey ), light.mNameKey ) };

            if ( ImGui::Button( label.c_str() ) ) {
                ( void )PushActor( *mEditorState, scene::ActorCreateInfo{
                    .mName = MKT_LOC( light.mActorNameKey ),
                    .mEntityType = scene::ActorType::eLight,
                    .mLightType = light.mType,
                } );
            }

            ImGui::SameLine();
        }

        // At the right end, or in a line of its own when there is no room.
        const auto count{ string::Format( fmt::runtime( MKT_LOC( "lighting_lit" ).c_str() ), mLitCount, mLightCount ) };

        if ( const auto space{ ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize( count.c_str() ).x }; space > 0.0f ) {
            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + space );
        }
        else {
            ImGui::NewLine();
        }

        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled( "%s", count.c_str() );
    }

    auto LightingPanel::DrawLightGroup( const eastl::vector<LightRow> &lights ) -> void {
        if ( !ImGui::BeginTable( "Lights", 5, ImGuiTableFlags_NoSavedSettings ) ) {
            return;
        }

        const auto square{ ImGui::GetFrameHeight() };
        ImGui::TableSetupColumn( "##Color", ImGuiTableColumnFlags_WidthFixed, square );
        ImGui::TableSetupColumn( "##Name", ImGuiTableColumnFlags_WidthStretch, 1.0f );
        ImGui::TableSetupColumn( "##Intensity", ImGuiTableColumnFlags_WidthStretch, 1.0f );
        ImGui::TableSetupColumn( "##Shadow", ImGuiTableColumnFlags_WidthFixed, square );
        ImGui::TableSetupColumn( "##On", ImGuiTableColumnFlags_WidthFixed, imgui::widget::GetToggleSwitchWidth() );
        ImGuiListClipper clipper{};
        clipper.Begin( as<int>( lights.size() ) );

        while ( clipper.Step() ) {
            for ( int index{ clipper.DisplayStart }; index < clipper.DisplayEnd; ++index ) {
                DrawLight( lights[as<usize>( index )] );
            }
        }

        ImGui::EndTable();
    }

    auto LightingPanel::DrawLight( const LightRow &row ) -> void {
        auto &scene{ *mEditorState->mActiveScene };
        auto *actor{ scene.FindByID( row.mActor ) };
        ImGui::TableNextRow();

        // The list is a moment old, so a light can be gone.
        if ( !actor || !actor->HasComponent<scene::LightComponent>() ) {
            return;
        }

        auto &tag{ actor->GetComponent<scene::TagComponent>() };
        auto &component{ actor->GetComponent<scene::LightComponent>() };
        auto *light{ component.GetActiveLight() };

        if ( !light ) {
            return;
        }

        ImGui::PushID( as<int>( row.mActor ) );
        bool isLit{ tag.IsActiveSelf() };
        ImGui::PushStyleVar( ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * ( tag.IsActive() ? 1.0f : kUnlitAlpha ) );

        ImGui::TableNextColumn();
        auto color{ light->GetColor() };

        if ( ImGui::ColorEdit3( "##Color", glm::value_ptr( color ), ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_Float ) ) {
            light->SetColor( color );
        }

        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        const auto &selected{ mEditorState->mSelectedEntityIDs };
        const bool isSelected{ eastl::find( selected.begin(), selected.end(), row.mActor ) != selected.end() };
        const bool isSun{ row.mActor == mSun };
        const auto name{ isSun ? string::Format( "{} {}###Name", ICON_MD_WB_SUNNY, tag.GetTag() ) : string::Format( "{}###Name", tag.GetTag() ) };

        if ( ImGui::Selectable( name.c_str(), isSelected ) ) {
            mEditorState->SelectEntities( { row.mActor }, ImGui::GetIO().KeyCtrl );
        }

        if ( isSun ) {
            imgui::widget::TooltipText( MKT_LOC( "lighting_is_sun" ) );
        }

        ImGui::TableNextColumn();
        DrawIntensity( component.GetActiveType(), *light );

        ImGui::TableNextColumn();

        // Lit like a lamp while there is one, without a frame.
        const bool castsShadow{ light->IsShadowCaster() };
        ImGui::PushStyleColor( ImGuiCol_Button, ImVec4{} );
        ImGui::PushStyleColor( ImGuiCol_Text, castsShadow ? imgui::GetColor( imgui::ThemeColor::eAccent ) : ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );

        if ( imgui::widget::IconButton( "Shadow", ICON_MDI_BOX_SHADOW, { ImGui::GetFrameHeight(), ImGui::GetFrameHeight() } ) ) {
            light->SetIsShadowCaster( !castsShadow );
        }

        ImGui::PopStyleColor( 2 );
        imgui::widget::TooltipText( MKT_LOC( "lighting_casts_shadows" ) );
        ImGui::PopStyleVar();
        ImGui::TableNextColumn();

        if ( imgui::widget::ToggleSwitch( "##On", isLit ) ) {
            tag.SetActive( isLit );
            mRefreshTime = 0.0;
        }

        ImGui::PopID();

        // The light that the next edit belongs to. While one is held, or its colors are open, the mouse may be anywhere.
        const auto top{ ImGui::GetItemRectMin().y };
        const bool isPointed{ ImGui::IsWindowHovered() && ImGui::GetIO().MousePos.y >= top && ImGui::GetIO().MousePos.y < ImGui::GetItemRectMax().y };

        if ( isPointed && !ImGui::IsAnyItemActive() ) {
            mTouchedLight = row.mActor;
        }
    }

    auto LightingPanel::DrawIntensity( const LightType type, graphics::LightObject &light ) -> void {
        const auto highest{ type == LightType::eDirectional ? graphics::kMaxIlluminance :
                            type == LightType::eAreaLight   ? graphics::kMaxLuminance :
                                                              graphics::kMaxLuminousPower };
        auto intensity{ light.GetIntensity() };

        // Moonlight has less than a lux.
        const auto format{ string::Format( "%.{}f {}", intensity < 10.0f ? 2 : 0, graphics::GetIntensityUnit( type ) ) };
        ImGui::SetNextItemWidth( -1.0f );

        if ( ImGui::SliderFloat( "##Intensity", &intensity, 0.0f, highest, format.c_str(), ImGuiSliderFlags_Logarithmic ) ) {
            light.SetIntensity( glm::max( intensity, 0.0f ) );
        }
    }

}// namespace mikoto::editor
