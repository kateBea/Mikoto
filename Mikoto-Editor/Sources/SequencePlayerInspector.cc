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

#include <imgui.h>

#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/SequencePlayerInspector.hh>
#include <Core/String.hh>
#include <Filesystem/FileSystem.hh>
#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <Panels/HierarchyPanel.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Sequencer/SequenceDocument.hh>
#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using namespace mikoto::sequencer;

    static constexpr float2 kSpeedBounds{ 0.0f, 4.0f };

    // The file, which can be chosen, dropped, opened and taken out.
    static auto DrawFile( EditorState &state, filesystem::Path &path ) -> bool {
        const ImVec2 icon{ ImGui::GetFrameHeight(), ImGui::GetFrameHeight() };
        auto changed{ false };
        NextProperty( MKT_LOC( "seq_whole" ) );
        const auto label{ path.IsEmpty() ? MKT_LOC( "seq_choose_file" ) : eastl::string{ path.GetFilename() } };

        if ( ImGui::Button( string::Format( "{}###Sequence", label ).c_str(), { ImGui::GetContentRegionAvail().x - 2.0f * icon.x - 4.0f, 0.0f } ) ) {
            if ( const auto chosen{ filesystem::OpenFileDialog( { { MKT_LOC( "seq_whole" ).c_str(), SequenceDocument::kExtension + 1 } } ) }; !chosen.IsEmpty() ) {
                path = chosen;
                changed = true;
            }
        }

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( kSequenceDragPayload ) } ) {
                path = filesystem::Path{ static_cast<const char *>( payload->Data ) };
                changed = true;
            }

            ImGui::EndDragDropTarget();
        }

        ImGui::BeginDisabled( path.IsEmpty() );
        ImGui::SameLine( 0.0f, 2.0f );

        if ( imgui::widget::IconButton( "##OpenSequence", ICON_MD_OPEN_IN_NEW, icon ) ) {
            state.mOpen.mSequence.Request( scripting::ProjectScripts::Resolve( path ) );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "seq_open_help" ).c_str() );
        ImGui::SameLine( 0.0f, 2.0f );

        if ( imgui::widget::IconButton( "##ClearSequence", ICON_MD_CLOSE, icon ) ) {
            path = {};
            changed = true;
        }

        ImGui::EndDisabled();
        return changed;
    }

    // Who takes each part. The file's own actor does unless another one is dropped here.
    static auto DrawRoles( const EditorState &state, scene::SequencePlayerComponent &player, const SequenceDocument &document ) -> bool {
        const ImVec2 icon{ ImGui::GetFrameHeight(), ImGui::GetFrameHeight() };
        auto changed{ false };

        for ( const auto &binding: document.mBindings ) {
            if ( binding.IsSpawned() ) {
                continue;
            }

            ImGui::PushID( static_cast<i32>( binding.mID ) );
            const auto role{ eastl::find_if( player.mBindings.begin(), player.mBindings.end(), [&binding]( const scene::SequenceRole &candidate ) { return candidate.mName == binding.mName; } ) };
            const auto replaced{ role != player.mBindings.end() };
            const auto *actor{ state.mActiveScene ? state.mActiveScene->FindByID( replaced ? role->mActor : binding.mActor ) : nullptr };
            const auto name{ actor ? actor->GetComponent<scene::TagComponent>().GetTag() : MKT_LOC( "seq_actor_missing" ) };
            NextProperty( binding.mName, MKT_LOC( "seq_role_drop_help" ) );
            ImGui::Button( string::Format( "{}###Role", name ).c_str(), { ImGui::GetContentRegionAvail().x - icon.x - 2.0f, 0.0f } );

            if ( ImGui::BeginDragDropTarget() ) {
                if ( const auto *payload{ ImGui::AcceptDragDropPayload( kEntityDragPayload ) }; payload && payload->DataSize == sizeof( u64 ) ) {
                    const auto id{ *static_cast<const u64 *>( payload->Data ) };

                    if ( replaced ) {
                        role->mActor = id;
                    }
                    else {
                        player.mBindings.push_back( { .mName = binding.mName, .mActor = id } );
                    }

                    changed = true;
                }

                ImGui::EndDragDropTarget();
            }

            ImGui::SameLine( 0.0f, 2.0f );
            ImGui::BeginDisabled( !replaced || changed );

            if ( imgui::widget::IconButton( "##ClearRole", ICON_MD_CLOSE, icon ) ) {
                player.mBindings.erase( role );
                changed = true;
            }

            ImGui::EndDisabled();
            ImGui::PopID();
        }

        return changed;
    }

    auto DrawSequencePlayer( EditorState &state, scene::SequencePlayerComponent &player ) -> bool {
        auto changed{ false };

        if ( !BeginPropertyTable( "SequencePlayer" ) ) {
            return false;
        }

        changed |= DrawFile( state, player.mSequence );
        changed |= DrawSwitchRow( "seq_play_on_start", player.mPlayOnStart );
        changed |= DrawSwitchRow( "seq_loops", player.mLoops );
        changed |= DrawFloatRow( "seq_speed", player.mSpeed, kSpeedBounds, "%.2f", true );
        changed |= DrawSwitchRow( "seq_disables_input", player.mDisablesInput, "seq_disables_input_help" );

        if ( const auto document{ player.mSequence.IsEmpty() ? nullptr : SequenceDocument::Load( scripting::ProjectScripts::Resolve( player.mSequence ) ) } ) {
            changed |= DrawRoles( state, player, *document );
        }

        ImGui::EndTable();
        return changed;
    }

}// namespace mikoto::editor
