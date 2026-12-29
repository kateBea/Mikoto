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

#include <exception>
#include <system_error>

#include <imgui.h>

#include <Assets/AssetAudioClip.hh>
#include <Assets/AssetRegistryService.hh>
#include <Assets/Utility.hh>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Diagnostics/MemoryOwners.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Logging/Logger.hh>

#include <Math/Math.hh>

#include <Scene/Component.hh>

#include <Text/LocalizationService.hh>

#include <Application/AudioWidgets.hh>
#include <Application/EditorState.hh>
#include <Application/SceneUndo.hh>
#include <Application/SettingsForm.hh>

#include <Panels/AudioPanel.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    // In font sizes.
    static constexpr f32 kPadding{ 0.6f };
    static constexpr f32 kShortestWaveform{ 7.0f };
    static constexpr f32 kTallestWaveform{ 14.0f };
    static constexpr f32 kWaveformShare{ 0.3f }; /**< of the panel's height */
    static constexpr f32 kColumnWidth{ 22.0f };
    static constexpr f32 kMapHeight{ 19.0f };
    static constexpr f32 kLevelHeight{ 0.7f };

    // The map grows once one of the two comes this close to its edge.
    static constexpr f32 kMapRoom{ 1.1f };

    static constexpr SettingRange kPitchRange{ .mMinimum = 0.01f, .mMaximum = 4.0f, .mFormat = "%.2fx", .mFlags = ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic };
    static constexpr SettingRange kPanRange{ .mMinimum = -1.0f, .mMaximum = 1.0f };
    static constexpr SettingRange kYawRange{ .mMinimum = -180.0f, .mMaximum = 180.0f, .mFormat = "%.1f\xC2\xB0" };
    static constexpr SettingRange kLookUpRange{ .mMinimum = -89.0f, .mMaximum = 89.0f, .mFormat = "%.1f\xC2\xB0" };

    AudioPanel::AudioPanel( const AudioPanelCreateInfo &info )
        : Panel{ "Audio", "Panel", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_AUDIOTRACK, mPanelName );
        mPanelIsVisible = false;
    }

    AudioPanel::~AudioPanel() {
        ClearClip();
        mListener.reset();
        mDevice.reset();
    }

    auto AudioPanel::ClearClip() -> void {
        if ( mSource ) {
            mSource->Stop();
        }

        mSource = {};
        mWaveform.Reset();
        mPath = {};
        mError.clear();
        mFileSize = 0;
    }

    auto AudioPanel::LoadClip( const filesystem::Path &path ) -> void {
        ClearClip();
        mPath = path;

        if ( path.IsEmpty() ) {
            return;
        }

        try {
            if ( !asset::IsFileAudio( path ) || !path.IsFile() ) {
                MKT_THROW_RUNTIME_ERROR( "Choose an existing audio file." );
            }

            std::error_code error{};
            mFileSize = std::filesystem::file_size( path.GetPathTyped<std::filesystem::path>(), error );

            if ( !mDevice ) {
                auto device{ audio::AudioDevice::Create( audio::AudioDeviceDescription{ .mMaxListeners = 1 } ) };
                device->Initialize();
                auto listener{ eastl::make_unique<audio::AudioListener>( 0, 0.0f, 0.0f, 0.0f, device.get() ) };
                listener->SetEnabled( true );
                mDevice = eastl::move( device );
                mListener = eastl::move( listener );
            }

            mSource = mDevice->CreateSource( path );

            if ( !mSource ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot create the audio preview source." );
            }

            mSource->SetSettings( mSettings );
            mSettings = mSource->GetSettings();
            mSource->SetListener( mListener.get() );
            ApplyPose();
        } catch ( const std::exception &error ) {
            mError = error.what();
        }
    }

    // A source of the scene with the same clip and settings.
    auto AudioPanel::AddToScene() const -> void {
        const auto clip{ asset::AssetRegistryService::Get()->LoadNow<asset::AudioClip>( mPath ).GetResource() };
        auto *actor{ clip ? mState->mActiveScene->CreateActor( scene::ActorCreateInfo{
            .mName = eastl::string{ mPath.GetStem() },
            .mEntityType = scene::ActorType::eSound,
        } ) : nullptr };

        if ( !actor ) {
            MKT_CORE_LOGGER_ERROR( "Audio preview: '{}' cannot be added to the scene", mPath.GetC_Str() );
            return;
        }

        auto &component{ actor->AddComponent<scene::AudioSourceComponent>() };
        component.SetClip( clip );
        component.SetSettings( mSettings );
        RecordCreatedActor( *mState, *actor );
        mState->SelectEntity( actor );
    }

    auto AudioPanel::ApplyPose() -> void {
        if ( !mSource || !mListener ) {
            return;
        }

        const auto yaw{ glm::radians( mListenerAngles.x ) };
        const auto pitch{ glm::radians( mListenerAngles.y ) };
        mListener->SetPosition( mListenerPosition );
        mListener->SetVelocity( mListenerVelocity );
        mListener->SetForward( float3{ glm::sin( yaw ) * glm::cos( pitch ), glm::sin( pitch ), -glm::cos( yaw ) * glm::cos( pitch ) } );
        mListener->SetUp( float3{ 0.0f, 1.0f, 0.0f } );
        mListener->Apply();
        mSource->SetPosition( mSourcePosition );
        mSource->SetVelocity( mSourceVelocity );
    }

    auto AudioPanel::GetDistance() const -> f32 {
        return glm::distance( mSourcePosition, mListenerPosition );
    }

    // =================================================
    // Clip

    // The file, what it is, and what can be done with it.
    auto AudioPanel::DrawClip() -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto &style{ ImGui::GetStyle() };
        const eastl::array buttons{ "audio_panel_open", "audio_panel_reload", "sound_clear", "sound_add_to_scene" };
        auto buttonsWidth{ style.ItemSpacing.x * as<f32>( buttons.size() - 1 ) };

        for ( const auto *key: buttons ) {
            buttonsWidth += ImGui::CalcTextSize( MKT_LOC( key ).c_str() ).x + style.FramePadding.x * 2.0f;
        }

        const bool isEmpty{ mPath.IsEmpty() };
        const auto available{ ImGui::GetContentRegionAvail().x };
        const bool isNarrow{ available < buttonsWidth + fontSize * 14.0f };

        const auto nameWidth{ isNarrow ? available : available - buttonsWidth - style.ItemSpacing.x };
        imgui::widget::ReadOnlyField( "##Name", isEmpty ? eastl::string_view{} : mPath.GetFilename(), MKT_LOC( "inspector_no_audio_clip" ).c_str(), nameWidth );

        if ( !isEmpty ) {
            imgui::widget::TooltipText( mPath.GetC_Str() );
        }

        if ( !isNarrow ) {
            ImGui::SameLine();
        }

        ImGui::BeginGroup();

        if ( ImGui::Button( MKT_LOC( buttons[0] ).c_str() ) ) {
            const auto path{ filesystem::OpenFileDialog( { { MKT_LOC( "inspector_audio_files" ).c_str(), "wav,mp3,flac" } } ) };

            if ( !path.IsEmpty() ) {
                mState->mOpen.mAudio.Request( asset::AssetRef<asset::AudioClip>{ path } );
            }
        }

        ImGui::BeginDisabled( isEmpty );
        ImGui::SameLine();

        if ( ImGui::Button( MKT_LOC( buttons[1] ).c_str() ) ) {
            const auto path{ mPath };
            LoadClip( path );
        }

        ImGui::SameLine();

        if ( ImGui::Button( MKT_LOC( buttons[2] ).c_str() ) ) {
            ClearClip();
        }

        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled( !mSource || !mState->mActiveScene || mState->mRuntimeActive );

        if ( ImGui::Button( MKT_LOC( buttons[3] ).c_str() ) ) {
            AddToScene();
        }

        ImGui::EndDisabled();
        imgui::widget::TooltipText( MKT_LOC( "sound_add_to_scene_help" ) );
        ImGui::EndGroup();

        const auto &waveform{ mWaveform.GetWaveform() };
        const auto &hint{ MKT_LOC( isEmpty ? "audio_panel_choose_clip" : "audio_panel_loading_waveform" ) };
        ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
        imgui::widget::FittedText( waveform.mSeconds > 0.0f ? string::Format( "{}, {}", DescribeSound( waveform ), FormatMemory( mFileSize ) ).c_str() : hint.c_str() );
        ImGui::PopStyleColor();
    }

    auto AudioPanel::DrawPlayback() -> bool {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto height{ glm::clamp( ImGui::GetWindowHeight() * kWaveformShare, fontSize * kShortestWaveform, fontSize * kTallestWaveform ) };
        mWaveform.Draw( "##Waveform", mPath, { ImGui::GetContentRegionAvail().x, height }, mSource.GetPtr(), WaveformDetail::eSidesAndTime );

        const ImVec2 buttonSize{ ImGui::GetFrameHeight() * 1.4f, ImGui::GetFrameHeight() };
        DrawTransport( mSource.GetPtr(), buttonSize );
        ImGui::SameLine( 0.0f, 2.0f );

        const bool isLoopPressed{ imgui::widget::ToggleIconButton( "Loop", ICON_MD_LOOP, mSettings.mLooping, buttonSize ) };

        if ( isLoopPressed ) {
            mSettings.mLooping = !mSettings.mLooping;
        }

        imgui::widget::TooltipText( MKT_LOC( "inspector_loop" ) );
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::Text( "%s / %s", FormatSoundTime( mSource ? mSource->GetCurrentProgress() : 0.0f ).c_str(), FormatSoundTime( mSource ? mSource->GetAudioDuration() : 0.0f ).c_str() );
        ImGui::SameLine();

        const auto start{ ImGui::GetCursorScreenPos() };
        const auto width{ ImGui::GetContentRegionAvail().x };
        const auto levelHeight{ fontSize * kLevelHeight };
        const auto top{ start.y + ( ImGui::GetFrameHeight() - levelHeight ) * 0.5f };
        DrawLevels( { start.x, top }, { start.x + width, top + levelHeight }, mSource ? mSource->GetLevels() : float2{} );
        ImGui::NewLine();

        if ( !mError.empty() ) {
            ImGui::PushStyleColor( ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eError ) );
            ImGui::TextWrapped( "%s", mError.c_str() );
            ImGui::PopStyleColor();
        }

        return isLoopPressed;
    }

    // =================================================
    // Settings

    auto AudioPanel::DrawSettings() -> bool {
        const audio::SourceSettings standard{};
        bool isEdited{};
        imgui::widget::StrongText( MKT_LOC( "sound_sound" ).c_str() );

        {
            SettingsForm form{};
            form.BeginPage( "sound_sound" );
            ( void )form.Switch( "inspector_mute", mSettings.mMuted, standard.mMuted );
            ( void )DrawVolumeRow( form, "audio_volume", mSettings.mVolume, "sound_volume_help" );
            ( void )form.Slider( "inspector_pitch", mSettings.mPitch, standard.mPitch, kPitchRange );
            ( void )form.Slider( "audio_pan", mSettings.mPan, standard.mPan, kPanRange, "audio_pan_help" );
            isEdited = form.HasChanged();
        }

        ImGui::Spacing();
        imgui::widget::StrongText( MKT_LOC( "sound_in_space" ).c_str() );
        isEdited |= DrawSpaceSettings( mSettings );
        return isEdited;
    }

    auto AudioPanel::DrawMap() -> void {
        const auto name{ mPath.IsEmpty() ? MKT_LOC( "sound_sound" ) : eastl::string{ mPath.GetStem() } };
        const auto levels{ mSource ? mSource->GetLevels() : float2{} };
        const MapSound sound{
            .mName = name,
            .mPosition = mSourcePosition,
            .mLevel = mSource && mSource->IsPlaying() ? glm::max( levels.x, levels.y ) : 0.0f,
            .mColor = GetSoundColor( 1 ),
        };

        // It stays as it is while something is dragged on it.
        if ( !ImGui::IsMouseDown( ImGuiMouseButton_Left ) ) {
            const auto farthest{ glm::max( glm::length( float2{ mSourcePosition.x, mSourcePosition.z } ), glm::length( float2{ mListenerPosition.x, mListenerPosition.z } ) ) };
            mMapRadius = GetMapRadius( farthest * kMapRoom );
        }

        const auto yaw{ glm::radians( mListenerAngles.x ) };
        imgui::widget::StrongText( string::Format( fmt::runtime( MKT_LOC( "sound_distance" ).c_str() ), GetDistance() ).c_str() );
        const auto action{ DrawSoundMap( "##Map", { ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * kMapHeight },
            {
                .mRadius = mMapRadius,
                .mListener = mListenerPosition,
                .mForward = { glm::sin( yaw ), 0.0f, -glm::cos( yaw ) },
                .mSounds = { &sound, 1 },
                .mCanMove = true,
            } ) };

        if ( action.mMovedTo ) {
            ( action.mPart == SoundMapPart::eListener ? mListenerPosition : mSourcePosition ) = *action.mMovedTo;
        }

        ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
        ImGui::TextWrapped( "%s", MKT_LOC( "sound_map_help" ).c_str() );
        ImGui::PopStyleColor();
    }

    // The same as numbers, with the heights and speeds that the map can't show.
    auto AudioPanel::DrawPose() -> void {
        if ( !imgui::widget::Section( "sound_exact_places" ) ) {
            return;
        }

        SettingsForm form{};
        form.BeginPage( "sound_exact_places" );
        const auto drawVector{ [&]( const cstr key, float3 &value, const float3 &standard ) {
            ( void )form.Row( key, value == standard, nullptr, [&] { return ImGui::DragFloat3( "##Value", &value.x, 0.1f, 0.0f, 0.0f, "%.2f", ImGuiSliderFlags_ColorMarkers ); }, [&] { value = standard; } );
        } };

        drawVector( "sound_source_position", mSourcePosition, { 0.0f, 0.0f, -3.0f } );
        drawVector( "sound_source_velocity", mSourceVelocity, {} );
        drawVector( "sound_listener_position", mListenerPosition, {} );
        drawVector( "sound_listener_velocity", mListenerVelocity, {} );
        ( void )form.Slider( "sound_listener_turned", mListenerAngles.x, 0.0f, kYawRange );
        ( void )form.Slider( "sound_listener_looks_up", mListenerAngles.y, 0.0f, kLookUpRange );
    }

    // =================================================
    // Panel

    auto AudioPanel::OnRender( f32 ) -> void {
        MKT_BEGIN_PROFILER();

        if ( const auto requested{ mState->mOpen.mAudio.Take() } ) {
            mPanelIsVisible = true;
            ImGui::SetNextWindowFocus();

            if ( const auto &path{ requested->GetPath() }; path != mPath || !mSource ) {
                LoadClip( path );
            }
        }

        const auto stop{ [&] {
            if ( mSource && ( mSource->IsPlaying() || mSource->IsPaused() ) ) {
                mSource->Stop();
            }
        } };

        if ( !mPanelIsVisible ) {
            stop();
            return;
        }

        ImGui::SetNextWindowSize( { 1200.0f, 760.0f }, ImGuiCond_FirstUseEver );
        const auto padding{ ImGui::GetFontSize() * kPadding };
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{} );
        bool isEdited{};
        const bool isOpen{ imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) };
        ImGui::PopStyleVar();

        if ( isOpen ) {
            mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows );
            mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows );

            if ( imgui::widget::BeginStrip( "Clip", {}, { padding, padding }, ImGuiChildFlags_AutoResizeY ) ) {
                DrawClip();
            }

            ImGui::EndChild();
            ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{ padding, padding } );
            const bool isVisible{ ImGui::BeginChild( "Sound", {}, ImGuiChildFlags_AlwaysUseWindowPadding ) };
            ImGui::PopStyleVar();

            if ( isVisible ) {
                isEdited |= DrawPlayback();
                ImGui::Spacing();

                // As many columns as have room.
                const auto columns{ glm::clamp( as<int>( ImGui::GetContentRegionAvail().x / ( ImGui::GetFontSize() * kColumnWidth ) ), 1, 3 ) };
                const imgui::ImGuiScopedStyleVar cellPadding{ ImGuiStyleVar_CellPadding, ImVec2{ padding, padding } };

                if ( ImGui::BeginTable( "Columns", columns, ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX | ImGuiTableFlags_SizingStretchSame ) ) {
                    ImGui::TableNextColumn();
                    ImGui::BeginDisabled( !mSettings.mSpatialized );
                    DrawMap();
                    DrawPose();
                    ImGui::EndDisabled();

                    ImGui::TableNextColumn();
                    imgui::widget::StrongText( MKT_LOC( "audio_curves" ).c_str() );
                    ImGui::BeginDisabled( !mSettings.mSpatialized );
                    isEdited |= DrawDistanceCurves( mSettings, mSettings.mSpatialized ? GetDistance() : -1.0f );
                    ImGui::EndDisabled();

                    // Of two columns the map's is the longer one.
                    if ( columns == 2 ) {
                        ImGui::Spacing();
                    }
                    else {
                        ImGui::TableNextColumn();
                    }

                    isEdited |= DrawSettings();
                    ImGui::EndTable();
                }
            }

            ImGui::EndChild();
        }

        if ( mSource && isEdited ) {
            mSource->SetSettings( mSettings );
            mSettings = mSource->GetSettings();
        }

        ApplyPose();

        if ( !mPanelIsVisible ) {
            stop();
        }

        ImGui::End();
    }

}// namespace mikoto::editor
