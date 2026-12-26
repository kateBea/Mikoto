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

#include <imgui.h>

#include <Core/String.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Multiplayer/MultiplayerSystem.hh>

#include <Scene/Actor.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>

#include <Panels/NetworkPanel.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using multiplayer::MultiplayerSystem;
    using multiplayer::NetworkRole;

    static constexpr f32 kKilobyte{ 1024.0f };
    static constexpr f32 kMilliseconds{ 1000.0f };
    static constexpr f32 kPercent{ 100.0f };
    static constexpr f32 kPlotLines{ 5.0f };       // of text, as high as the plot is
    static constexpr f64 kMeasureInterval{ 1.0 };  // seconds

    static constexpr ImGuiTableFlags kTableFlags{ ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp };

    NetworkPanel::NetworkPanel( const NetworkPanelCreateInfo& info )
        : Panel{ "Network", "Network", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_LAN, mPanelName );
        mPanelIsVisible = false;
    }

    auto NetworkPanel::FindSystem() -> MultiplayerSystem* {
        const auto& guests{ mState->mPlayGuests };
        mShownPlayer = eastl::min( mShownPlayer, static_cast<u32>( guests.size() ) );

        const auto* world{ mShownPlayer == 0 ? mState->mActiveScene : guests[mShownPlayer - 1]->mWorld.GetPtr() };
        auto* system{ world ? MultiplayerSystem::Find( *world ) : nullptr };
        return system && system->GetRole() != NetworkRole::eOffline ? system : nullptr;
    }

    auto NetworkPanel::OnRender( f32 ) -> void {
        if ( !mPanelIsVisible ) {
            return;
        }

        ImGui::SetNextWindowSize( { 560.0f, 600.0f }, ImGuiCond_FirstUseEver );

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) ) {
            ImGui::End();
            return;
        }

        // Each player has a world of its own, and sees the others through the network.
        if ( !mState->mPlayGuests.empty() ) {
            const auto name{ [&]( const u32 index ) { return string::Format( "{} {}", MKT_LOC( "play_with_player" ), index + 1 ); } };

            if ( ImGui::BeginCombo( PropertyLabel( MKT_LOC( "network_panel_seen_by" ) ).c_str(), name( mShownPlayer ).c_str() ) ) {
                for ( u32 index{}; index <= mState->mPlayGuests.size(); ++index ) {
                    if ( ImGui::Selectable( name( index ).c_str(), index == mShownPlayer ) ) {
                        mShownPlayer = index;
                        mCosts.clear();
                    }
                }

                ImGui::EndCombo();
            }
        }

        if ( auto* system{ FindSystem() } ) {
            DrawPlayers( *system );
            DrawTraffic( *system );
            DrawActors( *system );
        }
        else {
            mCosts.clear();
            ImGui::TextWrapped( "%s", MKT_LOC( "network_panel_offline" ).c_str() );
        }

        ImGui::End();
    }

    auto NetworkPanel::DrawPlayers( MultiplayerSystem& system ) -> void {
        ImGui::SeparatorText( MKT_LOC( "network_panel_players" ).c_str() );

        if ( !ImGui::BeginTable( "##Players", 5, kTableFlags ) ) {
            return;
        }

        for ( const cstr key: { "network_panel_player", "network_panel_round_trip", "network_panel_loss", "network_panel_sent", "network_panel_received" } ) {
            ImGui::TableSetupColumn( MKT_LOC( key ).c_str() );
        }

        ImGui::TableHeadersRow();
        const auto& session{ system.GetSession() };

        for ( const auto& player: session.GetPlayers() ) {
            const bool isHere{ player.mId == session.GetLocalPlayer() };

            // A client knows its own line only, and it is the one to the server.
            const bool hasLine{ system.IsServer() ? !isHere : isHere };
            const auto line{ hasLine ? session.GetStatistics( player.mId ) : network::ConnectionStatistics{} };

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text( "%u  %s", static_cast<u32>( player.mId ), player.mName.c_str() );

            if ( isHere ) {
                ImGui::SameLine();
                ImGui::TextDisabled( "%s", MKT_LOC( "network_panel_here" ).c_str() );
            }
            else if ( !player.mIsReady ) {
                ImGui::SameLine();
                ImGui::TextDisabled( "%s", MKT_LOC( "network_panel_joining" ).c_str() );
            }

            if ( !hasLine ) {
                continue;
            }

            ImGui::TableNextColumn();
            ImGui::Text( "%.0f ms", line.mRoundTrip * kMilliseconds );
            ImGui::TableNextColumn();
            ImGui::Text( "%.1f %%", line.mLoss * kPercent );
            ImGui::TableNextColumn();
            ImGui::Text( "%.1f KB/s", line.mBytesOut / kKilobyte );
            ImGui::TableNextColumn();
            ImGui::Text( "%.1f KB/s", line.mBytesIn / kKilobyte );
        }

        ImGui::EndTable();

        if ( system.IsServer() ) {
            ImGui::Text( MKT_LOC( "network_panel_refused" ).c_str(), static_cast<unsigned long long>( session.GetRefusedCount() ) );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "network_panel_refused_help" ).c_str() );
        }
        else {
            ImGui::Text( MKT_LOC( "network_panel_corrections" ).c_str(), static_cast<unsigned long long>( system.GetCorrectionCount() ) );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "network_panel_corrections_help" ).c_str() );
        }
    }

    auto NetworkPanel::DrawTraffic( const MultiplayerSystem& system ) -> void {
        const auto& traffic{ system.GetTraffic() };
        ImGui::SeparatorText( MKT_LOC( "network_panel_traffic" ).c_str() );

        if ( traffic.empty() ) {
            return;
        }

        const auto rate{ static_cast<f32>( system.GetSession().GetSettings().mSendRate ) / kKilobyte };
        const ImVec2 size{ -FLT_MIN, kPlotLines * ImGui::GetTextLineHeight() };
        const auto plot{ [&]( const cstr key, u32 multiplayer::TrafficSample::*bytes ) {
            eastl::vector<f32> values( traffic.size() );
            f32 most{};
            f32 sum{};

            for ( usize index{}; index < traffic.size(); ++index ) {
                values[index] = static_cast<f32>( traffic[index].*bytes ) * rate;
                most = eastl::max( most, values[index] );
                sum += values[index];
            }

            const auto text{ string::Format( "{}: {:.1f} KB/s, {} {:.1f}", MKT_LOC( key ), sum / static_cast<f32>( values.size() ), MKT_LOC( "network_panel_most" ), most ) };
            ImGui::PushID( key );
            ImGui::PlotLines( "##Traffic", values.data(), static_cast<int>( values.size() ), 0, text.c_str(), 0.0f, eastl::max( most, 1.0f ), size );
            ImGui::PopID();
        } };

        plot( "network_panel_sent", &multiplayer::TrafficSample::mSent );
        plot( "network_panel_received", &multiplayer::TrafficSample::mReceived );
    }

    auto NetworkPanel::MeasureCosts( const eastl::vector<multiplayer::ActorReport>& reports ) -> void {
        const auto now{ ImGui::GetTime() };
        const auto passed{ now - mMeasured };

        if ( passed < kMeasureInterval ) {
            return;
        }

        mMeasured = now;
        ankerl::unordered_dense::map<u32, Cost> costs{};

        for ( const auto& report: reports ) {
            const auto before{ mCosts.find( report.mID ) };
            const auto known{ before != mCosts.end() && report.mBytes >= before->second.mBytes };
            costs[report.mID] = {
                .mBytes = report.mBytes,
                .mPerSecond = known ? static_cast<f32>( static_cast<f64>( report.mBytes - before->second.mBytes ) / passed ) : 0.0f,
            };
        }

        mCosts = eastl::move( costs );
    }

    auto NetworkPanel::DrawActors( MultiplayerSystem& system ) -> void {
        auto reports{ system.GetActorReports() };
        ImGui::SeparatorText( string::Format( "{} ({})", MKT_LOC( "network_panel_actors" ), reports.size() ).c_str() );
        MeasureCosts( reports );

        const auto cost{ [&]( const multiplayer::ActorReport& report ) {
            const auto found{ mCosts.find( report.mID ) };
            return found != mCosts.end() ? found->second.mPerSecond : 0.0f;
        } };
        eastl::sort( reports.begin(), reports.end(), [&]( const auto& a, const auto& b ) {
            return cost( a ) != cost( b ) ? cost( a ) > cost( b ) : a.mID < b.mID;
        } );

        if ( reports.empty() || !ImGui::BeginTable( "##Actors", 4, kTableFlags | ImGuiTableFlags_ScrollY ) ) {
            return;
        }

        ImGui::TableSetupScrollFreeze( 0, 1 );

        for ( const cstr key: { "network_panel_actor", "network_actor_owner", "network_panel_receivers", "network_panel_cost" } ) {
            ImGui::TableSetupColumn( MKT_LOC( key ).c_str() );
        }

        ImGui::TableHeadersRow();
        const auto most{ cost( reports.front() ) };

        for ( const auto& report: reports ) {
            ImGui::PushID( static_cast<int>( report.mID ) );
            DrawActor( system, report, most );
            ImGui::PopID();
        }

        ImGui::EndTable();
    }

    auto NetworkPanel::DrawActor( const MultiplayerSystem& system, const multiplayer::ActorReport& report, const f32 most ) -> void {
        const auto* world{ mShownPlayer == 0 ? mState->mActiveScene : mState->mPlayGuests[mShownPlayer - 1]->mWorld.GetPtr() };
        const auto* actor{ world->FindByID( report.mActor ) };
        const auto* owner{ system.GetSession().FindPlayer( report.mOwner ) };
        const auto found{ mCosts.find( report.mID ) };
        const auto perSecond{ found != mCosts.end() ? found->second.mPerSecond : 0.0f };

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const bool isOpen{ ImGui::TreeNodeEx( "##Actor", ImGuiTreeNodeFlags_SpanAllColumns | ( report.mValueBytes.empty() ? ImGuiTreeNodeFlags_Leaf : ImGuiTreeNodeFlags_OpenOnArrow ),
            "%s", actor ? actor->GetComponent<scene::TagComponent>().GetTag().c_str() : "?" ) };

        // The Hierarchy and the Inspector show the first player's world.
        if ( mShownPlayer == 0 && ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen() ) {
            mState->SelectEntities( { report.mActor } );
        }

        ImGui::TableNextColumn();
        ImGui::TextUnformatted( owner ? owner->mName.c_str() : MKT_LOC( "network_server" ).c_str() );
        ImGui::TableNextColumn();
        ImGui::Text( "%u", report.mPlayers );
        ImGui::TableNextColumn();
        ImGui::ProgressBar( most > 0.0f ? perSecond / most : 0.0f, { -FLT_MIN, ImGui::GetTextLineHeight() }, string::Format( "{:.2f} KB/s", perSecond / kKilobyte ).c_str() );

        if ( !isOpen ) {
            return;
        }

        // Since the game began: which of its values that was.
        for ( usize value{}; value < eastl::min( report.mNames.size(), report.mValueBytes.size() ); ++value ) {
            if ( report.mValueBytes[value] == 0 ) {
                continue;
            }

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TreeNodeEx( report.mNames[value].c_str(), ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAllColumns );
            ImGui::TableSetColumnIndex( 3 );
            ImGui::Text( "%.1f KB", static_cast<f32>( report.mValueBytes[value] ) / kKilobyte );
        }

        ImGui::TreePop();
    }

}// namespace mikoto::editor
