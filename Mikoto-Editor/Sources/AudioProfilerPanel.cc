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

#include <fstream>

#include <imgui.h>

#include <Audio/AudioListener.hh>
#include <Audio/AudioService.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Diagnostics/MemoryOwners.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Logging/Logger.hh>

#include <Math/Math.hh>

#include <Scene/Component.hh>
#include <Scene/Components/AudioRuntime.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

#include <Application/AudioWidgets.hh>
#include <Application/EditorState.hh>
#include <Application/SettingsForm.hh>

#include <Panels/AudioProfilerPanel.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    // In seconds.
    static constexpr f32 kHistoryLength{ 30.0f };

    // In decibels: what makes a sound quiet by itself, and what nobody hears.
    static constexpr f32 kMuchQuieter{ -10.0f };

    // In font sizes.
    static constexpr f32 kPadding{ 0.6f };
    static constexpr f32 kDetailsWidth{ 24.0f };
    static constexpr f32 kNarrowWidth{ 58.0f };
    static constexpr f32 kRowHeight{ 2.9f };
    static constexpr f32 kNameWidth{ 11.0f };
    static constexpr f32 kNumberWidth{ 5.0f };
    static constexpr f32 kFactGap{ 2.0f };
    static constexpr f32 kMapHeight{ 15.0f };
    static constexpr f32 kStepBarHeight{ 0.6f };
    static constexpr f32 kDotRadius{ 0.25f };

    AudioProfilerPanel::AudioProfilerPanel( const AudioProfilerPanelCreateInfo &info )
        : Panel{ "Audio Profiler", "Audio Profiler", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        mPanelIsVisible = false;
    }

    auto AudioProfilerPanel::OnRender( const f32 timeStep ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mPanelIsVisible ) {
            Clear();
            return;
        }

        ImGui::SetNextWindowSize( { 1100.0f, 640.0f }, ImGuiCond_FirstUseEver );

        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{} };

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) ) {
            ImGui::End();
            return;
        }

        mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows );
        mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows );

        const auto fontSize{ ImGui::GetFontSize() };
        const ImVec2 inside{ fontSize * kPadding, fontSize * kPadding };

        if ( !mState->mActiveScene ) {
            ImGui::SetCursorPos( { ImGui::GetCursorPosX() + inside.x, ImGui::GetCursorPosY() + inside.y } );
            ImGui::TextDisabled( "%s", MKT_LOC( "audio_profiler_open_a_scene_to_inspect_its_audio_voices" ).c_str() );
            ImGui::End();
            return;
        }

        if ( mWorld != mState->mActiveScene ) {
            Clear();
            mWorld = mState->mActiveScene;
        }

        if ( !mIsPaused ) {
            Record( timeStep );
        }

        DrawFacts();

        // Beside each other, or one below the other where that is too narrow.
        const auto width{ ImGui::GetContentRegionAvail().x };
        const bool isNarrow{ width < fontSize * kNarrowWidth };
        const imgui::ImGuiScopedStyleVar childPadding{ ImGuiStyleVar_WindowPadding, inside };

        if ( ImGui::BeginChild( "Sounds", { isNarrow ? 0.0f : width - fontSize * kDetailsWidth, 0.0f }, ImGuiChildFlags_AlwaysUseWindowPadding ) ) {
            DrawTracks();

            if ( isNarrow ) {
                ImGui::Spacing();
                ImGui::Separator();
                DrawDetails();
            }
        }

        ImGui::EndChild();

        if ( !isNarrow ) {
            ImGui::SameLine( 0.0f, 0.0f );

            if ( imgui::widget::BeginStrip( "Details", {}, inside ) ) {
                DrawDetails();
            }

            ImGui::EndChild();
        }

        ImGui::End();
    }

    // =================================================
    // Recording

    auto AudioProfilerPanel::Clear() -> void {
        mWorld = nullptr;
        mTracks.clear();
        mMapSounds.clear();
        mLoads = {};
        mPeaks = {};
        mPieceTime = 0.0f;
        mClipMemory = 0;
        mIsPaused = false;
    }

    auto AudioProfilerPanel::FindSelected() const -> const Track * {
        const auto found{ eastl::find_if( mTracks.begin(), mTracks.end(), [&]( const Track &track ) { return track.mActorID == mSelected; } ) };
        return found == mTracks.end() ? nullptr : found;
    }

    // All that stands between the clip and the ears, in its order.
    auto AudioProfilerPanel::MeasureTrack( Track &track, const scene::World &world, const entt::entity entity, const audio::AudioSource &source ) const -> void {
        const auto &registry{ world.GetRegistry() };
        auto settings{ source.GetSettings() };
        const auto levels{ source.GetLevels() };

        track.mIsPlaying = source.IsPlaying();
        track.mIsPaused = source.IsPaused();
        track.mIsMuted = source.IsMuted();
        track.mIsSpatial = source.IsSpatialized();
        track.mProgress = source.GetCurrentProgress();
        track.mDuration = source.GetAudioDuration();
        track.mDistance = track.mIsSpatial ? source.GetListenerDistance() : 0.0f;
        track.mLoad = source.GetLoad();
        track.mSteps.clear();

        const auto own{ track.mIsMuted ? 0.0f : settings.mVolume };
        settings.mVolume = 1.0f;
        const auto distance{ track.mIsSpatial ? settings.GetGain( track.mDistance ) : 1.0f };
        const auto measured{ glm::max( levels.x, levels.y ) };

        // It is measured behind its volume and the distance.
        track.mSteps.push_back( { MKT_LOC( "audio_profiler_clip" ), own * distance > 0.0f ? measured / ( own * distance ) : 0.0f } );
        track.mSteps.push_back( { MKT_LOC( "audio_profiler_own_volume" ), own } );

        if ( track.mIsSpatial ) {
            track.mSteps.push_back( { MKT_LOC( "audio_profiler_distance" ), distance } );
        }

        track.mHeard = measured;
        track.mRoute = MKT_LOC( "audio_device" );

        const auto *component{ registry.try_get<scene::AudioSourceComponent>( entity ) };
        auto output{ component ? component->mOutputID : 0 };
        u64 mixer{};

        // A loop of groups can't play, but it could be in a file.
        for ( usize depth{}; output != 0 && depth <= registry.storage<scene::AudioMixerGroupComponent>()->size(); ++depth ) {
            const scene::Actor *actor{ world.FindByID( output ) };

            if ( !actor ) {
                break;
            }

            const auto &name{ actor->GetComponent<scene::TagComponent>().GetTag() };

            if ( depth == 0 ) {
                track.mRoute = name;
            }

            if ( !actor->HasComponent<scene::AudioMixerGroupComponent>() ) {
                mixer = output;
                break;
            }

            const auto &group{ actor->GetComponent<scene::AudioMixerGroupComponent>() };
            track.mSteps.push_back( { name, group.mMuted ? 0.0f : group.mVolume } );
            mixer = group.mMixerID;
            output = group.mOutputID;
        }

        if ( const scene::Actor *actor{ world.FindByID( mixer ) }; actor && actor->HasComponent<scene::AudioMixerComponent>() ) {
            const auto &component{ actor->GetComponent<scene::AudioMixerComponent>() };
            track.mSteps.push_back( { MKT_LOC( "audio_master" ), component.IsMuted() ? 0.0f : component.GetVolume() } );
        }

        track.mSteps.push_back( { MKT_LOC( "audio_device" ), audio::AudioService::Get()->GetDevice()->GetMasterVolume() } );

        for ( usize step{ track.mIsSpatial ? usize{ 3 } : usize{ 2 } }; step < track.mSteps.size(); ++step ) {
            track.mHeard *= track.mSteps[step].mGain;
        }
    }

    auto AudioProfilerPanel::Record( const f32 timeStep ) -> void {
        auto *service{ audio::AudioService::GetPtr() };
        const auto *device{ service ? service->GetDevice() : nullptr };

        if ( !device ) {
            return;
        }

        // The oldest piece makes room for the next one.
        static constexpr f32 kPieceLength{ kHistoryLength / as<f32>( kPieces ) };
        mPieceTime += timeStep;

        const auto advance{ [&]( History &history ) {
            eastl::rotate( history.begin(), history.begin() + 1, history.end() );
            history.back() = 0.0f;
        } };

        if ( mPieceTime >= kPieceLength ) {
            mPieceTime = 0.0f;
            advance( mLoads );
            advance( mPeaks );

            for ( auto &track: mTracks ) {
                advance( track.mLevels );
            }
        }

        const auto raise{ []( History &history, const f32 value ) { history.back() = glm::max( history.back(), value ); } };
        const auto output{ device->GetLevels() };
        raise( mLoads, device->GetLoad() );
        raise( mPeaks, glm::max( output.x, output.y ) );

        const scene::World &world{ *mState->mActiveScene };
        eastl::vector<Track> tracks{};
        eastl::vector<const filesystem::Path *> clips{};
        mClipMemory = 0;

        for ( const auto [entity, tag, voice]: world.GetRegistry().view<scene::TagComponent, scene::AudioVoice>().each() ) {
            const auto source{ voice.GetSource() };

            if ( !source || !source->IsReady() ) {
                continue;
            }

            const auto known{ eastl::find_if( mTracks.begin(), mTracks.end(), [&]( const Track &track ) { return track.mActorID == tag.GetGuid(); } ) };
            auto &track{ tracks.emplace_back( known != mTracks.end() ? eastl::move( *known ) : Track{} ) };
            track.mActorID = tag.GetGuid();
            track.mName = tag.GetTag();
            MeasureTrack( track, world, entity, *source );
            raise( track.mLevels, track.mIsPlaying ? track.mHeard : 0.0f );

            // Sources of one file share it.
            if ( eastl::none_of( clips.begin(), clips.end(), [&]( const filesystem::Path *path ) { return *path == source->GetPath(); } ) ) {
                clips.push_back( &source->GetPath() );
                mClipMemory += source->GetClipMemory();
            }
        }

        eastl::sort( tracks.begin(), tracks.end(), []( const Track &left, const Track &right ) {
            return left.mName != right.mName ? left.mName < right.mName : left.mActorID < right.mActorID;
        } );

        mTracks = eastl::move( tracks );
        mMapSounds = CollectMapSounds( world );

        // The same colors as in the list.
        for ( auto &sound: mMapSounds ) {
            const auto found{ eastl::find_if( mTracks.begin(), mTracks.end(), [&]( const Track &track ) { return track.mActorID == sound.mActorID; } ) };
            sound.mColor = GetSoundColor( as<usize>( found - mTracks.begin() ) );
        }

        if ( !FindSelected() && !mTracks.empty() ) {
            mSelected = mTracks.front().mActorID;
        }
    }

    // =================================================
    // Facts

    auto AudioProfilerPanel::DrawFacts() -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const ImVec2 padding{ fontSize * kPadding, fontSize * kPadding };

        if ( imgui::widget::BeginStrip( "Facts", { 0.0f, 0.0f }, padding, ImGuiChildFlags_AutoResizeY ) ) {
            const auto count{ [&]( const auto &matches ) { return eastl::count_if( mTracks.begin(), mTracks.end(), matches ); } };
            const auto playing{ count( []( const Track &track ) { return track.mIsPlaying; } ) };
            const auto paused{ count( []( const Track &track ) { return track.mIsPaused; } ) };
            const auto spatial{ count( []( const Track &track ) { return track.mIsSpatial; } ) };

            struct Fact {
                eastl::string mValue{};
                cstr mNameKey{};
            };

            const eastl::array facts{
                Fact{ string::Format( "{} / {}", playing, mTracks.size() ), "audio_profiler_fact_playing" },
                Fact{ string::Format( "{}", paused ), "audio_profiler_fact_paused" },
                Fact{ string::Format( "{}", spatial ), "audio_profiler_fact_spatial" },
                Fact{ string::Format( "{:.1f} %", mLoads.back() * 100.0f ), "audio_profiler_fact_load" },
                Fact{ FormatDecibels( *eastl::max_element( mPeaks.begin(), mPeaks.end() ) ), "audio_profiler_fact_loudest" },
                Fact{ FormatMemory( mClipMemory ), "audio_profiler_fact_memory" },
            };

            const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() };
            const auto &pause{ MKT_LOC( mIsPaused ? "audio_profiler_resume" : "audio_profiler_pause" ) };
            const auto &save{ MKT_LOC( "audio_profiler_save" ) };
            const auto &style{ ImGui::GetStyle() };
            const auto buttonsWidth{ ImGui::CalcTextSize( pause.c_str() ).x + ImGui::CalcTextSize( save.c_str() ).x + style.FramePadding.x * 4.0f + style.ItemSpacing.x };
            const auto right{ ImGui::GetContentRegionMax().x };

            // Into the next row where one has no room.
            for ( usize index{}; index < facts.size(); ++index ) {
                const auto &[value, nameKey]{ facts[index] };
                const auto &name{ MKT_LOC( nameKey ) };
                const auto width{ glm::max( ImGui::CalcTextSize( value.c_str() ).x, ImGui::CalcTextSize( name.c_str() ).x ) };

                if ( index > 0 ) {
                    ImGui::SameLine( 0.0f, fontSize * kFactGap );

                    if ( ImGui::GetCursorPosX() + width > right ) {
                        ImGui::NewLine();
                    }
                }

                ImGui::BeginGroup();
                ImGui::PushTextWrapPos( ImGui::GetCursorPosX() + width + 1.0f );
                ImGui::TextUnformatted( value.c_str() );
                ImGui::PopTextWrapPos();
                ImGui::TextDisabled( "%s", name.c_str() );
                ImGui::EndGroup();
            }

            ImGui::SameLine();

            if ( const auto start{ right - buttonsWidth }; ImGui::GetCursorPosX() <= start ) {
                ImGui::SetCursorPosX( start );
            }
            else {
                ImGui::NewLine();
            }

            if ( ImGui::Button( pause.c_str() ) ) {
                mIsPaused = !mIsPaused;
            }

            ImGui::SameLine();
            ImGui::BeginDisabled( mTracks.empty() );

            if ( ImGui::Button( save.c_str() ) ) {
                const auto path{ filesystem::SaveFileDialog( "AudioProfile.csv", { { "CSV", "csv" } } ) };

                if ( !path.IsEmpty() && !SaveReport( path ) ) {
                    MKT_CORE_LOGGER_ERROR( "Audio report {} could not be written", path.GetC_Str() );
                }
            }

            ImGui::EndDisabled();
        }

        ImGui::EndChild();
    }

    // =================================================
    // List

    // Bars from the oldest piece to now, as tall as what they show.
    template<typename GetShare>
    static auto DrawHistory( const eastl::span<const f32> history, const ImVec2 &size, const ImU32 color, GetShare &&getShare ) -> void {
        const auto start{ ImGui::GetCursorScreenPos() };
        const auto step{ size.x / as<f32>( history.size() ) };
        auto *draw{ ImGui::GetWindowDrawList() };
        ImGui::Dummy( size );
        draw->AddRectFilled( start, { start.x + size.x, start.y + size.y }, ImGui::GetColorU32( ImGuiCol_FrameBg ), ImGui::GetStyle().FrameRounding );

        for ( usize index{}; index < history.size(); ++index ) {
            if ( const auto share{ glm::clamp( getShare( history[index] ), 0.0f, 1.0f ) }; share > 0.0f ) {
                const auto x{ start.x + as<f32>( index ) * step };
                draw->AddRectFilled( { x, start.y + size.y * ( 1.0f - share ) }, { x + glm::max( step - 1.0f, 1.0f ), start.y + size.y }, color );
            }
        }
    }

    MKT_NODISCARD static auto GetLoudnessShare( const f32 gain ) -> f32 {
        return 1.0f - GetDecibels( gain ) / kQuietestDecibels;
    }

    // Two lines of a cell: what matters most, and the rest in gray.
    static auto DrawTwoLines( const cstr first, const cstr second ) -> void {
        imgui::widget::FittedText( first );
        ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
        imgui::widget::FittedText( second );
        ImGui::PopStyleColor();
    }

    // Into the middle of a row.
    static auto DrawNumber( const eastl::string &text, const f32 height ) -> void {
        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + ( height - ImGui::GetTextLineHeight() ) * 0.5f );
        ImGui::TextUnformatted( text.c_str() );
    }

    auto AudioProfilerPanel::DrawTrack( const Track &track, const usize index ) -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto height{ fontSize * kRowHeight };
        const auto color{ GetSoundColor( index ) };
        ImGui::PushID( as<int>( index ) );
        ImGui::TableNextRow();
        ImGui::TableNextColumn();

        const auto start{ ImGui::GetCursorPos() };

        if ( ImGui::Selectable( "##Row", track.mActorID == mSelected, ImGuiSelectableFlags_SpanAllColumns, { 0.0f, height } ) ) {
            mSelected = track.mActorID;
        }

        const auto minimum{ ImGui::GetItemRectMin() };
        const auto radius{ fontSize * kDotRadius };
        ImGui::GetWindowDrawList()->AddCircleFilled( { minimum.x + radius * 2.0f, minimum.y + fontSize * 0.85f }, radius, track.mIsPlaying ? ImGui::GetColorU32( color ) : ImGui::GetColorU32( ImGuiCol_TextDisabled ) );

        ImGui::SetCursorPos( { start.x + fontSize, start.y + ( height - ImGui::GetTextLineHeightWithSpacing() - ImGui::GetTextLineHeight() ) * 0.5f } );
        ImGui::BeginGroup();
        DrawTwoLines( track.mName.c_str(), string::Format( "{}, {}", track.mRoute, MKT_LOC( track.mIsSpatial ? "audio_profiler_kind_spatial" : "audio_profiler_kind_stereo" ) ).c_str() );
        ImGui::EndGroup();

        ImGui::TableNextColumn();
        DrawHistory( track.mLevels, { ImGui::GetContentRegionAvail().x, height }, ImGui::GetColorU32( color ), GetLoudnessShare );
        ImGui::TableNextColumn();
        DrawNumber( FormatDecibels( track.mIsPlaying ? track.mHeard : 0.0f ), height );
        ImGui::TableNextColumn();

        if ( track.mIsSpatial ) {
            DrawNumber( string::Format( "{:.1f} m", track.mDistance ), height );
        }

        ImGui::TableNextColumn();
        DrawNumber( string::Format( "{:.2f} %", track.mLoad * 100.0f ), height );
        ImGui::PopID();
    }

    auto AudioProfilerPanel::DrawTracks() -> void {
        if ( mTracks.empty() ) {
            ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
            ImGui::TextWrapped( "%s", MKT_LOC( "audio_mixer_add_an_audio_component_to_an_entity_to_create_a" ).c_str() );
            ImGui::PopStyleColor();
            return;
        }

        const auto fontSize{ ImGui::GetFontSize() };

        if ( !ImGui::BeginTable( "Tracks", 5, ImGuiTableFlags_NoSavedSettings ) ) {
            return;
        }

        ImGui::TableSetupColumn( MKT_LOC( "audio_mixer_source" ).c_str(), ImGuiTableColumnFlags_WidthFixed, fontSize * kNameWidth );
        ImGui::TableSetupColumn( MKT_LOC( "audio_profiler_history" ).c_str(), ImGuiTableColumnFlags_WidthStretch );
        ImGui::TableSetupColumn( MKT_LOC( "audio_profiler_heard" ).c_str(), ImGuiTableColumnFlags_WidthFixed, fontSize * kNumberWidth );
        ImGui::TableSetupColumn( MKT_LOC( "audio_profiler_distance" ).c_str(), ImGuiTableColumnFlags_WidthFixed, fontSize * kNumberWidth );
        ImGui::TableSetupColumn( MKT_LOC( "audio_profiler_load" ).c_str(), ImGuiTableColumnFlags_WidthFixed, fontSize * kNumberWidth );
        ImGui::TableHeadersRow();

        for ( usize index{}; index < mTracks.size(); ++index ) {
            DrawTrack( mTracks[index], index );
        }

        // All of it together, with what else the mix takes.
        const auto height{ fontSize * kRowHeight };
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + ( height - ImGui::GetTextLineHeightWithSpacing() - ImGui::GetTextLineHeight() ) * 0.5f );
        DrawTwoLines( MKT_LOC( "audio_profiler_thread" ).c_str(), MKT_LOC( "audio_profiler_thread_about" ).c_str() );
        imgui::widget::TooltipText( MKT_LOC( "audio_profiler_thread_help" ) );
        ImGui::TableNextColumn();
        DrawHistory( mLoads, { ImGui::GetContentRegionAvail().x, height }, imgui::GetColorU32( imgui::ThemeColor::eAccent ), []( const f32 load ) { return load; } );
        ImGui::TableSetColumnIndex( 4 );
        DrawNumber( string::Format( "{:.1f} %", mLoads.back() * 100.0f ), height );
        ImGui::EndTable();
    }

    // =================================================
    // One sound

    // Each bar starts where the one above ends: to the left it gets quieter, and to the right louder.
    auto AudioProfilerPanel::DrawSteps( const Track &track ) const -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto width{ ImGui::GetContentRegionAvail().x };
        const auto getX{ [&]( const f32 decibels ) { return glm::clamp( ( decibels - kQuietestDecibels ) / ( kLoudestDecibels - kQuietestDecibels ), 0.0f, 1.0f ) * width; } };
        f32 total{};

        // The step that takes the most away stands out.
        const auto quietest{ eastl::min_element( track.mSteps.begin() + 1, track.mSteps.end(), []( const LoudnessStep &left, const LoudnessStep &right ) { return left.mGain < right.mGain; } ) };

        for ( const auto &step: track.mSteps ) {
            const auto text{ FormatDecibels( step.mGain ) };
            ImGui::TextUnformatted( step.mName.c_str() );
            ImGui::SameLine();
            ImGui::SetCursorPosX( ImGui::GetContentRegionMax().x - ImGui::CalcTextSize( text.c_str() ).x );
            ImGui::TextDisabled( "%s", text.c_str() );

            const auto before{ total };
            total += GetDecibels( step.mGain );
            const auto start{ ImGui::GetCursorScreenPos() };
            const auto height{ fontSize * kStepBarHeight };
            const auto from{ getX( glm::min( before, total ) ) };
            const auto to{ glm::max( getX( glm::max( before, total ) ), from + 1.0f ) };
            const bool standsOut{ &step == quietest && step.mGain < 1.0f };
            auto *draw{ ImGui::GetWindowDrawList() };
            draw->AddRectFilled( start, { start.x + width, start.y + height }, ImGui::GetColorU32( ImGuiCol_FrameBg ) );
            draw->AddRectFilled( { start.x + from, start.y }, { start.x + to, start.y + height }, standsOut ? imgui::GetColorU32( imgui::ThemeColor::eAccent ) : ImGui::GetColorU32( ImGuiCol_TextDisabled ) );
            ImGui::Dummy( { width, height } );
        }
    }

    auto AudioProfilerPanel::DrawDetails() -> void {
        const auto *track{ FindSelected() };

        if ( !track ) {
            return;
        }

        imgui::widget::StrongText( track->mName.c_str() );

        // Why it is as loud as it is.
        const auto findReason{ [&]() -> cstr {
            if ( !track->mIsPlaying ) {
                return track->mIsPaused ? "audio_mixer_paused" : "audio_profiler_reason_stopped";
            }

            if ( track->mIsMuted ) {
                return "audio_profiler_reason_muted";
            }

            if ( audio::AudioService::Get()->HasSolo() && track->mHeard <= 0.0f ) {
                return "audio_profiler_reason_solo";
            }

            // Behind the clip itself.
            const auto quietest{ eastl::min_element( track->mSteps.begin() + 1, track->mSteps.end(), []( const LoudnessStep &left, const LoudnessStep &right ) { return left.mGain < right.mGain; } ) };

            if ( GetDecibels( quietest->mGain ) > kMuchQuieter ) {
                return "audio_profiler_reason_fine";
            }

            const auto place{ quietest - track->mSteps.begin() };
            return place == 1 ? "audio_profiler_reason_own" : place == 2 && track->mIsSpatial ? "audio_profiler_reason_far" : "audio_profiler_reason_group";
        } };

        ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
        ImGui::TextWrapped( "%s", MKT_LOC( findReason() ).c_str() );
        ImGui::Text( "%s / %s", FormatSoundTime( track->mProgress ).c_str(), FormatSoundTime( track->mDuration ).c_str() );
        ImGui::PopStyleColor();

        ImGui::Spacing();
        imgui::widget::StrongText( MKT_LOC( "audio_profiler_steps" ).c_str() );
        DrawSteps( *track );

        const auto heard{ FormatDecibels( track->mIsPlaying ? track->mHeard : 0.0f ) };
        imgui::widget::StrongText( MKT_LOC( "audio_profiler_heard" ).c_str() );
        ImGui::SameLine();
        ImGui::SetCursorPosX( ImGui::GetContentRegionMax().x - ImGui::CalcTextSize( heard.c_str() ).x );
        ImGui::TextUnformatted( heard.c_str() );

        // The listener that hears the most sounds; there is hardly ever another one.
        const scene::World &world{ *mState->mActiveScene };
        const audio::AudioListener *listener{};

        for ( const auto [entity, slot]: world.GetRegistry().view<scene::AudioListenerSlot>().each() ) {
            listener = listener ? listener : slot.GetListener();
        }

        if ( listener ) {
            ImGui::Spacing();
            imgui::widget::StrongText( MKT_LOC( "sound_around" ).c_str() );

            if ( const auto pressed{ DrawSoundsAround( "##Around", { ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * kMapHeight }, *listener, mMapSounds, mSelected ) }; pressed != 0 ) {
                mSelected = pressed;
            }
        }

        ImGui::Spacing();
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() };

        if ( ImGui::Button( MKT_LOC( "audio_profiler_select" ).c_str() ) ) {
            mState->SelectEntity( mState->mActiveScene->FindByID( mSelected ) );
        }

        const auto &show{ MKT_LOC( "audio_profiler_show_in_mixer" ) };
        ImGui::SameLine();

        if ( ImGui::GetContentRegionAvail().x < ImGui::CalcTextSize( show.c_str() ).x + ImGui::GetStyle().FramePadding.x * 2.0f ) {
            ImGui::NewLine();
        }

        if ( ImGui::Button( show.c_str() ) ) {
            mState->mOpen.mAudioMixer.Request( mSelected );
        }
    }

    // =================================================
    // Report

    // A row for each source, with its levels in decibels from the oldest to now.
    auto AudioProfilerPanel::SaveReport( const filesystem::Path &path ) const -> bool {
        const auto quote{ []( const eastl::string &text ) {
            eastl::string quoted{ "\"" };

            for ( const auto letter: text ) {
                quoted.append( letter == '"' ? 2 : 1, letter );
            }

            return quoted + "\"";
        } };

        static constexpr f32 kPieceLength{ kHistoryLength / as<f32>( kPieces ) };
        eastl::string text{ "Source,Output,State,Heard (dB),Distance (m),Load (%)" };

        for ( usize piece{}; piece < kPieces; ++piece ) {
            text += string::Format( ",{:.2f} s", ( as<f32>( piece ) + 1.0f - as<f32>( kPieces ) ) * kPieceLength );
        }

        const auto addHistory{ [&]( const History &history, const auto &convert ) {
            for ( const auto value: history ) {
                text += string::Format( ",{:.2f}", convert( value ) );
            }

            text += "\n";
        } };

        text += "\n";

        for ( const auto &track: mTracks ) {
            const cstr state{ track.mIsPlaying ? "Playing" : track.mIsPaused ? "Paused" : "Stopped" };
            text += string::Format( "{},{},{},{:.2f},{:.2f},{:.3f}", quote( track.mName ), quote( track.mRoute ), state, GetDecibels( track.mIsPlaying ? track.mHeard : 0.0f ), track.mDistance, track.mLoad * 100.0f );
            addHistory( track.mLevels, GetDecibels );
        }

        text += string::Format( "Output,,,{:.2f},,", GetDecibels( mPeaks.back() ) );
        addHistory( mPeaks, GetDecibels );
        text += string::Format( "Audio thread (%),,,,,{:.3f}", mLoads.back() * 100.0f );
        addHistory( mLoads, []( const f32 load ) { return load * 100.0f; } );

        std::ofstream file{ path.GetC_Str(), std::ios::binary };
        file.write( text.data(), as<std::streamsize>( text.size() ) );
        return file.good();
    }

}// namespace mikoto::editor
