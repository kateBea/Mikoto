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


#include <EASTL/span.h>
#include <EASTL/utility.h>

#include <imgui.h>

#include <Application/EditorState.hh>
#include <Application/LightSourceWidgets.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/SceneUndo.hh>
#include <Application/SkyProperties.hh>
#include <Application/TextureTooltip.hh>

#include <Assets/AssetRegistryService.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Engine/RuntimeConsole.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>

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

    // A picture as a button: a click opens a dialog, and the Content Browser's pictures can be dropped on it. It is enlarged
    // while the mouse rests there. One of another shape than the button shows its middle.
    // @returns The one picked just now.
    static auto DrawPicture( const eastl::string_view name, const PictureHandle &current, const ImVec2 &size ) -> PictureHandle {
        const auto id{ PropertyLabel( name ) };
        const auto resource{ current.GetIfReady() };
        const auto view{ resource ? resource->GetResource() : renderer::rhi::TextureHandle{} };
        const auto texture{ view ? view : asset::AssetRegistryService::Get()->GetDummyTexture() };
        const auto width{ static_cast<f32>( texture->GetWidth() ) };
        const auto height{ static_cast<f32>( texture->GetHeight() ) };
        const auto shown{ glm::min( width / size.x, height / size.y ) };
        const ImVec2 margin{ ( 1.0f - shown * size.x / width ) * 0.5f, ( 1.0f - shown * size.y / height ) * 0.5f };
        bool isClicked{};

        {
            // As PushImageButton draws the other texture slots.
            const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, ImVec2{ 2.0f, 2.0f } };
            const imgui::ImGuiScopedStyleVar border{ ImGuiStyleVar_FrameBorderSize, 0.0f };
            isClicked = ImGui::ImageButton( id.c_str(), imgui::ImGuiService::Get()->GetTextureID( texture ), size,
                margin, ImVec2{ 1.0f - margin.x, 1.0f - margin.y } );
        }

        PictureHandle picked{};

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_IMAGE" ) } ) {
                picked = LoadPicture( filesystem::Path{ static_cast<cstr>( payload->Data ) } );
            }

            ImGui::EndDragDropTarget();
        }

        imgui::SetCursorHandOnLastItemHovered();

        if ( view ) {
            ShowTextureHoverTooltip( view );
        }
        else {
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "sky_picture_help" ).c_str() );
        }

        if ( isClicked ) {
            const auto path{ filesystem::OpenFileDialog( { { MKT_LOC( "material_editor_image" ).c_str(), "hdr,exr,png,jpg,jpeg,tga,ktx2" } } ) };

            if ( !path.IsEmpty() ) {
                picked = LoadPicture( path );
            }
        }

        return picked;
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

    static auto PointSun( scene::Actor &actor, const float3 &toSun ) -> void {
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

    static auto DrawLight( scene::SkyLightComponent &sky ) -> void {
        bool isEnabled{ sky.IsEnabled() };

        if ( DrawSwitchProperty( MKT_LOC( "sky_lights_scene" ), isEnabled ) ) {
            sky.SetEnabled( isEnabled );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "sky_lights_scene_help" ).c_str() );
        ImGui::BeginDisabled( !isEnabled );

        if ( auto intensity{ sky.GetIntensity() }; DrawFloatProperty( MKT_LOC( "sky_strength" ), &intensity, { 0.0f, 10.0f }, "%.3f", true ) ) {
            sky.SetIntensity( intensity );
        }

        imgui::widget::TooltipText( MKT_LOC( "inspector_sky_intensity_help" ) );

        bool isOccluded{ sky.IsOcclusionEnabled() };

        if ( DrawSwitchProperty( MKT_LOC( "sky_occlusion" ), isOccluded ) ) {
            sky.SetOcclusionEnabled( isOccluded );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "sky_occlusion_help" ).c_str() );
        ImGui::BeginDisabled( !isOccluded );

        if ( auto distance{ sky.GetOcclusionDistance() }; DrawFloatProperty( MKT_LOC( "sky_occlusion_distance" ), &distance, { 0.1f, 1000.0f }, "%.1f m", true ) ) {
            sky.SetOcclusionDistance( distance );
        }

        if ( auto samples{ static_cast<i32>( sky.GetOcclusionSamplesPerFrame() ) };
             imgui::widget::CircleInt( PropertyLabel( MKT_LOC( "sky_occlusion_samples" ) ).c_str(), &samples, 1, 64 ) ) {
            sky.SetOcclusionSamplesPerFrame( static_cast<u32>( samples ) );
        }

        ImGui::EndDisabled();
        ImGui::EndDisabled();
    }

    // A sky that is set but not seen is easily taken for a mistake.
    static auto DrawCameraHint( EditorState &state ) -> void {
        const auto *camera{ state.mActiveScene->GetMainCamera() };

        if ( !camera || camera->GetComponent<scene::CameraComponent>().GetClearFlags() != scene::CameraClearFlags::eClearColor ) {
            return;
        }

        ImGui::TextWrapped( "%s", MKT_LOC( "sky_hidden" ).c_str() );

        if ( ImGui::Button( MKT_LOC( "sky_show" ).c_str() ) ) {
            const u64 id{ camera->GetComponent<scene::TagComponent>().GetGuid() };
            const ScopedActorEdit edit{ state, MKT_LOC( "sky_show" ), eastl::span<const u64>{ &id, 1 } };
            state.mActiveScene->FindByID( id )->GetComponent<scene::CameraComponent>().SetClearFlags( scene::CameraClearFlags::eSkybox );
        }
    }

    auto DrawSkyLight( EditorState &state, scene::SkyLightComponent &sky ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !state.mActiveScene ) {
            return;
        }

        if ( const auto *used{ state.mActiveScene->GetSkyActor() }; used && &used->GetComponent<scene::SkyLightComponent>() != &sky ) {
            ImGui::TextWrapped( "%s", string::Format( fmt::runtime( MKT_LOC( "sky_other_used" ).c_str() ),
                used->GetComponent<scene::TagComponent>().GetTag() ).c_str() );
        }

        auto source{ static_cast<i32>( sky.GetSource() ) };

        if ( DrawComboProperty( MKT_LOC( "sky_source" ), &source, MKT_LOC( "sky_sources" ).c_str() ) ) {
            sky.SetSource( static_cast<scene::SkyLightSource>( source ) );
        }

        switch ( sky.GetSource() ) {
            case scene::SkyLightSource::ePicture:
                DrawPictureSky( state, sky );
                break;
            case scene::SkyLightSource::eNone:
                ImGui::TextWrapped( "%s", MKT_LOC( "sky_none_help" ).c_str() );
                return;
            default:
                break;
        }

        DrawLight( sky );
        DrawCameraHint( state );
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
