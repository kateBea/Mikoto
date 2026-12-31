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

#include <imgui.h>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Material/VideoMaterial.hh>

#include <Math/Math.hh>

#include <Scene/Component.hh>
#include <Scene/Components/VideoScreen.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

#include <Application/AudioWidgets.hh>
#include <Application/EditorState.hh>
#include <Application/SceneUndo.hh>
#include <Application/SettingsForm.hh>
#include <Application/VideoInspector.hh>
#include <Application/VideoMaterialProperties.hh>
#include <Application/VideoViews.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using mediaplayer::PlaybackState;

    // The media clock runs from a quarter to four times as fast.
    static constexpr SettingRange kSpeedRange{ .mMinimum = 0.25f, .mMaximum = 4.0f, .mFormat = "%.2fx" };

    // How far the sound of a screen reaches, in meters.
    static constexpr f32 kNearest{ 0.01f };
    static constexpr f32 kFarthest{ 10000.0f };

    // Of the picture, in font sizes.
    static constexpr f32 kTallestPicture{ 16.0f };

    // The sides of the screen model, in meters.
    static constexpr f32 kScreenSize{ 2.0f };

    // =================================================
    // Clip

    MKT_NODISCARD static auto GetScreen( scene::Actor &actor ) -> scene::VideoScreen * {
        return actor.HasComponent<scene::VideoScreen>() ? &actor.GetComponent<scene::VideoScreen>() : nullptr;
    }

    // The file with what it is, and buttons to choose and to view it.
    static auto DrawFile( EditorState &state, scene::VideoComponent &component, const core::Ref<asset::VideoClip> &clip, const bool hasFailed ) -> void {
        const auto &path{ component.GetClip().GetPath() };
        const bool hasClip{ component.GetClip().GetID() != 0 };
        const auto &style{ ImGui::GetStyle() };
        const auto &choose{ MKT_LOC( "sound_choose" ) };
        const auto &view{ MKT_LOC( "video_open_viewer" ) };
        const auto buttonsWidth{ ImGui::CalcTextSize( choose.c_str() ).x + ImGui::CalcTextSize( view.c_str() ).x + style.FramePadding.x * 4.0f + style.ItemSpacing.x };

        const auto nameWidth{ glm::max( ImGui::GetContentRegionAvail().x - buttonsWidth - style.ItemSpacing.x, 1.0f ) };
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() );
        imgui::widget::ReadOnlyField( "##Name", hasClip ? path.GetFilename() : eastl::string_view{}, MKT_LOC( "video_none" ).c_str(), nameWidth );

        if ( hasClip ) {
            imgui::widget::TooltipText( path.GetC_Str() );
        }

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_VIDEO" ) } ) {
                component.SetClip( asset::AssetRef<asset::VideoClip>{ filesystem::Path{ static_cast<const char *>( payload->Data ) } } );
            }

            ImGui::EndDragDropTarget();
        }

        ImGui::SameLine();

        if ( ImGui::Button( choose.c_str() ) ) {
            if ( const auto selected{ filesystem::OpenFileDialog( { { "MP4 video", "mp4" } } ) }; !selected.IsEmpty() ) {
                component.SetClip( asset::AssetRef<asset::VideoClip>{ selected } );
            }
        }

        ImGui::SameLine();
        ImGui::BeginDisabled( !hasClip );

        if ( ImGui::Button( view.c_str() ) ) {
            state.mOpen.mVideo.Request( path );
        }

        ImGui::EndDisabled();
        imgui::widget::TooltipText( MKT_LOC( "content_browser_open_video_viewer" ) );
        ImGui::PopStyleVar();

        if ( !hasFailed ) {
            ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
            ImGui::TextWrapped( "%s", clip ? DescribeVideo( *clip ).c_str() : MKT_LOC( hasClip ? "inspector_video_loading" : "inspector_video_choose_to_preview" ).c_str() );
            ImGui::PopStyleColor();
        }
    }

    // What the screen shows right now.
    static auto DrawPicture( const scene::VideoScreen *screen ) -> void {
        const auto player{ screen ? screen->GetPlayer() : mediaplayer::VideoPlayerHandle{} };

        if ( !player || !player->GetPicture()->HasPicture() ) {
            return;
        }

        const auto picture{ player->GetPicture()->GetTexture() };
        const auto aspect{ as<f32>( picture->GetWidth() ) / as<f32>( glm::max( picture->GetHeight(), 1u ) ) };
        const auto available{ ImGui::GetContentRegionAvail().x };
        const auto height{ glm::min( available / aspect, ImGui::GetFontSize() * kTallestPicture ) };
        ImGui::SetCursorPosX( ImGui::GetCursorPosX() + ( available - height * aspect ) * 0.5f );
        imgui::widget::Image( picture, { height * aspect, height } );
    }

    // =================================================
    // Video

    static auto DrawPlaying( mediaplayer::PlaybackSettings &settings, const mediaplayer::PlaybackSettings &standard ) -> bool {
        SettingsForm form{};
        form.BeginPage( "inspector_playback" );
        ( void )form.Switch( "sound_play_on_start", settings.mPlayOnStart, standard.mPlayOnStart );
        ( void )form.Switch( "inspector_loop", settings.mLooping, standard.mLooping );
        ( void )form.Slider( "inspector_speed", settings.mSpeed, standard.mSpeed, kSpeedRange );
        return form.HasChanged();
    }

    static auto DrawSound( mediaplayer::PlaybackSettings &settings, const mediaplayer::PlaybackSettings &standard, const core::Ref<asset::VideoClip> &clip ) -> bool {
        const auto drawMeters{ []( f32 &value, const f32 lowest, const f32 highest ) {
            return ImGui::DragFloat( "##Value", &value, 0.1f, lowest, highest, "%.2f m", ImGuiSliderFlags_AlwaysClamp );
        } };

        auto &sound{ settings.mAudio };
        SettingsForm form{};
        form.BeginPage( "inspector_video_sound" );
        ( void )form.Switch( "video_viewer_sound", settings.mAudioEnabled, standard.mAudioEnabled );
        const SettingsForm::Enabled hasSound{ form, settings.mAudioEnabled };

        if ( clip && clip->GetInfo().mAudioTracks.size() > 1 ) {
            ( void )form.Row( "inspector_audio_track", settings.mAudioTrack == standard.mAudioTrack, nullptr,
                [&] { return DrawSoundTracks( "##Value", *clip, settings.mAudioTrack ); }, [&] { settings.mAudioTrack = standard.mAudioTrack; } );
        }

        ( void )DrawVolumeRow( form, "inspector_volume", sound.mVolume, "sound_volume_help" );
        ( void )form.Switch( "sound_in_space_on", sound.mSpatialized, standard.mAudio.mSpatialized, "inspector_steam_audio_hrtf_places_this_sound_around_the_listener_off" );

        const SettingsForm::Enabled isSpatial{ form, settings.mAudioEnabled && sound.mSpatialized };
        ( void )form.Switch( "inspector_sound_from_whole_screen", settings.mScreenSizedSound, standard.mScreenSizedSound );
        ( void )form.Row( "sound_full_until", sound.mMinDistance == standard.mAudio.mMinDistance, "inspector_reference_distance_for_full_volume_playback",
            [&] { return drawMeters( sound.mMinDistance, kNearest, sound.mMaxDistance - kNearest ); }, [&] { sound.mMinDistance = glm::min( standard.mAudio.mMinDistance, sound.mMaxDistance ); } );
        ( void )form.Row( "sound_falls_until", sound.mMaxDistance == standard.mAudio.mMaxDistance, "inspector_upper_distance_used_by_attenuation_this_is_not_a_universal",
            [&] { return drawMeters( sound.mMaxDistance, sound.mMinDistance + kNearest, kFarthest ); }, [&] { sound.mMaxDistance = glm::max( standard.mAudio.mMaxDistance, sound.mMinDistance + kNearest ); } );
        return form.HasChanged();
    }

    auto VideoInspector::DrawVideo( EditorState &state, scene::Actor &actor ) -> void {
        MKT_BEGIN_PROFILER();
        auto &component{ actor.GetComponent<scene::VideoComponent>() };
        const auto *screen{ GetScreen( actor ) };
        auto playback{ screen ? screen->GetPlayback() : mediaplayer::VideoPlaybackHandle{} };
        const auto clip{ playback ? playback->GetClip() : core::Ref<asset::VideoClip>{} };
        const auto status{ playback ? playback->GetState() : PlaybackState::eLoading };
        const bool hasFailed{ status == PlaybackState::eFailed };
        const bool isReady{ clip && !hasFailed };

        DrawFile( state, component, clip, hasFailed );
        DrawPicture( screen );

        if ( hasFailed ) {
            ImGui::PushStyleColor( ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eError ) );
            ImGui::TextWrapped( "%s", playback->GetError().c_str() );
            ImGui::PopStyleColor();
        }

        const mediaplayer::PlaybackSettings standard{};
        auto settings{ component.GetPlaybackSettings() };
        bool isEdited{};

        // The timeline, and what plays it below.
        ImGui::BeginDisabled( !isReady );
        auto position{ isReady ? playback->GetTimeSeconds() : 0.0 };

        if ( imgui::widget::MediaTimeline( "##Timeline", position, isReady ? clip->GetInfo().mDurationSeconds : 0.0 ) ) {
            playback->Seek( position );
        }

        const ImVec2 buttonSize{ ImGui::GetFrameHeight() * 1.4f, ImGui::GetFrameHeight() };
        const bool isPlaying{ status == PlaybackState::ePlaying };

        if ( imgui::widget::IconButton( "Play", isPlaying ? ICON_MD_PAUSE : ICON_MD_PLAY_ARROW, buttonSize ) ) {
            isPlaying ? playback->Pause() : playback->Play();
        }

        imgui::widget::TooltipText( MKT_LOC( isPlaying ? "inspector_pause" : "inspector_play" ) );
        ImGui::SameLine( 0.0f, 2.0f );

        if ( imgui::widget::IconButton( "Stop", ICON_MD_STOP, buttonSize ) ) {
            playback->Stop();
        }

        imgui::widget::TooltipText( MKT_LOC( "inspector_stop" ) );
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::Text( "%s", FormatTimecode( position ).c_str() );
        ImGui::SameLine();
        ImGui::TextDisabled( "%s", component.GetClip().GetID() != 0 ? MKT_LOC( GetPlaybackStateKey( status ) ).c_str() : "" );

        if ( imgui::widget::Section( "inspector_playback", true ) ) {
            isEdited |= DrawPlaying( settings, standard );
        }

        if ( imgui::widget::Section( "inspector_video_sound", true ) ) {
            isEdited |= DrawSound( settings, standard, clip );
        }

        if ( isEdited ) {
            component.SetPlaybackSettings( settings );
        }

        DrawMaterial( state, actor, screen ? &screen->GetMaterial() : nullptr, component.GetMaterialAsset(), [&]( const filesystem::Path &path ) { component.SetMaterialAsset( path ); } );
    }

    // =================================================
    // Material

    // A rectangle on the screen whose light is the picture.
    static auto AddScreenLight( EditorState &state, scene::Actor &screen, const material::VideoMaterialDescription &material ) -> void {
        auto *light{ state.mActiveScene->CreateActor( &screen, "Screen light" ) };

        if ( !light ) {
            return;
        }

        auto &component{ light->AddComponent<scene::LightComponent>() };
        component.SetActiveType( renderer::LightType::eAreaLight );

        auto &area{ component.Get<renderer::AreaLight>() };
        const auto aspect{ material.mScreenAspect > 0.0f ? material.mScreenAspect : 1.0f };
        area.SetShape( renderer::AreaLightShape::eRectangle );
        area.SetSize( aspect >= 1.0f ? float2{ kScreenSize, kScreenSize / aspect } : float2{ kScreenSize * aspect, kScreenSize } );
        area.SetIntensity( material.mLuminance );
        area.SetColor( float3{ 1.0f } );
        area.SetMaterialEmissionEnabled( true );
        area.SetEmissionSourceEntityID( screen.GetComponent<scene::TagComponent>().GetGuid() );
        RecordCreatedActor( state, *light );
    }

    // The file as a field to drop another one on, with what can be done with it as icons beside it.
    static auto DrawMaterialFile( EditorState &state, const material::VideoMaterialHandle &resource, const filesystem::Path &asset, const eastl::function<void( const filesystem::Path & )> &setAsset ) -> void {
        using namespace mikoto::material;
        static constexpr f32 kIconCount{ 4.0f };

        const bool hasAsset{ !asset.IsEmpty() };
        const ImVec2 iconSize{ ImGui::GetFrameHeight(), ImGui::GetFrameHeight() };
        const auto iconsWidth{ ( iconSize.x + ImGui::GetStyle().ItemSpacing.x ) * kIconCount };
        imgui::widget::ReadOnlyField( "##File", hasAsset ? asset.GetFilename() : eastl::string_view{}, MKT_LOC( "video_material_default" ).c_str(),
            glm::max( ImGui::GetContentRegionAvail().x - iconsWidth, 1.0f ) );

        if ( hasAsset ) {
            imgui::widget::TooltipText( asset.GetC_Str() );
        }

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_MATERIAL" ) } ) {
                if ( const filesystem::Path path{ static_cast<const char *>( payload->Data ) }; IsVideoMaterialFile( path ) ) {
                    setAsset( path );
                }
            }

            ImGui::EndDragDropTarget();
        }

        const auto saveAs{ [&]( VideoMaterial &created ) {
            if ( const auto file{ SaveVideoMaterialAs( created ) }; !file.IsEmpty() ) {
                setAsset( file );
            }
        } };

        ImGui::SameLine();

        if ( imgui::widget::IconButton( "##New", ICON_MD_ADD, iconSize ) ) {
            ImGui::OpenPopup( "Kinds" );
        }

        imgui::widget::TooltipText( MKT_LOC( "video_material_new" ) );

        if ( ImGui::BeginPopup( "Kinds" ) ) {
            for ( u32 index{}; index < static_cast<u32>( VideoMaterialPreset::eCount ); ++index ) {
                const auto preset{ static_cast<VideoMaterialPreset>( index ) };
                const eastl::string presetName{ GetVideoMaterialPresetName( preset ) };

                if ( ImGui::MenuItem( presetName.c_str() ) ) {
                    VideoMaterial created{ presetName, MakeVideoMaterialPreset( preset ) };
                    saveAs( created );
                }
            }

            ImGui::EndPopup();
        }

        ImGui::SameLine();
        ImGui::BeginDisabled( !resource );

        // A copy, graph included, for this screen alone.
        if ( imgui::widget::IconButton( "##Copy", ICON_MD_CONTENT_COPY, iconSize ) ) {
            VideoMaterial copy{ *resource };
            saveAs( copy );
        }

        imgui::widget::TooltipText( MKT_LOC( "video_material_make_unique" ) );
        ImGui::SameLine();

        if ( imgui::widget::IconButton( "##Edit", ICON_MDI_GRAPH_OUTLINE, iconSize ) ) {
            state.mEditMaterial = core::Ref<asset::Material>::New( resource.As<IMaterial>() );
            state.mOpen.mMaterial.Request( state.mEditMaterial );
        }

        imgui::widget::TooltipText( MKT_LOC( "video_material_edit_graph" ) );
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled( !hasAsset );

        if ( imgui::widget::IconButton( "##Clear", ICON_MD_CLOSE, iconSize ) ) {
            setAsset( {} );
        }

        imgui::widget::TooltipText( MKT_LOC( "video_material_clear" ) );
        ImGui::EndDisabled();
    }

    auto VideoInspector::DrawMaterial( EditorState &state, scene::Actor &actor, const scene::ScreenMaterial *material, const filesystem::Path &asset,
        const eastl::function<void( const filesystem::Path & )> &setAsset ) -> void {
        if ( !imgui::widget::Section( "video_material", true ) ) {
            return;
        }

        ImGui::PushID( "VideoMaterial" );
        auto resource{ material ? material->GetResource() : material::VideoMaterialHandle{} };
        DrawMaterialFile( state, resource, asset, setAsset );

        if ( ImGui::Button( MKT_LOC( "video_material_add_light" ).c_str(), { -1.0f, 0.0f } ) && state.mActiveScene ) {
            AddScreenLight( state, actor, material ? material->GetSettings() : material::VideoMaterialDescription{} );
        }

        imgui::widget::TooltipText( MKT_LOC( "video_material_add_light_help" ) );

        if ( !resource ) {
            ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
            ImGui::TextWrapped( "%s", MKT_LOC( "video_material_default_help" ).c_str() );
            ImGui::PopStyleColor();
        }
        // All screens that use the file change with it.
        else if ( DrawVideoMaterialProperties( *resource ) ) {
            ( void )SaveVideoMaterial( *resource );
        }

        ImGui::PopID();
    }

}// namespace mikoto::editor
