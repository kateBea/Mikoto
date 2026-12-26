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


// Network and NetworkActor: the script side of MultiplayerSystem.

#include <cmath>

#include <EASTL/algorithm.h>

#include <glm/geometric.hpp>

#include <Multiplayer/LanDiscovery.hh>
#include <Multiplayer/MultiplayerSystem.hh>

#include <Scene/Actor.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/NetworkActorComponent.hh>
#include <Scene/World.hh>

#include <Scripting/Api/ScriptApiBridge.hh>
#include <Scripting/Api/ScriptContext.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    using multiplayer::MultiplayerSystem;

    // Every world has it; the calls only mean something while it plays.
    static auto RequireSystem() -> MultiplayerSystem & {
        auto *system{ MultiplayerSystem::Find( ScriptContext::RequireCurrent() ) };

        if ( system == nullptr ) {
            ThrowScriptError( "the world has no network" );
        }

        return *system;
    }

    static auto RequireFinite( const core::f32 value ) -> core::f32 {
        if ( !std::isfinite( value ) ) {
            ThrowScriptError( "the value has to be a finite number" );
        }

        return value;
    }

    static auto RequireByte( const core::i32 value, const char *problem ) -> core::u8 {
        if ( value < 0 || value > 255 ) {
            ThrowScriptError( problem );
        }

        return static_cast<core::u8>( value );
    }

    static auto RequirePlayer( const core::i32 player ) -> multiplayer::PlayerID {
        return RequireByte( player, "a player is a number from 1 to 254" );
    }

    static auto RequirePort( const core::i32 port ) -> core::u16 {
        if ( port < 1 || port > 65535 ) {
            ThrowScriptError( "a port is a number from 1 to 65535" );
        }

        return static_cast<core::u16>( port );
    }

    static auto RequireServer() -> MultiplayerSystem & {
        auto &system{ RequireSystem() };

        if ( !system.IsServer() ) {
            ThrowScriptError( "only the server can do this" );
        }

        return system;
    }

    static auto FindPlayer( const core::i32 player ) -> const multiplayer::NetworkPlayer * {
        return RequireSystem().GetSession().FindPlayer( RequirePlayer( player ) );
    }

    // ---------------------------------------------------------------- This machine

    auto Network::GetRole() -> NetworkRole {
        switch ( RequireSystem().GetRole() ) {
            case multiplayer::NetworkRole::eClient: return NetworkRole::eClient;
            case multiplayer::NetworkRole::eHost: return NetworkRole::eHost;
            case multiplayer::NetworkRole::eServer: return NetworkRole::eServer;
            default: return NetworkRole::eOffline;
        }
    }

    auto Network::GetIsServer() -> bool {
        return RequireSystem().IsServer();
    }

    auto Network::GetIsOnline() -> bool {
        return RequireSystem().GetRole() != multiplayer::NetworkRole::eOffline;
    }

    auto Network::GetIsJoining() -> bool {
        return RequireSystem().IsJoining();
    }

    auto Network::GetLocalPlayer() -> core::i32 {
        return RequireSystem().GetLocalPlayer();
    }

    auto Network::GetLocalName() -> eastl::string {
        return RequireSystem().GetName();
    }

    auto Network::SetLocalName( const eastl::string_view value ) -> void {
        RequireSystem().SetName( value );
    }

    auto Network::GetLoginToken() -> eastl::string {
        return RequireSystem().GetLogin();
    }

    auto Network::SetLoginToken( const eastl::string_view value ) -> void {
        RequireSystem().SetLogin( value );
    }

    auto Network::GetRequiresLogin() -> bool {
        return RequireSystem().NeedsLogin();
    }

    auto Network::SetRequiresLogin( const bool value ) -> void {
        RequireSystem().SetNeedsLogin( value );
    }

    // ---------------------------------------------------------------- What the next Host uses

    template<typename Change>
    static auto ChangeSettings( Change &&change ) -> void {
        auto &system{ RequireSystem() };
        auto settings{ system.GetSettings() };
        change( settings );
        system.SetSettings( settings );
    }

    static auto RequirePositive( const core::i32 value ) -> core::u32 {
        if ( value < 1 ) {
            ThrowScriptError( "the value has to be 1 or more" );
        }

        return static_cast<core::u32>( value );
    }

    auto Network::GetMostPlayers() -> core::i32 {
        return static_cast<core::i32>( RequireSystem().GetSettings().mMostPlayers );
    }

    auto Network::SetMostPlayers( const core::i32 value ) -> void {
        const auto most{ RequirePositive( value ) };
        ChangeSettings( [&]( multiplayer::NetworkSettings &settings ) { settings.mMostPlayers = most; } );
    }

    auto Network::GetSendRate() -> core::i32 {
        return static_cast<core::i32>( RequireSystem().GetSettings().mSendRate );
    }

    auto Network::SetSendRate( const core::i32 value ) -> void {
        const auto rate{ RequirePositive( value ) };
        ChangeSettings( [&]( multiplayer::NetworkSettings &settings ) { settings.mSendRate = rate; } );
    }

    auto Network::GetInterpolationDelay() -> core::f32 {
        return RequireSystem().GetSettings().mInterpolationDelay;
    }

    auto Network::SetInterpolationDelay( const core::f32 value ) -> void {
        const auto delay{ eastl::clamp( RequireFinite( value ), 0.0f, 1.0f ) };
        ChangeSettings( [&]( multiplayer::NetworkSettings &settings ) { settings.mInterpolationDelay = delay; } );
    }

    auto Network::GetBytesPerSecond() -> core::i32 {
        return static_cast<core::i32>( RequireSystem().GetSettings().mBytesPerSecond );
    }

    auto Network::SetBytesPerSecond( const core::i32 value ) -> void {
        const auto bytes{ RequirePositive( value ) };
        ChangeSettings( [&]( multiplayer::NetworkSettings &settings ) { settings.mBytesPerSecond = bytes; } );
    }

    // ---------------------------------------------------------------- Games

    auto Network::Host( const core::i32 port ) -> bool {
        return RequireSystem().Host( RequirePort( port ), true );
    }

    auto Network::StartServer( const core::i32 port ) -> bool {
        return RequireSystem().Host( RequirePort( port ), false );
    }

    auto Network::Connect( const eastl::string_view address ) -> bool {
        return RequireSystem().Connect( address );
    }

    auto Network::Leave() -> void {
        RequireSystem().Leave();
    }

    auto Network::GetCaller() -> core::i32 {
        return RequireSystem().GetCaller();
    }

    auto Network::GetIsReplaying() -> bool {
        return RequireSystem().IsReplaying();
    }

    auto Network::GetIsEveryoneReady() -> bool {
        return RequireSystem().IsEveryoneReady();
    }

    // ---------------------------------------------------------------- Players

    auto Network::GetPlayerCount() -> core::i32 {
        const auto &system{ RequireSystem() };
        return system.GetRole() == multiplayer::NetworkRole::eOffline ? 1 : static_cast<core::i32>( system.GetSession().GetPlayers().size() );
    }

    auto Network::GetPlayer( const core::i32 index ) -> core::i32 {
        const auto &system{ RequireSystem() };

        if ( system.GetRole() == multiplayer::NetworkRole::eOffline ) {
            return index == 0 ? multiplayer::kHostPlayer : multiplayer::kNobody;
        }

        const auto &players{ system.GetSession().GetPlayers() };
        return index >= 0 && static_cast<core::usize>( index ) < players.size() ? players[static_cast<core::usize>( index )].mId : multiplayer::kNobody;
    }

    auto Network::GetPlayerName( const core::i32 player ) -> eastl::string {
        const auto &system{ RequireSystem() };

        if ( system.GetRole() == multiplayer::NetworkRole::eOffline ) {
            return player == multiplayer::kHostPlayer ? system.GetName() : eastl::string{};
        }

        const auto *found{ FindPlayer( player ) };
        return found ? found->mName : eastl::string{};
    }

    auto Network::GetPlayerLogin( const core::i32 player ) -> eastl::string {
        const auto *found{ FindPlayer( player ) };
        return found ? found->mLogin : eastl::string{};
    }

    auto Network::GetPlayerRoundTrip( const core::i32 player ) -> core::f32 {
        return RequireSystem().GetSession().GetStatistics( RequirePlayer( player ) ).mRoundTrip;
    }

    auto Network::IsPlayerReady( const core::i32 player ) -> bool {
        const auto *found{ FindPlayer( player ) };
        return found && found->mIsReady;
    }

    auto Network::AcceptPlayer( const core::i32 player ) -> void {
        RequireServer().AcceptPlayer( RequirePlayer( player ) );
    }

    auto Network::Kick( const core::i32 player, const eastl::string_view reason ) -> void {
        RequireServer().Kick( RequirePlayer( player ), reason );
    }

    auto Network::SetPlayerTeam( const core::i32 player, const core::i32 team ) -> void {
        RequireServer().SetTeam( RequirePlayer( player ), RequireByte( team, "a team is a number from 0 to 255" ) );
    }

    auto Network::GetPlayerTeam( const core::i32 player ) -> core::i32 {
        const auto *found{ FindPlayer( player ) };
        return found ? found->mTeam : 0;
    }

    auto Network::FindPlayerActor( const core::i32 player ) -> scene::Actor * {
        auto &world{ ScriptContext::RequireCurrent() };
        const auto owner{ RequirePlayer( player ) };

        for ( auto [entity, network]: world.GetRegistry().view<scene::NetworkActorComponent>().each() ) {
            if ( network.mOwner == owner && owner != multiplayer::kNobody ) {
                return world.FindByHandle( entity );
            }
        }

        return nullptr;
    }

    // ---------------------------------------------------------------- Shots

    auto Network::Raycast( const core::float3 &origin, const core::float3 &direction, abi::RaycastHit &hit, const core::f32 maxDistance, scene::Actor *ignored, const core::i32 layerMask ) -> bool {
        const auto length{ glm::length( direction ) };

        if ( length <= 0.0f || maxDistance <= 0.0f ) {
            return false;
        }

        const auto found{ RequireSystem().Cast( {
            .mOrigin = core::double3{ origin },
            .mDirection = direction / length * maxDistance,
            .mIgnored = ignored ? ScriptContext::GetActorId( *ignored ) : 0,
            .mLayers = static_cast<core::u32>( layerMask ),
        } ) };

        if ( !found ) {
            return false;
        }

        ToAbi( core::float3{ found->mPosition }, hit.mPoint );
        ToAbi( found->mNormal, hit.mNormal );
        hit.mDistance = found->mFraction * maxDistance;
        hit.mActor = MakeRef( ScriptContext::RequireCurrent().FindByID( found->mActor ) );
        return true;
    }

    // ---------------------------------------------------------------- The local network

    auto Network::GetAnnouncedName() -> eastl::string {
        return RequireSystem().GetAnnouncedName();
    }

    auto Network::SetAnnouncedName( const eastl::string_view value ) -> void {
        RequireSystem().SetAnnouncedName( value );
    }

    auto Network::SearchGames() -> void {
        RequireSystem().SearchGames();
    }

    auto Network::GetGameCount() -> core::i32 {
        return static_cast<core::i32>( RequireSystem().GetFoundGames().size() );
    }

    static auto RequireGame( const core::i32 index ) -> const multiplayer::FoundGame & {
        const auto &games{ RequireSystem().GetFoundGames() };

        if ( index < 0 || static_cast<core::usize>( index ) >= games.size() ) {
            ThrowScriptError( "there is no game with this index; see Network.GameCount" );
        }

        return games[static_cast<core::usize>( index )];
    }

    auto Network::GetGameName( const core::i32 index ) -> eastl::string {
        return RequireGame( index ).mName;
    }

    auto Network::GetGameAddress( const core::i32 index ) -> eastl::string {
        return RequireGame( index ).mAddress;
    }

    auto Network::GetGamePlayers( const core::i32 index ) -> core::i32 {
        return static_cast<core::i32>( RequireGame( index ).mPlayers );
    }

    // ---------------------------------------------------------------- NetworkActor

    static auto RequireNetworkActor( scene::Actor &self ) -> scene::NetworkActorComponent & {
        if ( !self.HasComponent<scene::NetworkActorComponent>() ) {
            ThrowScriptError( "the actor has no NetworkActor" );
        }

        return self.GetComponent<scene::NetworkActorComponent>();
    }

    auto NetworkActor::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::NetworkActorComponent>();
    }

    auto NetworkActor::GetOwner( scene::Actor &self ) -> core::i32 {
        return RequireNetworkActor( self ).mOwner;
    }

    auto NetworkActor::SetOwner( scene::Actor &self, const core::i32 value ) -> void {
        ( void )RequireServer();
        RequireNetworkActor( self ).mOwner = RequirePlayer( value );
    }

    auto NetworkActor::GetIsOwner( scene::Actor &self ) -> bool {
        const auto &system{ RequireSystem() };
        const auto owner{ RequireNetworkActor( self ).mOwner };
        return owner != multiplayer::kNobody ? owner == system.GetLocalPlayer() : system.IsServer();
    }

    auto NetworkActor::GetTeam( scene::Actor &self ) -> core::i32 {
        return RequireNetworkActor( self ).mTeam;
    }

    auto NetworkActor::SetTeam( scene::Actor &self, const core::i32 value ) -> void {
        ( void )RequireServer();
        RequireNetworkActor( self ).mTeam = RequireByte( value, "a team is a number from 0 to 255" );
    }

    auto NetworkActor::GetRange( scene::Actor &self ) -> core::f32 {
        return RequireNetworkActor( self ).mRange;
    }

    auto NetworkActor::SetRange( scene::Actor &self, const core::f32 value ) -> void {
        RequireNetworkActor( self ).mRange = eastl::max( RequireFinite( value ), 0.0f );
    }

    auto NetworkActor::GetPriority( scene::Actor &self ) -> core::f32 {
        return RequireNetworkActor( self ).mPriority;
    }

    auto NetworkActor::SetPriority( scene::Actor &self, const core::f32 value ) -> void {
        RequireNetworkActor( self ).mPriority = eastl::max( RequireFinite( value ), 0.0f );
    }

    // ---------------------------------------------------------------- Calls of behaviours

    auto Behaviour::SendServerCall( scene::Actor &self, const core::u64 instance, const eastl::string_view method, const eastl::string_view arguments ) -> void {
        RequireSystem().CallServer( ScriptContext::GetActorId( self ), instance, method, arguments );
    }

    auto Behaviour::SendClientCall( scene::Actor &self, const core::u64 instance, const core::i32 player, const eastl::string_view method, const eastl::string_view arguments ) -> void {
        RequireSystem().CallClients( RequirePlayer( player ), ScriptContext::GetActorId( self ), instance, method, arguments );
    }

}// namespace mikoto::scripting::api
