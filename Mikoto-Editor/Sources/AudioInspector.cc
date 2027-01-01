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

#include <EASTL/sort.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <Audio/AudioMixer.hh>
#include <Audio/AudioService.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Math/Math.hh>

#include <Scene/Component.hh>
#include <Scene/Components/AudioRuntime.hh>

#include <Text/LocalizationService.hh>

#include <Application/AudioInspector.hh>
#include <Application/AudioWidgets.hh>
#include <Application/EditorState.hh>
#include <Application/SettingsForm.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    // In font sizes.
    static constexpr f32 kWaveformHeight{ 5.0f };
    static constexpr f32 kMapHeight{ 17.0f };
    static constexpr f32 kLevelHeight{ 0.7f };
    static constexpr f32 kLevelNameWidth{ 7.0f };
    static constexpr f32 kLevelNumberWidth{ 4.5f };

    static constexpr SettingRange kPitchRange{ .mMinimum = 0.01f, .mMaximum = 4.0f, .mFormat = "%.2fx", .mFlags = ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic };
    static constexpr SettingRange kPanRange{ .mMinimum = -1.0f, .mMaximum = 1.0f };

    // =================================================
    // Source

    auto AudioInspector::Update( EditorState &state ) -> void {
        if ( !mPending.mClip ) {
            return;
        }

        const auto status{ mPending.mClip.GetState() };

        if ( status != asset::AssetState::eReady && status != asset::AssetState::eFailed ) {
            return;
        }

        const auto pending{ eastl::exchange( mPending, {} ) };
        auto *actor{ pending.mWorld == state.mActiveScene && state.mActiveScene ? state.mActiveScene->FindByID( pending.mActorID ) : nullptr };

        if ( const auto clip{ pending.mClip.GetResource() }; clip && actor && actor->HasComponent<scene::AudioSourceComponent>() ) {
            actor->GetComponent<scene::AudioSourceComponent>().SetClip( clip );
            state.mHasUnsavedChanges = true;
        }
    }

    auto AudioInspector::ChooseClip( const EditorState &state, const u64 actorID ) -> void {
        const auto path{ filesystem::OpenFileDialog( { { MKT_LOC( "inspector_audio_files" ).c_str(), "wav,mp3,flac" } } ) };

        if ( !path.IsEmpty() ) {
            mPending = {
                .mClip = asset::AssetRegistryService::Get()->Load( asset::AssetRef<asset::AudioClip>{ path } ),
                .mWorld = state.mActiveScene,
                .mActorID = actorID,
            };
        }
    }

    // The clip with its name, its picture and what plays it.
    auto AudioInspector::DrawClip( const EditorState &state, scene::Actor &actor ) -> void {
        auto &component{ actor.GetComponent<scene::AudioSourceComponent>() };
        const auto actorID{ actor.GetComponent<scene::TagComponent>().GetGuid() };
        const auto clip{ component.GetClip() };
        auto source{ actor.GetOrEmplace<scene::AudioVoice>().Follow( component ) };
        const auto path{ clip ? clip->GetFile()->GetPath() : filesystem::Path{} };

        const auto fontSize{ ImGui::GetFontSize() };
        const auto &style{ ImGui::GetStyle() };
        const bool isLoading{ mPending.mClip && mPending.mActorID == actorID };
        const auto &choose{ MKT_LOC( "sound_choose" ) };
        const auto &clear{ MKT_LOC( "sound_clear" ) };
        const auto findWidth{ [&]( const eastl::string &text ) { return ImGui::CalcTextSize( text.c_str() ).x + style.FramePadding.x * 2.0f; } };
        const auto buttonsWidth{ findWidth( choose ) + ( clip ? findWidth( clear ) + style.ItemSpacing.x : 0.0f ) };

        const auto &hint{ MKT_LOC( isLoading ? "sound_loading" : "inspector_no_audio_clip" ) };
        const auto nameWidth{ glm::max( ImGui::GetContentRegionAvail().x - buttonsWidth - style.ItemSpacing.x, 1.0f ) };
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() );
        imgui::widget::ReadOnlyField( "##Name", clip ? eastl::string_view{ clip->GetTrackName() } : eastl::string_view{}, hint.c_str(), nameWidth );

        if ( clip ) {
            imgui::widget::TooltipText( path.GetC_Str() );
        }

        ImGui::SameLine();
        ImGui::BeginDisabled( isLoading );

        if ( ImGui::Button( choose.c_str() ) ) {
            ChooseClip( state, actorID );
        }

        ImGui::EndDisabled();

        if ( clip ) {
            ImGui::SameLine();

            if ( ImGui::Button( clear.c_str() ) ) {
                component.SetClip( audio::AudioHandle{} );
            }
        }

        ImGui::PopStyleVar();

        const auto &waveform{ mWaveform.GetWaveform() };

        if ( clip && waveform.mSeconds > 0.0f ) {
            ImGui::TextDisabled( "%s", DescribeSound( waveform ).c_str() );
        }
        else {
            ImGui::TextDisabled( "%s", MKT_LOC( clip ? "audio_panel_loading_waveform" : "inspector_choose_a_wav_mp3_or_flac_clip_to_enable_playback" ).c_str() );
        }

        mWaveform.Draw( "##Waveform", path, { ImGui::GetContentRegionAvail().x, fontSize * kWaveformHeight }, source.GetPtr() );

        auto *playable{ source && source->IsReady() ? source.GetPtr() : nullptr };
        const ImVec2 buttonSize{ ImGui::GetFrameHeight() * 1.4f, ImGui::GetFrameHeight() };
        DrawTransport( playable, buttonSize );
        ImGui::SameLine( 0.0f, 2.0f );

        auto settings{ component.GetSettings() };

        if ( imgui::widget::ToggleIconButton( "Loop", ICON_MD_LOOP, settings.mLooping, buttonSize ) ) {
            settings.mLooping = !settings.mLooping;
            component.SetSettings( settings );
        }

        imgui::widget::TooltipText( MKT_LOC( "inspector_loop" ) );

        if ( playable ) {
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::Text( "%s / %s", FormatSoundTime( playable->GetCurrentProgress() ).c_str(), FormatSoundTime( playable->GetAudioDuration() ).c_str() );
            ImGui::SameLine();

            const auto start{ ImGui::GetCursorScreenPos() };
            const auto width{ ImGui::GetContentRegionAvail().x };
            const auto height{ fontSize * kLevelHeight };
            const auto top{ start.y + ( ImGui::GetFrameHeight() - height ) * 0.5f };
            DrawLevels( { start.x, top }, { start.x + width, top + height }, playable->GetLevels() );
            ImGui::NewLine();
        }
    }

    auto AudioInspector::DrawSource( EditorState &state, scene::Actor &actor ) -> void {
        MKT_BEGIN_PROFILER();
        DrawClip( state, actor );

        auto &component{ actor.GetComponent<scene::AudioSourceComponent>() };
        const audio::SourceSettings standard{};
        auto settings{ component.GetSettings() };
        bool isEdited{};

        if ( imgui::widget::Section( "sound_sound", true ) ) {
            SettingsForm form{};
            form.BeginPage( "sound_sound" );
            ( void )form.Row( "sound_goes_to", component.mOutputID == 0, nullptr, [&] { return DrawAudioRoute( state, "##Value", {}, component.mOutputID ); }, [&] { component.mOutputID = 0; } );
            ( void )form.Switch( "sound_play_on_start", component.mPlaysOnStart, false, "sound_play_on_start_help" );
            isEdited |= form.Switch( "inspector_mute", settings.mMuted, standard.mMuted );
            isEdited |= DrawVolumeRow( form, "audio_volume", settings.mVolume, "sound_volume_help" );
            isEdited |= form.Slider( "inspector_pitch", settings.mPitch, standard.mPitch, kPitchRange );
            isEdited |= form.Slider( "audio_pan", settings.mPan, standard.mPan, kPanRange, "audio_pan_help" );
        }

        if ( imgui::widget::Section( "sound_in_space", true ) ) {
            isEdited |= DrawSpaceSettings( settings );
        }

        if ( imgui::widget::Section( "audio_curves", true ) ) {
            const auto source{ actor.GetOrEmplace<scene::AudioVoice>().GetSource() };
            ImGui::BeginDisabled( !settings.mSpatialized );
            isEdited |= DrawDistanceCurves( settings, source && settings.mSpatialized ? source->GetListenerDistance() : -1.0f );
            ImGui::EndDisabled();
        }

        if ( isEdited ) {
            component.SetSettings( settings );
        }
    }

    // =================================================
    // Listener

    static auto DrawVectorRow( SettingsForm &form, const cstr key, float3 &value, const f32 speed ) -> bool {
        return form.Row( key, true, nullptr, [&] { return ImGui::DragFloat3( "##Value", &value.x, speed, 0.0f, 0.0f, "%.2f", ImGuiSliderFlags_ColorMarkers ); }, [] {} );
    }

    // Read from the transform, or edited here when it doesn't follow it.
    static auto DrawListenerPose( scene::AudioListenerComponent &component, const audio::AudioListener *listener, const float4x4 &transform, const double3 &origin ) -> void {
        SettingsForm form{};
        form.BeginPage( "sound_place" );

        // As the rows show it: in the world, not relative to its origin, and in the listener's own axes.
        const auto getFollowedPose{ [&] {
            auto pose{ component.GetListeningPose( transform, origin ) };
            pose.mPosition = float3{ double3{ pose.mPosition } + origin };
            pose.mForward = audio::AudioDirection( pose.mForward, scene::AudioListenerPose{}.mForward );
            pose.mUp = audio::AudioDirection( pose.mUp, scene::AudioListenerPose{}.mUp );
            pose.mVelocity = listener ? listener->GetVelocity() : float3{};
            return scene::ConvertListenerPose( pose, math::kEngineCoordinateSystem, component.GetCoordinateSystem() );
        } };

        bool usesRenderer{ component.UsesRendererCoordinates() };

        if ( form.Switch( "inspector_listener_renderer_coordinates", usesRenderer, true ) ) {
            component.SetCoordinateSystem( usesRenderer ? eastl::optional<math::CoordinateSystem>{} : component.GetCoordinateSystem() );
        }

        {
            const SettingsForm::Enabled hasOwn{ form, !usesRenderer };
            auto system{ component.GetCoordinateSystem() };

            if ( form.List( "coordinate_system", system, system, "coordinate_system_options", "inspector_listener_coordinate_system_help" ) ) {
                component.SetCoordinateSystem( system );
            }
        }

        bool isFollowing{ component.FollowsTransform() };

        if ( form.Switch( "inspector_listener_follow_transform", isFollowing, true, "inspector_listener_follow_transform_help" ) ) {
            // Its own pose starts where it was, so nothing jumps.
            if ( !isFollowing ) {
                auto pose{ getFollowedPose() };
                pose.mVelocity = {};
                component.SetPose( pose );
            }

            component.SetFollowsTransform( isFollowing );
        }

        auto pose{ isFollowing ? getFollowedPose() : component.GetPose() };
        const SettingsForm::Enabled isOwn{ form, !isFollowing };
        bool isEdited{ DrawVectorRow( form, "inspector_position", pose.mPosition, 0.1f ) };
        isEdited |= DrawVectorRow( form, "inspector_listener_forward", pose.mForward, 0.01f );
        isEdited |= DrawVectorRow( form, "inspector_listener_up", pose.mUp, 0.01f );
        isEdited |= DrawVectorRow( form, "audio_panel_velocity", pose.mVelocity, 0.1f );

        if ( isEdited && !isFollowing ) {
            component.SetPose( pose );
        }
    }

    auto AudioInspector::DrawListener( EditorState &state, scene::Actor &actor ) -> void {
        MKT_BEGIN_PROFILER();
        auto &component{ actor.GetComponent<scene::AudioListenerComponent>() };
        const auto *slot{ actor.HasComponent<scene::AudioListenerSlot>() ? &actor.GetComponent<scene::AudioListenerSlot>() : nullptr };
        const auto *listener{ slot ? slot->GetListener() : nullptr };

        if ( listener ) {
            imgui::widget::StrongText( MKT_LOC( "sound_around" ).c_str() );
            const auto sounds{ CollectMapSounds( *state.mActiveScene ) };

            if ( const auto pressed{ DrawSoundsAround( "##Around", { ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * kMapHeight }, *listener, sounds, 0 ) }; pressed != 0 ) {
                state.SelectEntity( state.mActiveScene->FindByID( pressed ) );
            }
        }

        if ( imgui::widget::Section( "sound_listener", true ) ) {
            SettingsForm form{};
            form.BeginPage( "sound_listener" );
            bool isEnabled{ component.IsEnabled() };

            if ( form.Switch( "inspector_enabled", isEnabled, true, "inspector_enabled_listeners_can_hear_3d_sources_sources_use_the_closest" ) ) {
                component.SetEnabled( isEnabled );
            }

            if ( listener ) {
                form.Metric( "sound_listener_number", string::Format( "{}", listener->GetIndex() + 1 ) );
                form.Metric( "sound_listener_speed", string::Format( "{:.2f} m/s", glm::length( listener->GetVelocity() ) ), "inspector_pitch_shift_from_relative_motion_zero_disables_doppler" );
            }
            else {
                form.Note( MKT_LOC( "inspector_no_listener_slot_allocated" ) );

                // The audio system asks the device for a slot again.
                if ( form.Action( "sound_listener_number", "inspector_allocate_listener" ) && slot ) {
                    actor.RemoveComponent<scene::AudioListenerSlot>();
                }
            }
        }

        if ( imgui::widget::Section( "sound_place", true ) ) {
            DrawListenerPose( component, listener, actor.GetComponent<scene::TransformComponent>().GetWorldTransform(), state.mActiveScene->GetOrigin() );
        }
    }

    // =================================================
    // Mixer and groups

    // A name, how loud it is, and the same as a number.
    static auto DrawLevelRow( const cstr name, const float2 &levels ) -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto left{ ImGui::GetCursorPosX() };
        const auto right{ ImGui::GetContentRegionMax().x };
        const auto numberStart{ right - fontSize * kLevelNumberWidth };
        const auto barStart{ left + fontSize * kLevelNameWidth };

        ImGui::PushClipRect( ImGui::GetCursorScreenPos(), { ImGui::GetCursorScreenPos().x + barStart - left - fontSize * 0.5f, ImGui::GetCursorScreenPos().y + ImGui::GetTextLineHeight() }, true );
        ImGui::TextUnformatted( name );
        ImGui::PopClipRect();
        ImGui::SameLine( barStart );

        const auto start{ ImGui::GetCursorScreenPos() };
        const auto height{ fontSize * kLevelHeight };
        const auto top{ start.y + ( ImGui::GetTextLineHeight() - height ) * 0.5f };
        DrawLevels( { start.x, top }, { start.x + glm::max( numberStart - barStart - fontSize * 0.5f, 1.0f ), top + height }, levels );
        ImGui::SameLine( numberStart );
        ImGui::TextDisabled( "%s", FormatDecibels( glm::max( levels.x, levels.y ) ).c_str() );
    }

    MKT_NODISCARD static auto FindMixer( EditorState &state, const u64 id ) -> audio::AudioMixer * {
        auto *actor{ state.mActiveScene->FindByID( id ) };
        auto *service{ audio::AudioService::GetPtr() };
        return actor && service && actor->HasComponent<scene::AudioMixerBuses>() ? actor->GetComponent<scene::AudioMixerBuses>().GetMixer( service->GetDevice() ) : nullptr;
    }

    /** A group of a mixer, with how many sources go straight into it. */
    struct MixerGroup {
        scene::Actor *mActor{};
        eastl::string mName{};
        usize mSourceCount{};
    };

    MKT_NODISCARD static auto CollectGroups( scene::World &world, const u64 mixer ) -> eastl::vector<MixerGroup> {
        eastl::vector<MixerGroup> groups{};

        for ( const auto [entity, group, tag]: world.GetRegistry().view<scene::AudioMixerGroupComponent, scene::TagComponent>().each() ) {
            if ( group.mMixerID != mixer ) {
                continue;
            }

            usize count{};

            for ( const auto [sourceEntity, source]: world.GetRegistry().view<scene::AudioSourceComponent>().each() ) {
                count += source.mOutputID == tag.GetGuid();
            }

            groups.push_back( {
                .mActor = world.FindByHandle( entity ),
                .mName = tag.GetTag(),
                .mSourceCount = count,
            } );
        }

        eastl::sort( groups.begin(), groups.end(), []( const MixerGroup &left, const MixerGroup &right ) { return left.mName < right.mName; } );
        return groups;
    }

    static auto DrawGroupList( EditorState &state, const eastl::vector<MixerGroup> &groups ) -> void {
        const auto fontSize{ ImGui::GetFontSize() };

        if ( groups.empty() || !ImGui::BeginTable( "Groups", 4, ImGuiTableFlags_NoSavedSettings ) ) {
            return;
        }

        ImGui::TableSetupColumn( "##Name", ImGuiTableColumnFlags_WidthStretch, 3.0f );
        ImGui::TableSetupColumn( "##Count", ImGuiTableColumnFlags_WidthStretch, 2.0f );
        ImGui::TableSetupColumn( "##Volume", ImGuiTableColumnFlags_WidthStretch, 4.0f );
        ImGui::TableSetupColumn( "##Mute", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight() );

        for ( const auto &[actor, name, count]: groups ) {
            auto &component{ actor->GetComponent<scene::AudioMixerGroupComponent>() };
            ImGui::PushID( as<int>( actor->Get() ) );
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();

            if ( ImGui::Selectable( name.c_str() ) ) {
                state.SelectEntity( actor );
            }

            imgui::widget::TooltipText( MKT_LOC( "sound_group_select" ) );
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            const auto text{ string::Format( fmt::runtime( MKT_LOC( "sound_source_count" ).c_str() ), count ) };
            ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
            imgui::widget::FittedText( text.c_str() );
            ImGui::PopStyleColor();
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth( -1.0f );
            state.mHasUnsavedChanges |= DrawVolume( "##Volume", component.mVolume );
            ImGui::TableNextColumn();
            state.mHasUnsavedChanges |= DrawLetterSwitch( "M", "inspector_mute", component.mMuted, imgui::GetColor( imgui::ThemeColor::eError ), { ImGui::GetFrameHeight(), ImGui::GetFrameHeight() } );
            ImGui::PopID();
        }

        ImGui::EndTable();
        ImGui::Dummy( { 0.0f, fontSize * 0.1f } );
    }

    auto AudioInspector::DrawMixer( EditorState &state, scene::Actor &actor ) -> void {
        MKT_BEGIN_PROFILER();
        auto &component{ actor.GetComponent<scene::AudioMixerComponent>() };
        const auto id{ actor.GetComponent<scene::TagComponent>().GetGuid() };
        const auto groups{ CollectGroups( *state.mActiveScene, id ) };

        if ( const auto *mixer{ FindMixer( state, id ) } ) {
            imgui::widget::StrongText( MKT_LOC( "sound_heard" ).c_str() );

            for ( const auto &group: groups ) {
                DrawLevelRow( group.mName.c_str(), mixer->GetGroupLevels( group.mActor->GetComponent<scene::TagComponent>().GetGuid() ) );
            }

            DrawLevelRow( MKT_LOC( "audio_master" ).c_str(), mixer->GetLevels() );
        }

        if ( imgui::widget::Section( "audio_master", true ) ) {
            SettingsForm form{};
            form.BeginPage( "audio_master" );
            auto volume{ component.GetVolume() };
            auto isMuted{ component.IsMuted() };

            if ( DrawVolumeRow( form, "audio_volume", volume ) ) {
                component.SetVolume( volume );
            }

            if ( form.Switch( "inspector_mute", isMuted, false ) ) {
                component.SetMute( isMuted );
            }

            form.Metric( "sound_goes_to", MKT_LOC( "audio_device" ) );
        }

        if ( imgui::widget::Section( "audio_groups", true ) ) {
            DrawGroupList( state, groups );
            const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() };

            if ( ImGui::Button( MKT_LOC( "audio_new_group" ).c_str() ) ) {
                CreateAudioGroup( state, id );
            }
        }
    }

    auto AudioInspector::DrawGroup( EditorState &state, scene::Actor &actor ) -> void {
        auto &component{ actor.GetComponent<scene::AudioMixerGroupComponent>() };
        const auto id{ actor.GetComponent<scene::TagComponent>().GetGuid() };

        if ( const auto *mixer{ FindMixer( state, component.mMixerID ) } ) {
            DrawLevelRow( MKT_LOC( "sound_heard" ).c_str(), mixer->GetGroupLevels( id ) );
        }

        SettingsForm form{};
        form.BeginPage( "audio_group_component" );
        const auto routeToMixer{ [&] { return DrawAudioRoute( state, "##Value", { .mSelf = id, .mOnlyMixers = true }, component.mMixerID ); } };

        // The group it went to belongs to the other mixer.
        if ( form.Row( "audio_mixer", true, nullptr, routeToMixer, [] {} ) ) {
            component.mOutputID = 0;
        }

        {
            const SettingsForm::Enabled hasMixer{ form, component.mMixerID != 0 };
            ( void )form.Row( "sound_goes_to", component.mOutputID == 0, nullptr,
                [&] { return DrawAudioRoute( state, "##Value", { .mMixer = component.mMixerID, .mSelf = id }, component.mOutputID ); }, [&] { component.mOutputID = 0; } );
        }

        ( void )DrawVolumeRow( form, "audio_volume", component.mVolume );
        ( void )form.Switch( "inspector_mute", component.mMuted, false );
        form.Note( MKT_LOC( "audio_group_help" ) );
    }

    // =================================================
    // Music

    // The names of the sounds right below it.
    static auto CollectMoods( const scene::World &world, const scene::Actor &actor ) -> eastl::vector<eastl::string> {
        eastl::vector<eastl::string> moods{};

        for ( const auto id: actor.GetComponent<scene::RelationComponent>().GetChildren() ) {
            if ( const auto *child{ world.FindByID( id ) }; child && child->HasComponent<scene::AudioSourceComponent>() ) {
                moods.push_back( child->GetComponent<scene::TagComponent>().GetTag() );
            }
        }

        return moods;
    }

    // @return Whether another one was picked. Empty is silence.
    static auto DrawMoodList( const eastl::vector<eastl::string> &moods, eastl::string &mood ) -> bool {
        const auto &silence{ MKT_LOC( "music_silence" ) };
        bool isEdited{};

        if ( !imgui::widget::BeginDropdown( "##Value", mood.empty() ? silence.c_str() : mood.c_str() ) ) {
            return false;
        }

        if ( ImGui::Selectable( silence.c_str(), mood.empty() ) ) {
            isEdited = !mood.empty();
            mood.clear();
        }

        for ( usize index{}; index < moods.size(); ++index ) {
            ImGui::PushID( as<int>( index ) );

            if ( ImGui::Selectable( moods[index].c_str(), moods[index] == mood ) ) {
                isEdited = moods[index] != mood;
                mood = moods[index];
            }

            ImGui::PopID();
        }

        ImGui::EndCombo();
        return isEdited;
    }

    auto AudioInspector::DrawMusic( const EditorState &state, scene::Actor &actor ) -> void {
        static constexpr SettingRange kFadeRange{ .mMinimum = 0.0f, .mMaximum = 10.0f, .mFormat = "%.1f s", .mFlags = ImGuiSliderFlags_None };
        auto &music{ actor.GetComponent<scene::MusicComponent>() };
        const scene::MusicComponent standard{};
        const auto moods{ CollectMoods( *state.mActiveScene, actor ) };

        SettingsForm form{};
        form.BeginPage( "inspector_music" );
        ( void )form.Row( "music_first", music.mMood.empty(), "music_first_help", [&] { return DrawMoodList( moods, music.mMood ); }, [&] { music.mMood.clear(); } );
        ( void )form.List( "music_change", music.mChange, standard.mChange, "music_change_options", "music_change_help" );
        ( void )form.Slider( "music_fade", music.mFadeSeconds, standard.mFadeSeconds, kFadeRange );
        music.mFadeSeconds = glm::max( music.mFadeSeconds, 0.0f );

        // Another mood can be tried while the game runs.
        if ( actor.HasComponent<scene::MusicPlayer>() ) {
            if ( auto &player{ actor.GetComponent<scene::MusicPlayer>() }; player.IsRunning() ) {
                auto mood{ player.GetMood() };

                if ( form.Row( "music_now", true, nullptr, [&] { return DrawMoodList( moods, mood ); }, [] {} ) ) {
                    player.SetMood( mood );
                }
            }
        }

        if ( moods.empty() ) {
            form.Warning( MKT_LOC( "music_no_moods" ) );
        }
        else {
            form.Note( MKT_LOC( "music_help" ) );
        }
    }

    // =================================================
    // Echo area

    // The names of all places to start from, and of values that are none of them.
    static auto DrawEchoPresets( audio::EchoSettings &echo ) -> bool {
        static constexpr eastl::array<cstr, static_cast<usize>( audio::EchoPreset::eCount )> kNames{
            "echo_room", "echo_hall", "echo_cathedral", "echo_cave", "echo_tunnel", "echo_forest"
        };

        const auto getPreset{ []( const usize index ) { return audio::GetEchoPreset( static_cast<audio::EchoPreset>( index ) ); } };
        usize picked{};

        while ( picked < kNames.size() && getPreset( picked ) != echo ) {
            ++picked;
        }

        bool isEdited{};

        if ( imgui::widget::BeginDropdown( "##Value", MKT_LOC( picked < kNames.size() ? kNames[picked] : "echo_own" ).c_str() ) ) {
            for ( usize index{}; index < kNames.size(); ++index ) {
                if ( ImGui::Selectable( MKT_LOC( kNames[index] ).c_str(), index == picked ) ) {
                    echo = getPreset( index );
                    isEdited = true;
                }
            }

            ImGui::EndCombo();
        }

        return isEdited;
    }

    auto AudioInspector::DrawEchoArea( scene::EchoAreaComponent &area ) -> void {
        static constexpr SettingRange kSecondsRange{ .mMinimum = 0.1f, .mMaximum = 20.0f, .mFormat = "%.1f s", .mFlags = ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic };
        static constexpr SettingRange kSizeRange{ .mMinimum = 1.0f, .mMaximum = 100.0f, .mFormat = "%.0f m", .mFlags = ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic };
        static constexpr SettingRange kPartRange{};
        static constexpr SettingRange kFadeRange{ .mMinimum = 0.0f, .mMaximum = 20.0f, .mFormat = "%.1f m", .mFlags = ImGuiSliderFlags_None };
        static constexpr f32 kExtentSpeed{ 0.1f };
        static constexpr f32 kLargestExtent{ 100000.0f };
        const scene::EchoAreaComponent standard{};

        SettingsForm form{};
        form.BeginPage( "inspector_echo_area" );
        ( void )form.Row( "echo_place", true, nullptr, [&] { return DrawEchoPresets( area.mEcho ); }, [] {} );
        ( void )form.Slider( "echo_seconds", area.mEcho.mSeconds, standard.mEcho.mSeconds, kSecondsRange, "echo_seconds_help" );
        ( void )form.Slider( "echo_size", area.mEcho.mSize, standard.mEcho.mSize, kSizeRange, "echo_size_help" );
        ( void )form.Slider( "echo_brightness", area.mEcho.mBrightness, standard.mEcho.mBrightness, kPartRange, "echo_brightness_help" );
        ( void )form.Slider( "echo_level", area.mEcho.mLevel, standard.mEcho.mLevel, kPartRange, "echo_level_help" );
        ( void )form.Switch( "echo_everywhere", area.mIsEverywhere, standard.mIsEverywhere, "echo_everywhere_help" );

        {
            const SettingsForm::Enabled hasBox{ form, !area.mIsEverywhere };
            ( void )form.Row( "echo_half_extents", area.mHalfExtents == standard.mHalfExtents, "echo_half_extents_help",
                [&] { return ImGui::DragFloat3( "##Value", &area.mHalfExtents.x, kExtentSpeed, 0.0f, kLargestExtent, "%.2f m", ImGuiSliderFlags_ColorMarkers | ImGuiSliderFlags_AlwaysClamp ); },
                [&] { area.mHalfExtents = standard.mHalfExtents; } );
            ( void )form.Slider( "echo_fade", area.mFadeDistance, standard.mFadeDistance, kFadeRange, "echo_fade_help" );
            area.mFadeDistance = glm::max( area.mFadeDistance, 0.0f );
        }

        form.Note( MKT_LOC( "echo_help" ) );
    }

}// namespace mikoto::editor
