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

#include <EASTL/array.h>
#include <EASTL/span.h>
#include <EASTL/utility.h>

#include <imgui.h>

#include <Application/ChoiceCards.hh>
#include <Application/EditorState.hh>
#include <Application/LightSourceWidgets.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/SceneUndo.hh>
#include <Application/SettingsForm.hh>
#include <Application/SkyProperties.hh>
#include <Application/TextureSlot.hh>

#include <Assets/AssetRegistryService.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Engine/RuntimeConsole.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>

#include <Material/SkyboxMaterial.hh>

#include <Renderer/Core/Light.hh>

#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    using PictureHandle = asset::AssetHandle<asset::Texture>;

    // A face is square, a panorama twice as wide as high.
    static constexpr ImVec2 kFaceSize{ 64.0f, 64.0f };
    static constexpr ImVec2 kPanoramaSize{ 128.0f, 64.0f };

    static auto LoadPicture( const filesystem::Path &path ) -> PictureHandle {
        eastl::string problem{};

        try {
            if ( auto picture{ asset::AssetRegistryService::Get()->LoadNow<asset::Texture>( path, renderer::rhi::TextureDimension::eTexture2D ) }; picture.IsReady() ) {
                return picture;
            }
        } catch ( const std::exception &error ) {
            problem = error.what();
        }

        engine::RuntimeConsole::Get()->Error( string::Format( fmt::runtime( MKT_LOC( "sky_picture_failed" ).c_str() ), path.GetC_Str(), problem ) );
        return {};
    }

    // @returns The one picked just now.
    static auto DrawPicture( const eastl::string_view name, const PictureHandle &current, const ImVec2 &size ) -> PictureHandle {
        const auto resource{ current.GetIfReady() };
        const auto edit{ DrawTextureSlot( {
            .mName = name,
            .mTexture = resource ? resource->GetResource() : renderer::rhi::TextureHandle{},
            .mPath = current.GetRef().GetPath(),
            .mSize = size,
            .mPatterns = "hdr,exr,png,jpg,jpeg,tga,ktx2",
            .mCanBeRemoved = false,
        } ) };
        return edit.mPicked.IsEmpty() ? PictureHandle{} : LoadPicture( edit.mPicked );
    }

    static auto DrawPictures( material::SkyboxMaterial &sky ) -> bool {
        using material::SkyboxFace;
        using material::SkyboxType;

        bool changed{};
        auto kind{ static_cast<i32>( sky.GetType() ) };

        if ( DrawComboProperty( MKT_LOC( "sky_picture_kind" ), &kind, MKT_LOC( "sky_picture_kinds" ).c_str() ) ) {
            sky.SetType( static_cast<SkyboxType>( kind ) );
            changed = true;
        }

        if ( sky.IsType( SkyboxType::eEquirectangular ) ) {
            if ( const auto picture{ DrawPicture( MKT_LOC( "sky_picture" ), sky.GetEquirectangularAsset(), kPanoramaSize ) } ) {
                sky.SetEquirectangular( picture );
                changed = true;
            }
        }
        else {
            static constexpr eastl::pair<SkyboxFace, cstr> kFaces[]{
                { SkyboxFace::eFront, "inspector_front_z" },
                { SkyboxFace::eBack, "inspector_back_z" },
                { SkyboxFace::eLeft, "inspector_left_x" },
                { SkyboxFace::eRight, "inspector_right_x" },
                { SkyboxFace::eTop, "inspector_top_y" },
                { SkyboxFace::eBottom, "inspector_bottom_y" },
            };

            for ( const auto &[face, nameKey]: kFaces ) {
                if ( const auto picture{ DrawPicture( MKT_LOC( nameKey ), sky.GetFaceAsset( face ), kFaceSize ) } ) {
                    sky.SetFace( face, picture );
                    changed = true;
                }
            }

            if ( !sky.HasRequiredTextures() ) {
                ImGui::TextWrapped( "%s", MKT_LOC( "sky_faces_missing" ).c_str() );
            }
        }

        return changed;
    }

    static auto FindDirectionalLight( const scene::World &world ) -> u64 {
        if ( const auto sun{ world.FindSunLight() } ) {
            return sun->mGuid;
        }

        for ( const auto [entity, tag, light]: world.GetRegistry().view<const scene::TagComponent, const scene::LightComponent>().each() ) {
            if ( tag.IsActive() && light.GetActiveType() == renderer::LightType::eDirectional ) {
                return tag.GetGuid();
            }
        }

        return 0;
    }

    auto PointSun( scene::Actor &actor, const float3 &toSun ) -> void {
        const float3x3 world{ actor.GetComponent<scene::TransformComponent>().GetWorldTransform() };
        actor.GetComponent<scene::LightComponent>().Get<renderer::DirectionalLight>().SetDirection( glm::normalize( glm::inverse( world ) * -toSun ) );
    }

    // Turns the sun so that shadows fall as in the picture, or makes one.
    static auto AimSun( EditorState &state, const float3 &toSun ) -> void {
        auto &world{ *state.mActiveScene };
        const auto label{ MKT_LOC( "undo_aim_sun" ) };

        if ( const auto id{ FindDirectionalLight( world ) } ) {
            const ScopedActorEdit edit{ state, label, eastl::span<const u64>{ &id, 1 } };
            PointSun( *world.FindByID( id ), toSun );
            return;
        }

        auto *sun{ world.CreateActor( scene::ActorCreateInfo{ .mName = "Sun" } ) };
        sun->AddComponent<scene::LightComponent>( renderer::LightType::eDirectional ).Get<renderer::DirectionalLight>().SetIsShadowCaster( true );
        PointSun( *sun, toSun );

        const u64 id{ sun->GetComponent<scene::TagComponent>().GetGuid() };
        RecordCreatedActors( state, label, eastl::span<const u64>{ &id, 1 } );
    }

    static auto DrawPictureSky( EditorState &state, scene::SkyLightComponent &sky ) -> void {
        auto material{ sky.GetPicture().As<material::SkyboxMaterial>() };

        if ( !material ) {
            material = asset::AssetRegistryService::Get()->CreateMaterial( material::SkyboxMaterialDescription{} ).As<material::SkyboxMaterial>();
            sky.SetPicture( material );
        }

        // The picture is the material's, not the actor's: undo doesn't see it.
        state.mHasUnsavedChanges |= DrawPictures( *material );

        if ( !material->HasRequiredTextures() ) {
            return;
        }

        state.mHasUnsavedChanges |= DrawSkyIlluminance( *material );

        const auto toSun{ FindSkySun( *material ) };
        ImGui::BeginDisabled( !toSun );
        ( void )PropertyLabel( MKT_LOC( "sky_sun" ) );

        if ( ImGui::Button( MKT_LOC( "sky_aim_sun" ).c_str() ) ) {
            AimSun( state, *toSun );
        }

        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "sky_aim_sun_help" ).c_str() );
    }

    auto DrawSkyBrightness( scene::SkyLightComponent &sky ) -> void {
        static constexpr SettingRange kStrengthRange{
            .mMaximum = 10.0f,
            .mFormat = "%.3f",
        };
        static constexpr SettingRange kDistanceRange{
            .mMinimum = 0.1f,
            .mMaximum = 1000.0f,
            .mFormat = "%.1f m",
            .mFlags = ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic,
        };
        static constexpr SettingCountRange kSampleRange{
            .mMinimum = 1,
            .mMaximum = 64,
        };

        const scene::SkyLightComponent standard{};
        bool isEnabled{ sky.IsEnabled() };
        bool isOccluded{ sky.IsOcclusionEnabled() };
        auto intensity{ sky.GetIntensity() };
        auto distance{ sky.GetOcclusionDistance() };
        auto samples{ sky.GetOcclusionSamplesPerFrame() };

        SettingsForm form{};
        form.BeginPage( "sky_light" );

        if ( form.Switch( "sky_lights_scene", isEnabled, standard.IsEnabled(), "sky_lights_scene_help" ) ) {
            sky.SetEnabled( isEnabled );
        }

        const SettingsForm::Enabled lightsScene{ form, isEnabled };

        if ( form.Slider( "sky_strength", intensity, standard.GetIntensity(), kStrengthRange, "inspector_sky_intensity_help" ) ) {
            sky.SetIntensity( intensity );
        }

        if ( form.Switch( "sky_occlusion", isOccluded, standard.IsOcclusionEnabled(), "sky_occlusion_help" ) ) {
            sky.SetOcclusionEnabled( isOccluded );
        }

        const SettingsForm::Enabled isBlocked{ form, isOccluded };

        if ( form.Slider( "sky_occlusion_distance", distance, standard.GetOcclusionDistance(), kDistanceRange ) ) {
            sky.SetOcclusionDistance( distance );
        }

        if ( form.Count( "sky_occlusion_samples", samples, standard.GetOcclusionSamplesPerFrame(), kSampleRange ) ) {
            sky.SetOcclusionSamplesPerFrame( samples );
        }
    }

    // A sky that is set but not seen is easily taken for a mistake.
    auto DrawSkyCameraHint( EditorState &state ) -> void {
        const auto *camera{ state.mActiveScene->GetMainCamera() };

        if ( !camera || camera->GetComponent<scene::CameraComponent>().GetClearFlags() != scene::CameraClearFlags::eClearColor ) {
            return;
        }

        ImGui::PushStyleColor( ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eWarning ) );
        ImGui::TextWrapped( "%s", MKT_LOC( "sky_hidden" ).c_str() );
        ImGui::PopStyleColor();

        if ( ImGui::Button( MKT_LOC( "sky_show" ).c_str() ) ) {
            const u64 id{ camera->GetComponent<scene::TagComponent>().GetGuid() };
            const ScopedActorEdit edit{ state, MKT_LOC( "sky_show" ), eastl::span<const u64>{ &id, 1 } };
            state.mActiveScene->FindByID( id )->GetComponent<scene::CameraComponent>().SetClearFlags( scene::CameraClearFlags::eSkybox );
        }
    }

    static auto DrawGradient( ImDrawList &draw, const ImVec2 &minimum, const ImVec2 &maximum, const ImU32 top, const ImU32 bottom ) -> void {
        draw.AddRectFilledMultiColor( minimum, maximum, top, top, bottom, bottom );
    }

    // Three cards that look like what they stand for.
    static auto DrawSourceCards( scene::SkyLightComponent &sky ) -> void {
        // In the order of SkyLightSource.
        const eastl::array cards{
            ChoiceCard{
                .mName = MKT_LOC( "lighting_atmosphere" ).c_str(),
                .mPicture = []( ImDrawList &draw, const ImVec2 &minimum, const ImVec2 &maximum ) {
                    DrawGradient( draw, minimum, maximum, IM_COL32( 47, 111, 181, 255 ), IM_COL32( 185, 214, 236, 255 ) );
                },
            },
            ChoiceCard{
                .mName = MKT_LOC( "sky_picture" ).c_str(),
                .mPicture = []( ImDrawList &draw, const ImVec2 &minimum, const ImVec2 &maximum ) {
                    // An evening over a field.
                    const auto horizon{ std::lerp( minimum.y, maximum.y, 0.65f ) };
                    DrawGradient( draw, minimum, { maximum.x, horizon }, IM_COL32( 65, 97, 143, 255 ), IM_COL32( 233, 185, 138, 255 ) );
                    DrawGradient( draw, { minimum.x, horizon }, maximum, IM_COL32( 74, 66, 56, 255 ), IM_COL32( 44, 40, 34, 255 ) );
                },
            },
            ChoiceCard{
                .mName = MKT_LOC( "sky_none" ).c_str(),
                .mHelp = MKT_LOC( "sky_none_help" ).c_str(),
                .mPicture = []( ImDrawList &draw, const ImVec2 &minimum, const ImVec2 &maximum ) {
                    draw.AddRectFilled( minimum, maximum, ImGui::GetColorU32( ImGuiCol_FrameBg ) );
                },
            },
        };

        auto source{ static_cast<usize>( sky.GetSource() ) };

        if ( DrawChoiceCards( "Sources", cards, {}, source ) ) {
            sky.SetSource( static_cast<scene::SkyLightSource>( source ) );
        }
    }

    auto DrawSkySource( EditorState &state, scene::SkyLightComponent &sky ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !state.mActiveScene ) {
            return;
        }

        if ( const auto *used{ state.mActiveScene->GetSkyActor() }; used && &used->GetComponent<scene::SkyLightComponent>() != &sky ) {
            ImGui::TextWrapped( "%s", string::Format( fmt::runtime( MKT_LOC( "sky_other_used" ).c_str() ),
                used->GetComponent<scene::TagComponent>().GetTag() ).c_str() );
        }

        DrawSourceCards( sky );

        if ( sky.GetSource() == scene::SkyLightSource::ePicture ) {
            DrawPictureSky( state, sky );
        }
        else if ( sky.GetSource() == scene::SkyLightSource::eNone ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "sky_none_help" ).c_str() );
        }
    }

    auto DrawSkyLight( EditorState &state, scene::SkyLightComponent &sky ) -> void {
        DrawSkySource( state, sky );

        if ( state.mActiveScene && sky.GetSource() != scene::SkyLightSource::eNone ) {
            DrawSkyBrightness( sky );
            DrawSkyCameraHint( state );
        }
    }

    auto AddSkyLight( EditorState &state ) -> void {
        if ( !state.mActiveScene ) {
            return;
        }

        auto *actor{ state.mActiveScene->CreateActor( scene::ActorCreateInfo{ .mName = "Sky" } ) };
        actor->AddComponent<scene::SkyLightComponent>();

        const u64 id{ actor->GetComponent<scene::TagComponent>().GetGuid() };
        RecordCreatedActors( state, MKT_LOC( "sky_add" ), eastl::span<const u64>{ &id, 1 } );
    }

    auto SetSkyPicture( EditorState &state, const material::MaterialHandle &picture ) -> void {
        if ( !state.mActiveScene ) {
            return;
        }

        const auto label{ MKT_LOC( "undo_set_environment" ) };
        const ScopedUndoTransaction transaction{ state.mUndo, state, label };

        if ( !state.mActiveScene->GetSkyActor() ) {
            AddSkyLight( state );
        }

        const u64 id{ state.mActiveScene->GetSkyActor()->GetComponent<scene::TagComponent>().GetGuid() };
        const ScopedActorEdit edit{ state, label, eastl::span<const u64>{ &id, 1 } };
        auto &sky{ state.mActiveScene->FindByID( id )->GetComponent<scene::SkyLightComponent>() };
        sky.SetSource( scene::SkyLightSource::ePicture );
        sky.SetPicture( picture );
    }

}// namespace mikoto::editor
