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

#include <ctime>
#include <filesystem>
#include <iterator>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <imgui.h>

#include <Application/EditorState.hh>
#include <Application/PhysicsRecorder.hh>
#include <Application/PropertyWidgets.hh>

#include <Core/String.hh>

#include <Filesystem/CacheDirectories.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Physics/PhysicsSceneBridge.hh>

#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    static constexpr eastl::string_view kRecordingFolder{ "Recordings" };
    static constexpr eastl::string_view kRecordingExtension{ ".mktphysics" };
    static constexpr f64 kBytesPerMegabyte{ 1024.0 * 1024.0 };

    static auto GetRecordingFolder() -> std::filesystem::path {
        return filesystem::CacheDirectories::GetWorkDirectory().GetPathTyped<std::filesystem::path>() / std::string{ kRecordingFolder.data(), kRecordingFolder.size() };
    }

    // <scene> <date> <time>
    static auto MakeRecordingFile( const EditorState &state ) -> filesystem::Path {
        const auto scene{ state.mActiveScenePath.IsEmpty() ? eastl::string{ "Scene" } : eastl::string{ state.mActiveScenePath.GetStem() } };
        const auto now{ std::time( nullptr ) };
        char moment[32]{};
        static_cast<void>( std::strftime( moment, std::size( moment ), "%Y-%m-%d %H-%M-%S", std::localtime( &now ) ) );
        const auto name{ string::Format( "{} {}{}", scene, moment, kRecordingExtension ) };
        return filesystem::Path{ GetRecordingFolder() / std::filesystem::path{ reinterpret_cast<const char8_t *>( name.c_str() ) } };
    }

    auto PhysicsRecorder::FindRecordings() -> void {
        mRecordings.clear();
        mIsListed = true;
        std::error_code error{};

        for ( const auto &entry: std::filesystem::directory_iterator{ GetRecordingFolder(), error } ) {
            if ( const filesystem::Path path{ entry.path() }; path.IsExtension( kRecordingExtension ) ) {
                mRecordings.push_back( path );
            }
        }

        // The newest first.
        eastl::sort( mRecordings.begin(), mRecordings.end(), []( const filesystem::Path &a, const filesystem::Path &b ) {
            std::error_code ignored{};
            return std::filesystem::last_write_time( a.GetPathTyped<std::filesystem::path>(), ignored ) > std::filesystem::last_write_time( b.GetPathTyped<std::filesystem::path>(), ignored );
        } );
    }

    auto PhysicsRecorder::Open( physics::PhysicsSceneBridge &physics, const filesystem::Path &file ) -> void {
        mShown = file;
        mTime = 0.0;
        mIsPlaying = false;
        mError.clear();
        physics.SetReplay( physics.OpenRecording( file, mError ) );
    }

    auto PhysicsRecorder::DrawRecordButton( const EditorState &state, physics::PhysicsSceneBridge &physics ) -> void {
        const bool isRecording{ physics.IsRecording() };
        const bool isRunning{ physics.GetScene().IsPlaying() || physics.GetScene().IsSimulating() };
        const ImVec2 size{ 0.0f, ImGui::GetFrameHeight() };

        ImGui::BeginDisabled( !isRunning );

        if ( imgui::widget::IconLabelButton( "##PhysicsRecord", isRecording ? ICON_MD_STOP : ICON_MD_FIBER_MANUAL_RECORD, MKT_LOC( isRecording ? "physics_recorder_stop" : "physics_recorder_record" ), isRecording, size ) ) {
            if ( isRecording ) {
                physics.StopRecording();
            }
            else {
                std::error_code error{};
                std::filesystem::create_directories( GetRecordingFolder(), error );
                mRecordingFile = MakeRecordingFile( state );
                physics.SetReplay( nullptr );
                physics.StartRecording( mRecordingFile );
            }
        }

        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "physics_recorder_record_help" ).c_str() );
        ImGui::SameLine();

        if ( physics.IsRecording() ) {
            const auto size{ static_cast<f64>( physics.GetRecordingSize() ) / kBytesPerMegabyte };
            ImGui::TextUnformatted( string::Format( "{} {:.1f} MB", MKT_LOC( "physics_recorder_recording" ), size ).c_str() );
        }
        else if ( !isRunning ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "physics_recorder_play_first" ).c_str() );
        }
        else {
            ImGui::NewLine();
        }

        // The run just recorded is what one wants to see.
        if ( !physics.IsRecording() && !mRecordingFile.IsEmpty() ) {
            FindRecordings();
            Open( physics, mRecordingFile );
            mRecordingFile = {};
        }
    }

    auto PhysicsRecorder::DrawRecordings( physics::PhysicsSceneBridge &physics ) -> void {
        const auto none{ MKT_LOC( "physics_recorder_none" ) };
        const eastl::string shown{ physics.GetReplay() ? mShown.GetStem() : eastl::string_view{ none } };

        if ( ImGui::BeginCombo( PropertyLabel( MKT_LOC( "physics_recorder_shown" ) ).c_str(), shown.c_str() ) ) {
            if ( ImGui::IsWindowAppearing() ) {
                FindRecordings();
            }

            if ( ImGui::Selectable( none.c_str(), !physics.GetReplay() ) ) {
                physics.SetReplay( nullptr );
                mError.clear();
            }

            for ( const auto &recording: mRecordings ) {
                ImGui::PushID( recording.GetC_Str() );

                if ( ImGui::Selectable( eastl::string{ recording.GetStem() }.c_str(), physics.GetReplay() && recording == mShown ) ) {
                    Open( physics, recording );
                }

                ImGui::PopID();
            }

            ImGui::EndCombo();
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "physics_recorder_shown_help" ).c_str() );

        if ( !mError.empty() ) {
            ImGui::TextColored( imgui::GetColor( imgui::ThemeColor::eError ), "%s", mError.c_str() );
        }
    }

    auto PhysicsRecorder::DrawTimeline( physics::PhysicsSceneBridge &physics, physics::PhysicsReplay &replay ) -> void {
        const auto count{ replay.GetStepCount() };
        const auto length{ static_cast<f64>( replay.GetStepLength() ) };
        auto step{ replay.GetStep() };

        const auto seek{ [&]( const u32 target ) {
            replay.Seek( target );
            step = replay.GetStep();
            mTime = static_cast<f64>( step ) * length;
        } };

        if ( mIsPlaying && length > 0.0 ) {
            mTime += static_cast<f64>( ImGui::GetIO().DeltaTime );
            const auto target{ eastl::min( static_cast<u32>( mTime / length ), count ) };

            if ( target != step ) {
                replay.Seek( target );
                step = replay.GetStep();
            }

            mIsPlaying = step < count;
        }

        // First, back, play, on, last.
        const ImVec2 button{ ImGui::GetFrameHeight(), ImGui::GetFrameHeight() };

        if ( imgui::widget::IconButton( "##ReplayFirst", ICON_MD_FIRST_PAGE, button ) ) {
            seek( 0 );
        }

        ImGui::SameLine();

        if ( imgui::widget::IconButton( "##ReplayBack", ICON_MD_CHEVRON_LEFT, button ) && step > 0 ) {
            mIsPlaying = false;
            seek( step - 1 );
        }

        ImGui::SameLine();

        if ( imgui::widget::IconButton( "##ReplayPlay", mIsPlaying ? ICON_MD_PAUSE : ICON_MD_PLAY_ARROW, button ) ) {
            mIsPlaying = !mIsPlaying;

            if ( mIsPlaying && step >= count ) {
                seek( 0 );
            }
        }

        ImGui::SameLine();

        if ( imgui::widget::IconButton( "##ReplayOn", ICON_MD_CHEVRON_RIGHT, button ) && step < count ) {
            mIsPlaying = false;
            seek( step + 1 );
        }

        ImGui::SameLine();

        if ( imgui::widget::IconButton( "##ReplayLast", ICON_MD_LAST_PAGE, button ) ) {
            mIsPlaying = false;
            seek( count );
        }

        ImGui::SameLine();
        ImGui::TextUnformatted( string::Format( "{:.2f} / {:.2f} s", static_cast<f64>( step ) * length, static_cast<f64>( count ) * length ).c_str() );

        auto chosen{ static_cast<int>( step ) };

        if ( ImGui::SliderInt( PropertyLabel( MKT_LOC( "physics_recorder_step" ) ).c_str(), &chosen, 0, static_cast<int>( count ), "%d", ImGuiSliderFlags_AlwaysClamp ) ) {
            mIsPlaying = false;
            seek( static_cast<u32>( chosen ) );
        }

        auto &view{ physics.GetReplayView() };
        DrawSwitchProperty( MKT_LOC( "physics_recorder_contacts" ), view.mContacts );
        DrawSwitchProperty( MKT_LOC( "physics_recorder_queries" ), view.mQueries );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "physics_recorder_queries_help" ).c_str() );

        ImGui::TextDisabled( "%s", string::Format( "{}: {}   {}: {}", MKT_LOC( "physics_recorder_bodies" ), replay.GetBodyCount(), MKT_LOC( "physics_recorder_queries" ), replay.GetQueryCount() ).c_str() );

        if ( const auto diverged{ replay.GetDivergedStep() } ) {
            ImGui::TextColored( imgui::GetColor( imgui::ThemeColor::eWarning ), "%s %u", MKT_LOC( "physics_recorder_diverged" ).c_str(), *diverged );
        }
    }

    auto PhysicsRecorder::Draw( const EditorState &state, physics::PhysicsSceneBridge &physics ) -> void {
        ImGui::SeparatorText( MKT_LOC( "physics_recorder_title" ).c_str() );

        if ( !physics::HasCapabilities( physics.GetCapabilities(), physics::PhysicsCapabilityFlagsBits::Recording ) ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "physics_recorder_unsupported" ).c_str() );
            return;
        }

        if ( !mIsListed ) {
            FindRecordings();
        }

        DrawRecordButton( state, physics );
        DrawRecordings( physics );

        if ( auto *replay{ physics.GetReplay() } ) {
            DrawTimeline( physics, *replay );
        }
    }
}// namespace mikoto::editor
