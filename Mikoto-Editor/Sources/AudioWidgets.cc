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

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <Core/String.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Math/Math.hh>

#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

#include <Application/AudioWidgets.hh>
#include <Application/EditorState.hh>
#include <Application/SceneUndo.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    // Levels change color here.
    static constexpr f32 kLoudDecibels{ -12.0f };
    static constexpr f32 kDistortedDecibels{ 0.0f };

    // A number that is dragged changes by this much with each pixel.
    static constexpr f32 kDragSpeed{ 0.1f };

    // In font sizes.
    static constexpr f32 kFaderGrab{ 1.1f };
    static constexpr f32 kScaleTextSize{ 0.75f };

    // In pixels.
    static constexpr f32 kGap{ 2.0f };

    MKT_NODISCARD static auto GetShare( const f32 decibels ) -> f32 {
        return glm::clamp( ( decibels - kQuietestDecibels ) / ( kLoudestDecibels - kQuietestDecibels ), 0.0f, 1.0f );
    }

    MKT_NODISCARD static auto GetGain( const f32 decibels ) -> f32 {
        return decibels <= kQuietestDecibels ? 0.0f : glm::min( glm::pow( 10.0f, decibels / 20.0f ), audio::AudioSource::GetMaxVolume() );
    }

    auto GetDecibels( const f32 gain ) -> f32 {
        return gain <= 0.0f ? kQuietestDecibels : glm::max( 20.0f * glm::log( gain ) / glm::log( 10.0f ), kQuietestDecibels );
    }

    auto FormatDecibels( const f32 gain ) -> eastl::string {
        const auto decibels{ GetDecibels( gain ) };
        return decibels <= kQuietestDecibels ? MKT_LOC( "audio_silent" ) : string::Format( "{:.1f} dB", decibels );
    }

    template<typename Draw>
    static auto EditDecibels( f32 &gain, Draw &&draw ) -> bool {
        auto decibels{ GetDecibels( gain ) };

        if ( !draw( decibels, decibels <= kQuietestDecibels ? MKT_LOC( "audio_silent" ).c_str() : "%.1f dB" ) ) {
            return false;
        }

        gain = GetGain( decibels );
        return true;
    }

    auto DrawVolume( const cstr id, f32 &gain ) -> bool {
        return EditDecibels( gain, [&]( f32 &decibels, const cstr format ) { return ImGui::SliderFloat( id, &decibels, kQuietestDecibels, kLoudestDecibels, format ); } );
    }

    auto DrawVolumeNumber( const cstr id, f32 &gain ) -> bool {
        return EditDecibels( gain, [&]( f32 &decibels, const cstr format ) { return ImGui::DragFloat( id, &decibels, kDragSpeed, kQuietestDecibels, kLoudestDecibels, format ); } );
    }

    auto DrawVolumeRow( SettingsForm &form, const cstr key, f32 &gain, const cstr helpKey ) -> bool {
        return form.Row( key, gain == 1.0f, helpKey, [&] { return DrawVolume( "##Value", gain ); }, [&] { gain = 1.0f; } );
    }

    auto DrawFader( const cstr id, f32 &gain, const ImVec2 &size ) -> bool {
        static constexpr eastl::array kMarks{ 12.0f, 0.0f, -12.0f, -24.0f, -36.0f, -48.0f };

        const auto fontSize{ ImGui::GetFontSize() };
        const auto markSize{ fontSize * kScaleTextSize };
        const auto markWidth{ markSize * 2.0f };
        const auto grab{ fontSize * kFaderGrab };
        const auto minimum{ ImGui::GetCursorScreenPos() };
        auto decibels{ GetDecibels( gain ) };
        bool isEdited{};

        {
            const imgui::ImGuiScopedStyleVar grabSize{ ImGuiStyleVar_GrabMinSize, grab };
            isEdited = ImGui::VSliderFloat( id, { size.x - markWidth, size.y }, &decibels, kQuietestDecibels, kLoudestDecibels, "", ImGuiSliderFlags_NoInput );
        }

        if ( ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) ) {
            decibels = 0.0f;
            isEdited = true;
        }

        // Each number stands where the middle of the handle is for it.
        for ( const auto mark: kMarks ) {
            const auto y{ std::lerp( minimum.y + size.y - grab * 0.5f - kGap, minimum.y + grab * 0.5f + kGap, GetShare( mark ) ) };
            const auto text{ string::Format( "{:.0f}", mark ) };
            const auto width{ ImGui::CalcTextSize( text.c_str() ).x * kScaleTextSize };
            ImGui::GetWindowDrawList()->AddText( nullptr, markSize, { minimum.x + size.x - width, y - markSize * 0.5f }, ImGui::GetColorU32( ImGuiCol_TextDisabled ), text.c_str() );
        }

        if ( isEdited ) {
            gain = GetGain( decibels );
        }

        ImGui::SameLine( 0.0f, 0.0f );
        ImGui::Dummy( { markWidth, size.y } );
        return isEdited;
    }

    auto DrawLevels( const ImVec2 &minimum, const ImVec2 &maximum, const float2 &levels ) -> void {
        struct Part {
            f32 mEnd{};
            ImU32 mColor{};
        };

        const eastl::array parts{
            Part{ GetShare( kLoudDecibels ), imgui::GetColorU32( imgui::ThemeColor::eSuccess ) },
            Part{ GetShare( kDistortedDecibels ), imgui::GetColorU32( imgui::ThemeColor::eWarning ) },
            Part{ 1.0f, imgui::GetColorU32( imgui::ThemeColor::eError ) },
        };

        auto *draw{ ImGui::GetWindowDrawList() };
        const bool isUpright{ maximum.y - minimum.y > maximum.x - minimum.x };
        const auto across{ isUpright ? maximum.x - minimum.x : maximum.y - minimum.y };
        const auto thickness{ ( across - kGap ) * 0.5f };

        // From one share of the length to another.
        const auto fill{ [&]( const int side, const f32 from, const f32 to, const ImU32 color ) {
            const auto start{ static_cast<f32>( side ) * ( thickness + kGap ) };

            if ( isUpright ) {
                draw->AddRectFilled( { minimum.x + start, std::lerp( maximum.y, minimum.y, to ) }, { minimum.x + start + thickness, std::lerp( maximum.y, minimum.y, from ) }, color );
            }
            else {
                draw->AddRectFilled( { std::lerp( minimum.x, maximum.x, from ), minimum.y + start }, { std::lerp( minimum.x, maximum.x, to ), minimum.y + start + thickness }, color );
            }
        } };

        for ( int side{}; side < 2; ++side ) {
            fill( side, 0.0f, 1.0f, ImGui::GetColorU32( ImGuiCol_FrameBg ) );
            const auto level{ GetShare( GetDecibels( levels[side] ) ) };
            auto from{ 0.0f };

            for ( const auto &part: parts ) {
                if ( level > from ) {
                    fill( side, from, glm::min( level, part.mEnd ), part.mColor );
                }

                from = part.mEnd;
            }
        }
    }

    auto DrawLetterSwitch( const cstr letter, const cstr helpKey, bool &value, const ImVec4 &color, const ImVec2 &size ) -> bool {
        if ( value ) {
            ImGui::PushStyleColor( ImGuiCol_Button, color );
            ImGui::PushStyleColor( ImGuiCol_ButtonHovered, color );
            ImGui::PushStyleColor( ImGuiCol_ButtonActive, color );
            ImGui::PushStyleColor( ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eAccentText ) );
        }

        bool isPressed{};

        {
            const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, ImVec2{} };
            isPressed = ImGui::Button( letter, size );
        }

        if ( value ) {
            ImGui::PopStyleColor( 4 );
        }

        imgui::widget::TooltipText( MKT_LOC( helpKey ) );

        if ( isPressed ) {
            value = !value;
        }

        return isPressed;
    }

    auto DrawTransport( audio::AudioSource *source, const ImVec2 &buttonSize ) -> void {
        const bool isPlaying{ source && source->IsPlaying() };
        ImGui::BeginDisabled( !source );

        if ( imgui::widget::IconButton( "Play", isPlaying ? ICON_MD_PAUSE : ICON_MD_PLAY_ARROW, buttonSize ) ) {
            if ( isPlaying ) {
                source->Pause();
            }
            else {
                source->Play();
            }
        }

        imgui::widget::TooltipText( MKT_LOC( isPlaying ? "audio_mixer_pause" : "audio_mixer_play" ) );
        ImGui::SameLine( 0.0f, kGap );

        if ( imgui::widget::IconButton( "Stop", ICON_MD_STOP, buttonSize ) ) {
            source->Stop();
        }

        imgui::widget::TooltipText( MKT_LOC( "audio_mixer_stop" ) );
        ImGui::EndDisabled();
    }

    // =================================================
    // Routes

    MKT_NODISCARD static auto Accepts( scene::World &world, const AudioRoute &route, const scene::Actor *candidate ) -> bool {
        if ( !candidate ) {
            return false;
        }

        const auto id{ candidate->GetComponent<scene::TagComponent>().GetGuid() };

        if ( id == route.mSelf ) {
            return false;
        }

        if ( candidate->HasComponent<scene::AudioMixerComponent>() ) {
            return route.mMixer == 0 || id == route.mMixer;
        }

        if ( route.mOnlyMixers || !candidate->HasComponent<scene::AudioMixerGroupComponent>() ) {
            return false;
        }

        if ( route.mSelf == 0 ) {
            return true;
        }

        if ( candidate->GetComponent<scene::AudioMixerGroupComponent>().mMixerID != route.mMixer ) {
            return false;
        }

        // It mustn't lead back to where it comes from.
        eastl::vector<u64> visited{};

        while ( candidate && candidate->HasComponent<scene::AudioMixerGroupComponent>() ) {
            const auto next{ candidate->GetComponent<scene::TagComponent>().GetGuid() };

            if ( next == route.mSelf || eastl::find( visited.begin(), visited.end(), next ) != visited.end() ) {
                return false;
            }

            visited.push_back( next );
            candidate = world.FindByID( candidate->GetComponent<scene::AudioMixerGroupComponent>().mOutputID );
        }

        return true;
    }

    auto DrawAudioRoute( EditorState &state, const cstr id, const AudioRoute &route, u64 &output ) -> bool {
        auto &world{ *state.mActiveScene };
        const auto before{ output };
        const cstr nowhereKey{ route.mOnlyMixers ? "audio_none" : route.mMixer != 0 ? "audio_master" : "audio_device" };
        const auto *selected{ world.FindByID( output ) };
        const auto shown{ selected ? selected->GetComponent<scene::TagComponent>().GetTag() : MKT_LOC( output != 0 ? "audio_missing" : nowhereKey ) };

        if ( imgui::widget::BeginDropdown( id, shown.c_str() ) ) {
            if ( ImGui::Selectable( MKT_LOC( nowhereKey ).c_str(), output == 0 ) ) {
                output = 0;
            }

            const auto drawChoices{ [&]( const auto &view ) {
                for ( const auto handle: view ) {
                    const scene::Actor *candidate{ world.FindByHandle( handle ) };

                    if ( !Accepts( world, route, candidate ) ) {
                        continue;
                    }

                    const auto &tag{ candidate->GetComponent<scene::TagComponent>() };
                    ImGui::PushID( as<int>( handle ) );

                    if ( ImGui::Selectable( tag.GetTag().c_str(), candidate == selected ) ) {
                        output = tag.GetGuid() == route.mMixer ? 0 : tag.GetGuid();
                    }

                    ImGui::PopID();
                }
            } };

            drawChoices( world.GetRegistry().view<scene::AudioMixerComponent, scene::TagComponent>() );
            drawChoices( world.GetRegistry().view<scene::AudioMixerGroupComponent, scene::TagComponent>() );
            ImGui::EndCombo();
        }

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "MIKOTO_ENTITY" ) }; payload && payload->DataSize == sizeof( u64 ) ) {
                const auto dropped{ *static_cast<const u64 *>( payload->Data ) };

                if ( Accepts( world, route, world.FindByID( dropped ) ) ) {
                    output = dropped == route.mMixer ? 0 : dropped;
                }
            }

            ImGui::EndDragDropTarget();
        }

        imgui::widget::TooltipText( MKT_LOC( route.mOnlyMixers ? "audio_drop_mixer" : "audio_drop_output" ) );
        return output != before;
    }

    auto CreateAudioGroup( EditorState &state, u64 mixer ) -> void {
        auto &world{ *state.mActiveScene };
        eastl::vector<u64> created{};

        const auto create{ [&]( const cstr nameKey ) -> scene::Actor & {
            auto *actor{ world.CreateActor( scene::ActorCreateInfo{ .mName = MKT_LOC( nameKey ).c_str(), .mEntityType = scene::ActorType::eSound } ) };
            created.push_back( actor->GetComponent<scene::TagComponent>().GetGuid() );
            return *actor;
        } };

        if ( mixer == 0 ) {
            for ( const auto [handle, component, tag]: world.GetRegistry().view<scene::AudioMixerComponent, scene::TagComponent>().each() ) {
                mixer = tag.GetGuid();
                break;
            }
        }

        if ( mixer == 0 ) {
            auto &actor{ create( "audio_mixer_title" ) };
            actor.AddComponent<scene::AudioMixerComponent>();
            mixer = created.front();
        }

        create( "audio_group_name" ).AddComponent<scene::AudioMixerGroupComponent>().mMixerID = mixer;
        RecordCreatedActors( state, MKT_LOC( "audio_new_group" ), created );
    }

}// namespace mikoto::editor
