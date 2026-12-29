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
#include <EASTL/array.h>
#include <EASTL/sort.h>

#include <Audio/AudioService.hh>
#include <Audio/AudioSource.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Math/Math.hh>

#include <Scene/Component.hh>
#include <Scene/Components/AudioRuntime.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

#include <Application/AudioWidgets.hh>
#include <Application/EditorState.hh>

#include <Panels/AudioMixerPanel.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    // In font sizes.
    static constexpr f32 kStripWidth{ 7.2f };
    static constexpr f32 kStripPadding{ 0.6f };
    static constexpr f32 kStripRounding{ 0.4f };
    static constexpr f32 kShortestFader{ 6.0f };
    static constexpr f32 kFaderWidth{ 3.0f };
    static constexpr f32 kLevelsWidth{ 1.1f };
    static constexpr f32 kBankGap{ 1.2f };
    static constexpr f32 kDotRadius{ 0.25f };
    static constexpr f32 kPadding{ 0.6f };
    static constexpr f32 kSearchWidth{ 14.0f };

    // In pixels.
    static constexpr f32 kGap{ 4.0f };
    static constexpr f32 kOutline{ 2.0f };

    /** A strip or a row: a copy of the values, to edit and write back. */
    struct AudioMixerPanel::Channel {
        ChannelKind mKind{};
        u64 mID{}; /**< the actor; none for the device */
        eastl::string mName{};

        f32 mVolume{ 1.0f };
        bool mIsMuted{};
        bool mIsSpatial{};
        u64 mOutput{};
        u64 mMixer{}; /**< of a group */

        float2 mLevels{};
        audio::AudioSourceHandle mSource{}; /**< empty for a source without a clip */

        MKT_NODISCARD auto IsPlaying() const -> bool { return mKind != ChannelKind::eSource || ( mSource && mSource->IsPlaying() ); }
        MKT_NODISCARD auto CanPlay() const -> bool { return mKind != ChannelKind::eSource || ( mSource && mSource->IsReady() ); }
    };

    AudioMixerPanel::AudioMixerPanel( const AudioMixerPanelCreateInfo &info )
        : Panel{ "Audio Mixer", "Audio Mixer", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        mPanelIsVisible = false;
    }

    auto AudioMixerPanel::OnRender( f32 ) -> void {
        MKT_BEGIN_PROFILER();

        if ( const auto requested{ mState->mOpen.mAudioMixer.Take() } ) {
            mRevealed = *requested;
            mPanelIsVisible = true;
            mShowsOnlyPlaying = false;
            mSearch.Clear();
            mState->SelectEntity( mState->mActiveScene ? mState->mActiveScene->FindByID( mRevealed ) : nullptr );
            ImGui::SetNextWindowFocus();
        }

        if ( !mPanelIsVisible ) {
            return;
        }

        ImGui::SetNextWindowSize( { 1100.0f, 560.0f }, ImGuiCond_FirstUseEver );

        // The strips reach the window's edges, and each part has its own padding.
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{} );
        const bool isOpen{ imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) };
        ImGui::PopStyleVar();

        const auto *service{ audio::AudioService::GetPtr() };
        const auto *device{ service ? service->GetDevice() : nullptr };

        if ( isOpen && ( !device || !device->IsInitialized() ) ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "audio_mixer_audio_device_unavailable" ).c_str() );
        }
        else if ( isOpen ) {
            const auto capture{ [this] { return CaptureChannels(); } };
            mUndoGesture.Begin( mState->mUndo, capture );
            auto channels{ CollectChannels() };
            const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ ImGui::GetStyle().ItemSpacing.x, 0.0f } };
            DrawToolbar( channels );

            const auto footer{ ImGui::GetFrameHeight() + ImGui::GetFontSize() * kPadding };
            const auto padding{ ImGui::GetFontSize() * kPadding };
            ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{ padding, padding } );
            const bool isVisible{ ImGui::BeginChild( "Channels", { 0.0f, ImGui::GetContentRegionAvail().y - footer }, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_HorizontalScrollbar ) };
            ImGui::PopStyleVar();

            if ( isVisible ) {
                if ( mView == 0 ) {
                    DrawStrips( channels );
                }
                else {
                    DrawList( channels );
                }
            }

            ImGui::EndChild();
            DrawFooter( channels );
            mUndoGesture.End( mState->mUndo, capture, [this]( ActorSnapshot before, ActorSnapshot after ) {
                mState->mUndo.Push( *mState, MKT_LOC( "undo_audio_mix" ), eastl::make_unique<ActorSnapshotCommand>( eastl::move( before ), eastl::move( after ) ) );
            } );
        }

        ImGui::End();
    }

    // =================================================
    // Channels

    auto AudioMixerPanel::CollectChannels() const -> eastl::vector<Channel> {
        eastl::vector<Channel> channels{};
        const auto *device{ audio::AudioService::Get()->GetDevice() };
        auto *world{ mState->mActiveScene };

        if ( world ) {
            auto &registry{ world->GetRegistry() };

            for ( const auto [entity, source, tag]: registry.view<scene::AudioSourceComponent, scene::TagComponent>().each() ) {
                const auto *voice{ registry.try_get<scene::AudioVoice>( entity ) };
                const auto &settings{ source.GetSettings() };
                auto playing{ voice ? voice->GetSource() : audio::AudioSourceHandle{} };
                channels.push_back( {
                    .mKind = ChannelKind::eSource,
                    .mID = tag.GetGuid(),
                    .mName = tag.GetTag(),
                    .mVolume = settings.mVolume,
                    .mIsMuted = settings.mMuted,
                    .mIsSpatial = settings.mSpatialized,
                    .mOutput = source.mOutputID,
                    .mLevels = playing ? playing->GetLevels() : float2{},
                    .mSource = playing,
                } );
            }

            const auto getMixer{ [&]( const u64 id ) -> audio::AudioMixer * {
                auto *actor{ world->FindByID( id ) };
                return actor && actor->HasComponent<scene::AudioMixerBuses>() ? actor->GetComponent<scene::AudioMixerBuses>().GetMixer( audio::AudioService::Get()->GetDevice() ) : nullptr;
            } };

            for ( const auto [entity, group, tag]: registry.view<scene::AudioMixerGroupComponent, scene::TagComponent>().each() ) {
                const auto *mixer{ getMixer( group.mMixerID ) };
                channels.push_back( {
                    .mKind = ChannelKind::eGroup,
                    .mID = tag.GetGuid(),
                    .mName = tag.GetTag(),
                    .mVolume = group.mVolume,
                    .mIsMuted = group.mMuted,
                    .mOutput = group.mOutputID,
                    .mMixer = group.mMixerID,
                    .mLevels = mixer ? mixer->GetGroupLevels( tag.GetGuid() ) : float2{},
                } );
            }

            for ( const auto [entity, component, tag]: registry.view<scene::AudioMixerComponent, scene::TagComponent>().each() ) {
                const auto *mixer{ getMixer( tag.GetGuid() ) };
                channels.push_back( {
                    .mKind = ChannelKind::eMixer,
                    .mID = tag.GetGuid(),
                    .mName = tag.GetTag(),
                    .mVolume = component.GetVolume(),
                    .mIsMuted = component.IsMuted(),
                    .mLevels = mixer ? mixer->GetLevels() : float2{},
                } );
            }
        }

        // The scene keeps no order of its own.
        eastl::sort( channels.begin(), channels.end(), []( const Channel &left, const Channel &right ) {
            return left.mKind != right.mKind ? left.mKind < right.mKind : left.mName != right.mName ? left.mName < right.mName : left.mID < right.mID;
        } );

        channels.push_back( {
            .mKind = ChannelKind::eDevice,
            .mName = MKT_LOC( "audio_device" ),
            .mVolume = audio::AudioService::Get()->GetDevice()->GetMasterVolume(),
            .mLevels = device->GetLevels(),
        } );
        return channels;
    }

    auto AudioMixerPanel::CaptureChannels() const -> eastl::optional<ActorSnapshot> {
        if ( !mState->mActiveScene ) {
            return eastl::nullopt;
        }

        eastl::vector<u64> ids{};

        for ( const auto [entity, tag]: mState->mActiveScene->GetRegistry().view<scene::TagComponent>().each() ) {
            if ( mState->mActiveScene->GetRegistry().any_of<scene::AudioSourceComponent, scene::AudioMixerGroupComponent, scene::AudioMixerComponent>( entity ) ) {
                ids.push_back( tag.GetGuid() );
            }
        }

        return CaptureActors( *mState->mActiveScene, ids );
    }

    auto AudioMixerPanel::Apply( const Channel &channel ) const -> void {
        if ( channel.mKind == ChannelKind::eDevice ) {
            audio::AudioService::Get()->GetDevice()->SetMasterVolume( channel.mVolume );
            return;
        }

        auto *actor{ mState->mActiveScene->FindByID( channel.mID ) };

        switch ( channel.mKind ) {
            case ChannelKind::eSource: {
                auto &component{ actor->GetComponent<scene::AudioSourceComponent>() };
                auto settings{ component.GetSettings() };
                settings.mVolume = channel.mVolume;
                settings.mMuted = channel.mIsMuted;
                settings.mSpatialized = channel.mIsSpatial;
                component.SetSettings( settings );
                component.mOutputID = channel.mOutput;
                break;
            }

            case ChannelKind::eGroup: {
                auto &component{ actor->GetComponent<scene::AudioMixerGroupComponent>() };
                component.mVolume = channel.mVolume;
                component.mMuted = channel.mIsMuted;
                component.mOutputID = channel.mOutput;
                break;
            }

            case ChannelKind::eMixer: {
                auto &component{ actor->GetComponent<scene::AudioMixerComponent>() };
                component.SetVolume( channel.mVolume );
                component.SetMute( channel.mIsMuted );
                break;
            }

            case ChannelKind::eDevice:
                break;
        }
    }

    auto AudioMixerPanel::IsShown( const Channel &channel ) const -> bool {
        if ( channel.mKind != ChannelKind::eSource ) {
            return true;
        }

        return mSearch.PassFilter( channel.mName.c_str() ) && ( !mShowsOnlyPlaying || channel.IsPlaying() );
    }

    // =================================================
    // Around the channels

    auto AudioMixerPanel::DrawToolbar( const eastl::span<Channel> channels ) -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto padding{ fontSize * kPadding };

        if ( imgui::widget::BeginStrip( "Toolbar", {}, { padding, padding }, ImGuiChildFlags_AutoResizeY ) ) {
            const imgui::ImGuiScopedStyleVar rowPadding{ ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() };
            const eastl::array views{
                imgui::widget::Segment{ .mName = MKT_LOC( "audio_mixer_strips" ).c_str() },
                imgui::widget::Segment{ .mName = MKT_LOC( "audio_mixer_list" ).c_str() },
            };
            ( void )imgui::widget::SegmentedControl( "View", views, mView );
            ImGui::SameLine();
            imgui::widget::SearchFilter( "##Search", mSearch, MKT_LOC( "audio_mixer_find" ), fontSize * kSearchWidth );
            ImGui::SameLine();
            ( void )imgui::widget::ToggleSwitch( "##OnlyPlaying", mShowsOnlyPlaying );
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( MKT_LOC( "audio_mixer_only_playing" ).c_str() );

            // The buttons at the right end, on a line of their own where there isn't room.
            const bool plays{ eastl::any_of( channels.begin(), channels.end(), []( const Channel &channel ) { return channel.mSource && channel.IsPlaying(); } ) };
            auto &service{ *audio::AudioService::GetPtr() };
            const auto &solo{ MKT_LOC( "audio_mixer_solo_off" ) };
            const auto &all{ MKT_LOC( plays ? "audio_mixer_stop_all" : "audio_mixer_play_all" ) };
            const auto &group{ MKT_LOC( "audio_new_group" ) };
            const auto &style{ ImGui::GetStyle() };
            const auto getWidth{ [&]( const eastl::string &name ) { return ImGui::CalcTextSize( name.c_str() ).x + style.FramePadding.x * 2.0f; } };
            const auto width{ getWidth( all ) + style.ItemSpacing.x + getWidth( group ) + ( service.HasSolo() ? getWidth( solo ) + style.ItemSpacing.x : 0.0f ) };
            const auto right{ ImGui::GetContentRegionMax().x };
            const auto start{ ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + style.ItemSpacing.x };

            if ( start + width <= right ) {
                ImGui::SameLine( right - width );
            }
            else {
                ImGui::Dummy( { 0.0f, kGap } );
            }

            if ( service.HasSolo() ) {
                if ( imgui::widget::AccentButton( solo.c_str() ) ) {
                    service.ClearSolo();
                }

                ImGui::SameLine();
            }

            if ( ImGui::Button( all.c_str() ) ) {
                for ( auto &channel: channels ) {
                    if ( channel.mSource && plays ) {
                        channel.mSource->Stop();
                    }
                    else if ( channel.mSource ) {
                        channel.mSource->Play();
                    }
                }
            }

            ImGui::SameLine();
            ImGui::BeginDisabled( !mState->mActiveScene || mState->mRuntimeActive );

            if ( ImGui::Button( group.c_str() ) ) {
                CreateAudioGroup( *mState );
            }

            ImGui::EndDisabled();
        }

        ImGui::EndChild();
    }

    auto AudioMixerPanel::DrawFooter( const eastl::span<const Channel> channels ) -> void {
        const auto padding{ ImGui::GetFontSize() * kPadding };

        if ( imgui::widget::BeginStrip( "Footer", {}, { padding, padding * 0.5f } ) ) {
            const auto isSource{ []( const Channel &channel ) { return channel.mKind == ChannelKind::eSource; } };
            const auto sources{ eastl::count_if( channels.begin(), channels.end(), isSource ) };
            const auto playing{ eastl::count_if( channels.begin(), channels.end(), [&]( const Channel &channel ) { return isSource( channel ) && channel.IsPlaying(); } ) };
            const auto status{ string::Format( fmt::runtime( MKT_LOC( "audio_mixer_status" ).c_str() ), sources, playing ) };
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled( "%s", status.c_str() );

            if ( mState->mRuntimeActive ) {
                const auto &note{ MKT_LOC( "audio_mixer_changes_during_play_affect_the_runtime_scene_copy" ) };
                ImGui::SameLine();
                const auto noteWidth{ ImGui::CalcTextSize( note.c_str() ).x };
                ImGui::SetCursorPosX( glm::max( ImGui::GetCursorPosX() + padding, ImGui::GetContentRegionMax().x - noteWidth - 1.0f ) );
                ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
                imgui::widget::FittedText( note.c_str() );
                ImGui::PopStyleColor();
            }
        }

        ImGui::EndChild();
    }

    // =================================================
    // Parts of a channel

    auto AudioMixerPanel::DrawName( const Channel &channel, const f32 width ) const -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto minimum{ ImGui::GetCursorScreenPos() };
        const auto height{ ImGui::GetFrameHeight() };

        if ( ImGui::InvisibleButton( "Name", { width, height } ) && channel.mID != 0 ) {
            mState->SelectEntity( mState->mActiveScene->FindByID( channel.mID ) );
        }

        const auto next{ ImGui::GetCursorScreenPos() };
        const auto color{ channel.IsPlaying() && channel.CanPlay() ? imgui::GetColorU32( imgui::ThemeColor::eSuccess ) : ImGui::GetColorU32( ImGuiCol_TextDisabled ) };
        ImGui::GetWindowDrawList()->AddCircleFilled( { minimum.x + fontSize * kDotRadius, minimum.y + height * 0.5f }, fontSize * kDotRadius, color );

        // Cut where the strip ends; the whole of it shows on hover.
        const auto start{ minimum.x + fontSize * ( kDotRadius * 2.0f + 0.4f ) };
        const auto end{ minimum.x + width };
        ImGui::RenderTextEllipsis( ImGui::GetWindowDrawList(), { start, minimum.y + ImGui::GetStyle().FramePadding.y }, { end, minimum.y + height }, end, channel.mName.c_str(), nullptr, nullptr );
        imgui::widget::TooltipText( channel.mID == 0 ? MKT_LOC( "audio_mixer_device_master_help" ) : channel.mName );
        ImGui::SetCursorScreenPos( next );
    }

    auto AudioMixerPanel::DrawSwitches( Channel &channel, const f32 width ) const -> bool {
        const bool isSource{ channel.mKind == ChannelKind::eSource };
        const auto count{ isSource ? 3.0f : 2.0f };
        const ImVec2 size{ ( width - kGap * ( count - 1.0f ) ) / count, ImGui::GetFrameHeight() };
        bool isEdited{ DrawLetterSwitch( "M", "audio_mixer_mute", channel.mIsMuted, imgui::GetColor( imgui::ThemeColor::eError ), size ) };
        ImGui::SameLine( 0.0f, kGap );

        // Solo is no value of the scene.
        auto &service{ *audio::AudioService::GetPtr() };

        if ( bool isSoloed{ service.IsSoloed( channel.mID ) }; DrawLetterSwitch( "S", "audio_mixer_solo_help", isSoloed, imgui::GetColor( imgui::ThemeColor::eAccent ), size ) ) {
            service.SetSolo( channel.mID, isSoloed );
        }

        if ( isSource ) {
            ImGui::SameLine( 0.0f, kGap );
            isEdited |= DrawLetterSwitch( "3D", "audio_mixer_use_headphone_hrtf_positioning_off_preserves_stereo_for_music_and", channel.mIsSpatial, imgui::GetColor( imgui::ThemeColor::eInfo ), size );
        }

        return isEdited;
    }

    auto AudioMixerPanel::DrawRoute( Channel &channel ) const -> bool {
        const AudioRoute route{
            .mMixer = channel.mMixer,
            .mSelf = channel.mKind == ChannelKind::eGroup ? channel.mID : 0,
        };
        return DrawAudioRoute( *mState, "##Output", route, channel.mOutput );
    }

    // =================================================
    // Strips

    auto AudioMixerPanel::DrawStrips( const eastl::span<Channel> channels ) -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto titleHeight{ ImGui::GetTextLineHeight() + kGap * 2.0f };
        const auto top{ ImGui::GetCursorPosY() };
        const auto rows{ ImGui::GetFrameHeight() * 5.0f + kGap * 6.0f + fontSize * kStripPadding * 2.0f };
        const ImVec2 size{ fontSize * kStripWidth, glm::max( ImGui::GetContentRegionAvail().y - titleHeight, rows + fontSize * kShortestFader ) };
        const eastl::array bankNames{ "audio_mixer_sources", "audio_groups", "audio_mixer_masters" };
        auto x{ ImGui::GetCursorPosX() };
        auto bank{ bankNames.size() };

        for ( auto &channel: channels ) {
            if ( !IsShown( channel ) ) {
                continue;
            }

            // The mixers and the device share a bank.
            if ( const auto own{ glm::min( static_cast<usize>( channel.mKind ), bankNames.size() - 1 ) }; own != bank ) {
                x += bank == bankNames.size() ? 0.0f : fontSize * kBankGap - kGap;
                bank = own;
                ImGui::SetCursorPos( { x, top } );
                ImGui::TextDisabled( "%s", MKT_LOC( bankNames[own] ).c_str() );
            }

            ImGui::SetCursorPos( { x, top + titleHeight } );
            ImGui::PushID( as<int>( channel.mKind ) );
            ImGui::PushID( reinterpret_cast<const void *>( static_cast<uintptr_t>( channel.mID ) ) );

            // Many of them may lie outside the window.
            if ( ImGui::IsRectVisible( size ) ) {
                DrawStrip( channel, size );
            }
            else {
                ImGui::Dummy( size );
            }

            Reveal( channel );
            ImGui::PopID();
            ImGui::PopID();
            x += size.x + kGap;
        }

        if ( channels.empty() || channels.front().mKind != ChannelKind::eSource ) {
            ImGui::SetCursorPos( { x + fontSize, top + titleHeight } );
            ImGui::TextDisabled( "%s", MKT_LOC( mState->mActiveScene ? "audio_mixer_add_an_audio_component_to_an_entity_to_create_a" : "audio_mixer_open_a_scene_to_mix_its_audio_sources" ).c_str() );
        }
    }

    auto AudioMixerPanel::Reveal( const Channel &channel ) -> void {
        if ( mRevealed != 0 && channel.mID == mRevealed ) {
            ImGui::SetScrollHereX();
            ImGui::SetScrollHereY();
            mRevealed = 0;
        }
    }

    auto AudioMixerPanel::DrawStrip( Channel &channel, const ImVec2 &size ) -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto padding{ fontSize * kStripPadding };
        const auto minimum{ ImGui::GetCursorScreenPos() };
        const ImVec2 maximum{ minimum.x + size.x, minimum.y + size.y };
        const auto &selection{ mState->mSelectedEntityIDs };
        const bool isSelected{ channel.mID != 0 && eastl::find( selection.begin(), selection.end(), channel.mID ) != selection.end() };
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->AddRectFilled( minimum, maximum, ImGui::GetColorU32( ImGuiCol_Button, 0.5f ), fontSize * kStripRounding );

        if ( isSelected ) {
            draw->AddRect( minimum, maximum, imgui::GetColorU32( imgui::ThemeColor::eAccent ), fontSize * kStripRounding, ImDrawFlags_None, kOutline );
        }

        ImGui::SetCursorScreenPos( { minimum.x + padding, minimum.y + padding } );
        ImGui::BeginGroup();
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ kGap, kGap } };
        const auto width{ size.x - padding * 2.0f };
        DrawName( channel, width );
        ImGui::BeginDisabled( !channel.CanPlay() );

        // The fader takes the room that the rows leave, with the levels beside it.
        const auto rows{ ( ImGui::GetFrameHeight() + kGap ) * 5.0f };
        const auto faderHeight{ size.y - padding * 2.0f - rows };
        const auto faderWidth{ fontSize * kFaderWidth };
        const auto levelsWidth{ fontSize * kLevelsWidth };
        ImGui::SetCursorPosX( ImGui::GetCursorPosX() + ( width - faderWidth - kGap * 2.0f - levelsWidth ) * 0.5f );
        bool isEdited{ DrawFader( "##Fader", channel.mVolume, { faderWidth, faderHeight } ) };
        const ImVec2 levels{ ImGui::GetItemRectMax().x + kGap * 2.0f, ImGui::GetItemRectMin().y };
        DrawLevels( levels, { levels.x + levelsWidth, levels.y + faderHeight }, channel.mLevels );

        ImGui::SetNextItemWidth( width );
        isEdited |= DrawVolumeNumber( "##Volume", channel.mVolume );

        if ( channel.mKind != ChannelKind::eDevice ) {
            isEdited |= DrawSwitches( channel, width );
        }

        if ( channel.mKind == ChannelKind::eSource ) {
            DrawTransport( channel.mSource.GetPtr(), { ( width - 2.0f ) * 0.5f, ImGui::GetFrameHeight() } );
        }

        ImGui::EndDisabled();

        if ( channel.mKind == ChannelKind::eSource || channel.mKind == ChannelKind::eGroup ) {
            ImGui::SetNextItemWidth( width );
            isEdited |= DrawRoute( channel );
        }

        ImGui::EndGroup();
        ImGui::SetCursorScreenPos( minimum );
        ImGui::Dummy( size );

        if ( isEdited ) {
            Apply( channel );
        }
    }

    // =================================================
    // The list

    auto AudioMixerPanel::DrawList( const eastl::span<Channel> channels ) -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_CellPadding, ImVec2{ kGap * 2.0f, kGap * 0.75f } };

        if ( !ImGui::BeginTable( "Channels", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_NoSavedSettings ) ) {
            return;
        }

        ImGui::TableSetupColumn( MKT_LOC( "audio_mixer_source" ).c_str(), ImGuiTableColumnFlags_WidthStretch, 3.0f );
        ImGui::TableSetupColumn( MKT_LOC( "audio_mixer_state" ).c_str(), ImGuiTableColumnFlags_WidthFixed, fontSize * 4.5f );
        ImGui::TableSetupColumn( MKT_LOC( "audio_mixer_level" ).c_str(), ImGuiTableColumnFlags_WidthStretch, 4.0f );
        ImGui::TableSetupColumn( "##Switches", ImGuiTableColumnFlags_WidthFixed, fontSize * 7.0f );
        ImGui::TableSetupColumn( MKT_LOC( "audio_output" ).c_str(), ImGuiTableColumnFlags_WidthStretch, 2.0f );
        ImGui::TableSetupColumn( "##Playback", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight() * 2.6f );
        ImGui::TableHeadersRow();

        for ( auto &channel: channels ) {
            if ( IsShown( channel ) ) {
                ImGui::PushID( as<int>( channel.mKind ) );
                ImGui::PushID( reinterpret_cast<const void *>( static_cast<uintptr_t>( channel.mID ) ) );
                DrawListRow( channel );
                Reveal( channel );
                ImGui::PopID();
                ImGui::PopID();
            }
        }

        ImGui::EndTable();
    }

    auto AudioMixerPanel::DrawListRow( Channel &channel ) -> void {
        const bool isSource{ channel.mKind == ChannelKind::eSource };
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        DrawName( channel, ImGui::GetContentRegionAvail().x );
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();

        if ( isSource ) {
            const cstr state{ !channel.CanPlay()           ? "audio_mixer_no_clip"
                              : channel.IsPlaying()        ? "audio_mixer_playing"
                              : channel.mSource->IsPaused() ? "audio_mixer_paused"
                                                            : "audio_mixer_stopped" };
            ImGui::TextDisabled( "%s", MKT_LOC( state ).c_str() );
        }

        // How loud it is lies under the slider.
        ImGui::TableNextColumn();
        ImGui::BeginDisabled( !channel.CanPlay() );
        ImGui::SetNextItemWidth( -1.0f );
        bool isEdited{ DrawVolume( "##Volume", channel.mVolume ) };
        const auto minimum{ ImGui::GetItemRectMin() };
        const auto maximum{ ImGui::GetItemRectMax() };
        DrawLevels( { minimum.x, maximum.y }, { maximum.x, maximum.y + kGap * 1.5f }, channel.mLevels );
        ImGui::Dummy( { 1.0f, kGap * 1.5f } );
        ImGui::TableNextColumn();

        if ( channel.mKind != ChannelKind::eDevice ) {
            isEdited |= DrawSwitches( channel, isSource ? ImGui::GetContentRegionAvail().x : ( ImGui::GetContentRegionAvail().x - kGap * 2.0f ) * 2.0f / 3.0f + kGap );
        }

        ImGui::EndDisabled();
        ImGui::TableNextColumn();

        if ( isSource || channel.mKind == ChannelKind::eGroup ) {
            ImGui::SetNextItemWidth( -1.0f );
            isEdited |= DrawRoute( channel );
        }

        ImGui::TableNextColumn();

        if ( isSource ) {
            DrawTransport( channel.CanPlay() ? channel.mSource.GetPtr() : nullptr, { ImGui::GetFrameHeight() * 1.2f, ImGui::GetFrameHeight() } );
        }

        if ( isEdited ) {
            Apply( channel );
        }
    }

}// namespace mikoto::editor
