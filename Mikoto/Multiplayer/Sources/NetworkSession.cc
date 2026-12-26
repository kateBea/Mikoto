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


#include <chrono>

#include <EASTL/algorithm.h>
#include <EASTL/utility.h>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Multiplayer/NetworkSession.hh>

namespace mikoto::multiplayer {

    using namespace mikoto::core;
    using network::ConnectionID;
    using network::DisconnectReason;
    using network::NetworkDelivery;

    /** Goes up whenever messages change, so that two versions of the engine don't misread each other. */
    static constexpr u32 kProtocolVersion{ 1 };

    static constexpr usize kMostNameBytes{ 64 };
    static constexpr usize kMostLoginBytes{ 4096 };
    static constexpr usize kMostPathBytes{ 1024 };

    /** Seconds somebody who has connected gets to say who it is, and the game to decide. */
    static constexpr f64 kHelloSeconds{ 10.0 };

    // A player's calls: this many per second, and as many at once.
    static constexpr f64 kCallsPerSecond{ 60.0 };
    static constexpr f64 kMostCallsAtOnce{ 120.0 };

    /** The first byte of every message. */
    enum class MessageKind : u8 {
        // To the server.
        eHello,
        eSceneReady,
        eClientTick,

        // From the server.
        eWelcome,
        ePlayerJoined,
        ePlayerLeft,
        eScene,
        eReplicationEvent,
        eReplicationState,
        eServerTick,

        // Either way.
        eCall,
    };

    MKT_NODISCARD static constexpr auto ToByte( const MessageKind kind ) -> u8 {
        return static_cast<u8>( kind );
    }

    /** Whether the message is about the scene the game is in: its second byte says which. */
    MKT_NODISCARD static constexpr auto IsOfScene( const MessageKind kind ) -> bool {
        switch ( kind ) {
            case MessageKind::eSceneReady:
            case MessageKind::eClientTick:
            case MessageKind::eReplicationEvent:
            case MessageKind::eReplicationState:
            case MessageKind::eServerTick:
            case MessageKind::eCall:
                return true;

            default:
                return false;
        }
    }

    NetworkSession::NetworkSession( ISessionListener &listener )
        : mListener{ listener } {
    }

    // ---------------------------------------------------------------- Starting and ending

    auto NetworkSession::SetIdentity( const NetworkIdentity &identity ) -> void {
        mIdentity = identity;
    }

    auto NetworkSession::SetNeedsLogin( const bool needsLogin ) -> void {
        mNeedsLogin = needsLogin;
    }

    auto NetworkSession::Host( const u16 port, const NetworkSettings &settings, const bool hasPlayer, const eastl::string_view scene ) -> bool {
        MKT_BEGIN_PROFILER();

        if ( mIsReceiving ) {
            return false;
        }

        Leave();

        // One more than there are places: the last one is told that the game is full.
        const auto places{ eastl::clamp( settings.mMostPlayers, 1u, 254u ) };

        if ( !mTransport.Initialize() || ( port != 0 && !mTransport.Listen( port, places + 1 ) ) ) {
            mTransport.Shutdown();
            return false;
        }

        mSettings = settings;
        mSettings.mMostPlayers = places;
        mRole = hasPlayer ? NetworkRole::eHost : NetworkRole::eServer;
        mScene = scene;
        ++mSceneNumber;

        if ( hasPlayer ) {
            mLocalPlayer = kHostPlayer;
            mPlayers.push_back( {
                .mId = kHostPlayer,
                .mName = mIdentity.mName,
            } );
            mListener.OnPlayerJoined( kHostPlayer );
        }

        return true;
    }

    auto NetworkSession::Connect( const eastl::string_view address ) -> bool {
        MKT_BEGIN_PROFILER();

        if ( mIsReceiving ) {
            return false;
        }

        Leave();

        if ( address.empty() || !mTransport.Initialize() ) {
            return false;
        }

        mRole = NetworkRole::eClient;

        // A name can take the network seconds to find.
        mAddress = std::async( std::launch::async, [text = eastl::string{ address }] { return network::NetworkTransport::FindAddress( text, kDefaultNetworkPort ); } );
        return true;
    }

    auto NetworkSession::ConnectLocally( NetworkSession &server, const bool usesSockets ) -> bool {
        MKT_BEGIN_PROFILER();

        Leave();

        if ( !server.IsServer() || !mTransport.Initialize() ) {
            return false;
        }

        const auto [mine, theirs]{ network::NetworkTransport::ConnectLocally( mTransport, server.mTransport, usesSockets ) };

        if ( mine == network::kNoConnection ) {
            mTransport.Shutdown();
            return false;
        }

        mRole = NetworkRole::eClient;
        mServer = mine;
        server.mStrangers.push_back( {
            .mConnection = theirs,
            .mSince = server.mNow,
        } );
        SayHello();
        return true;
    }

    auto NetworkSession::Leave() -> void {
        if ( mRole == NetworkRole::eOffline ) {
            return;
        }

        if ( mIsReceiving ) {
            mIsClosing = true;
        }
        else {
            mTransport.Shutdown();
        }

        mRole = NetworkRole::eOffline;
        mLocalPlayer = kNobody;
        mServer = network::kNoConnection;
        mPlayers.clear();
        mStrangers.clear();
        mCallBudgets.clear();
        mScene.clear();
    }

    auto NetworkSession::End( const DisconnectReason reason, const eastl::string_view text ) -> void {
        const eastl::string message{ text };
        Leave();
        mListener.OnEnded( reason, message );
    }

    // ---------------------------------------------------------------- What arrives

    auto NetworkSession::Update( const f64 now ) -> void {
        MKT_BEGIN_PROFILER();

        mNow = now;

        // The search for a name that isn't wanted anymore is waited for here, not where the game leaves.
        if ( mAddress.valid() && mAddress.wait_for( std::chrono::seconds{} ) == std::future_status::ready ) {
            const auto address{ mAddress.get() };

            if ( mRole == NetworkRole::eClient && mServer == network::kNoConnection ) {
                mServer = address ? mTransport.Connect( *address ) : network::kNoConnection;

                if ( mServer == network::kNoConnection ) {
                    End( DisconnectReason::eUnreachable, "The address was not found." );
                    return;
                }
            }
        }

        if ( mRole == NetworkRole::eOffline ) {
            return;
        }

        mTransport.Update();
        mIsReceiving = true;
        HandleEvents();
        mTransport.Receive( [this]( const network::NetworkMessage &message ) {
            if ( mRole != NetworkRole::eOffline ) {
                HandleMessage( message );
            }
        } );
        mIsReceiving = false;

        if ( eastl::exchange( mIsClosing, false ) ) {
            mTransport.Shutdown();
            return;
        }

        // Those who never say who they are.
        for ( usize index{}; index < mStrangers.size(); ) {
            if ( mNow - mStrangers[index].mSince < kHelloSeconds ) {
                ++index;
                continue;
            }

            mTransport.Disconnect( mStrangers[index].mConnection, DisconnectReason::eRefused, "No greeting." );
            mStrangers.erase( mStrangers.begin() + index );
        }
    }

    auto NetworkSession::HandleEvents() -> void {
        for ( const auto &event: mTransport.TakeEvents() ) {
            if ( mRole == NetworkRole::eOffline ) {
                return;
            }

            if ( !IsServer() ) {
                if ( event.mConnection != mServer ) {
                    continue;
                }

                if ( event.mIsOpen ) {
                    SayHello();
                }
                else {
                    End( event.mReason, event.mText );
                }

                continue;
            }

            if ( event.mIsOpen ) {
                mStrangers.push_back( {
                    .mConnection = event.mConnection,
                    .mSince = mNow,
                } );
                continue;
            }

            eastl::erase_if( mStrangers, [&]( const Stranger &stranger ) { return stranger.mConnection == event.mConnection; } );

            if ( const auto *player{ FindByConnection( event.mConnection ) } ) {
                RemovePlayer( player->mId );
            }
        }
    }

    auto NetworkSession::HandleMessage( const network::NetworkMessage &message ) -> void {
        ByteReader reader{ message.mBytes };
        const auto kind{ reader.ReadByte() };
        mReceivedBytes += message.mBytes.size();

        if ( IsOfScene( static_cast<MessageKind>( kind ) ) && reader.ReadByte() != mSceneNumber ) {
            // On its way since before the scene changed.
            return;
        }

        if ( IsServer() ) {
            HandleFromClient( message.mConnection, kind, reader );
        }
        else {
            HandleFromServer( kind, reader );
        }

        mRefused += reader.HasFailed() ? 1 : 0;
    }

    auto NetworkSession::HandleFromClient( const ConnectionID connection, const u8 kind, ByteReader &reader ) -> void {
        if ( kind == ToByte( MessageKind::eHello ) ) {
            ReadHello( connection, reader );
            return;
        }

        auto *player{ FindByConnection( connection ) };

        if ( !player || player->mIsWaiting ) {
            ++mRefused;
            return;
        }

        const auto id{ player->mId };

        switch ( static_cast<MessageKind>( kind ) ) {
            case MessageKind::eSceneReady:
                if ( !player->mIsReady ) {
                    player->mIsReady = true;
                    mListener.OnPlayerReady( id );
                }

                break;

            case MessageKind::eClientTick:
                mListener.OnClientTick( id, reader );
                break;

            case MessageKind::eCall:
                if ( SpendCall( connection ) ) {
                    mListener.OnCall( id, reader );
                }
                else {
                    ++mRefused;
                }

                break;

            default:
                ++mRefused;
                break;
        }
    }

    auto NetworkSession::HandleFromServer( const u8 kind, ByteReader &reader ) -> void {
        switch ( static_cast<MessageKind>( kind ) ) {
            case MessageKind::eWelcome:
                ReadWelcome( reader );
                break;

            case MessageKind::ePlayerJoined:
                ReadPlayer( reader );
                break;

            case MessageKind::ePlayerLeft:
                RemovePlayer( reader.ReadByte() );
                break;

            case MessageKind::eScene:
                mSceneNumber = reader.ReadByte();
                mScene = reader.ReadText( kMostPathBytes );
                mListener.OnScene( mScene );
                break;

            case MessageKind::eReplicationEvent:
                mListener.OnReplicationEvent( reader );
                break;

            case MessageKind::eReplicationState:
                mListener.OnReplicationState( reader );
                break;

            case MessageKind::eServerTick:
                mListener.OnServerTick( reader );
                break;

            case MessageKind::eCall:
                mListener.OnCall( kNobody, reader );
                break;

            default:
                ++mRefused;
                break;
        }
    }

    // ---------------------------------------------------------------- Joining

    auto NetworkSession::SayHello() -> void {
        ByteWriter writer{};
        writer.WriteUnsigned( kProtocolVersion );
        writer.WriteFixed64( mIdentity.mGame );
        writer.WriteText( eastl::string_view{ mIdentity.mName }.substr( 0, kMostNameBytes ) );
        writer.WriteText( eastl::string_view{ mIdentity.mLogin }.substr( 0, kMostLoginBytes ) );
        Send( mServer, ToByte( MessageKind::eHello ), writer.GetBytes(), NetworkDelivery::eReliable, network::kEventLane );
    }

    auto NetworkSession::ReadHello( const ConnectionID connection, ByteReader &reader ) -> void {
        const auto stranger{ eastl::find_if( mStrangers.begin(), mStrangers.end(), [&]( const Stranger &entry ) { return entry.mConnection == connection; } ) };

        if ( stranger == mStrangers.end() ) {
            ++mRefused;
            return;
        }

        mStrangers.erase( stranger );
        const auto version{ reader.ReadUnsigned() };

        const auto refuse{ [&]( const DisconnectReason reason, const eastl::string_view text ) {
            mTransport.Disconnect( connection, reason, text );
        } };

        // Another version may have written the rest in another way.
        if ( version != kProtocolVersion ) {
            refuse( DisconnectReason::eOtherVersion, {} );
            return;
        }

        const auto game{ reader.ReadFixed64() };
        const eastl::string name{ reader.ReadText( kMostNameBytes ) };
        const eastl::string login{ reader.ReadText( kMostLoginBytes ) };

        if ( reader.HasFailed() ) {
            refuse( DisconnectReason::eRefused, "The greeting makes no sense." );
            return;
        }

        if ( game != mIdentity.mGame ) {
            refuse( DisconnectReason::eOtherProject, {} );
            return;
        }

        const auto id{ FindFreeID() };

        if ( id == kNobody ) {
            refuse( DisconnectReason::eFull, {} );
            return;
        }

        mPlayers.push_back( {
            .mId = id,
            .mName = name,
            .mConnection = connection,
            .mLogin = login,
            .mIsWaiting = mNeedsLogin,
        } );
        mCallBudgets.push_back( {
            .mConnection = connection,
            .mCalls = kMostCallsAtOnce,
            .mUpdated = mNow,
        } );

        if ( mNeedsLogin ) {
            mListener.OnLogin( id );
        }
        else {
            Admit( mPlayers.back() );
        }
    }

    auto NetworkSession::AcceptPlayer( const PlayerID player ) -> void {
        if ( auto *found{ Find( player ) }; found && found->mIsWaiting ) {
            found->mIsWaiting = false;
            Admit( *found );
        }
    }

    auto NetworkSession::Admit( NetworkPlayer &player ) -> void {
        const auto id{ player.mId };
        const auto writePlayer{ []( ByteWriter &writer, const NetworkPlayer &entry ) {
            writer.WriteByte( entry.mId );
            writer.WriteText( entry.mName );
        } };

        ByteWriter welcome{};
        welcome.WriteByte( id );
        welcome.WriteUnsigned( mSettings.mSendRate );
        welcome.WriteFloat( mSettings.mInterpolationDelay );
        const auto others{ eastl::count_if( mPlayers.begin(), mPlayers.end(), []( const NetworkPlayer &entry ) { return !entry.mIsWaiting; } ) };
        welcome.WriteUnsigned( static_cast<u64>( others ) );

        for ( const auto &entry: mPlayers ) {
            if ( !entry.mIsWaiting ) {
                writePlayer( welcome, entry );
            }
        }

        welcome.WriteByte( mSceneNumber );
        welcome.WriteText( mScene );
        Send( player.mConnection, ToByte( MessageKind::eWelcome ), welcome.GetBytes(), NetworkDelivery::eReliable, network::kEventLane );

        ByteWriter joined{};
        writePlayer( joined, player );

        for ( const auto &entry: mPlayers ) {
            if ( entry.mId != id && !entry.mIsWaiting && entry.mConnection != network::kNoConnection ) {
                Send( entry.mConnection, ToByte( MessageKind::ePlayerJoined ), joined.GetBytes(), NetworkDelivery::eReliable, network::kEventLane );
            }
        }

        mListener.OnPlayerJoined( id );
    }

    auto NetworkSession::ReadWelcome( ByteReader &reader ) -> void {
        if ( mLocalPlayer != kNobody ) {
            return;
        }

        const auto id{ reader.ReadByte() };
        mSettings.mSendRate = static_cast<u32>( eastl::max<u64>( reader.ReadUnsigned(), 1 ) );
        mSettings.mInterpolationDelay = reader.ReadFloat();
        const auto count{ reader.ReadCount() };

        if ( reader.HasFailed() ) {
            End( DisconnectReason::eOtherVersion, {} );
            return;
        }

        mLocalPlayer = id;

        for ( usize index{}; index < count && !reader.HasFailed(); ++index ) {
            ReadPlayer( reader );
        }

        // The listener may have ended it.
        if ( mRole == NetworkRole::eOffline ) {
            return;
        }

        mSceneNumber = reader.ReadByte();
        mScene = reader.ReadText( kMostPathBytes );
        mListener.OnScene( mScene );
    }

    auto NetworkSession::ReadPlayer( ByteReader &reader ) -> void {
        const auto id{ reader.ReadByte() };
        const auto name{ reader.ReadText( kMostNameBytes ) };

        if ( reader.HasFailed() || id == kNobody || Find( id ) ) {
            return;
        }

        mPlayers.push_back( {
            .mId = id,
            .mName = eastl::string{ name },
        } );
        mListener.OnPlayerJoined( id );
    }

    auto NetworkSession::Kick( const PlayerID player, const DisconnectReason reason, const eastl::string_view text ) -> void {
        const auto *found{ Find( player ) };

        if ( !IsServer() || !found || found->mConnection == network::kNoConnection ) {
            return;
        }

        mTransport.Disconnect( found->mConnection, reason, text );
        RemovePlayer( player );
    }

    auto NetworkSession::RemovePlayer( const PlayerID player ) -> void {
        const auto *found{ Find( player ) };

        if ( !found ) {
            return;
        }

        const auto connection{ found->mConnection };
        const bool wasIn{ !found->mIsWaiting };
        eastl::erase_if( mPlayers, [&]( const NetworkPlayer &entry ) { return entry.mId == player; } );
        eastl::erase_if( mCallBudgets, [&]( const CallBudget &budget ) { return budget.mConnection == connection; } );

        if ( !wasIn ) {
            return;
        }

        if ( IsServer() ) {
            for ( const auto &entry: mPlayers ) {
                if ( !entry.mIsWaiting && entry.mConnection != network::kNoConnection ) {
                    Send( entry.mConnection, ToByte( MessageKind::ePlayerLeft ), { &player, 1 }, NetworkDelivery::eReliable, network::kEventLane );
                }
            }
        }

        mListener.OnPlayerLeft( player );
    }

    // ---------------------------------------------------------------- Scenes

    auto NetworkSession::ChangeScene( const eastl::string_view path ) -> void {
        if ( !IsServer() ) {
            return;
        }

        mScene = path;
        ++mSceneNumber;

        ByteWriter writer{};
        writer.WriteByte( mSceneNumber );
        writer.WriteText( mScene );

        for ( auto &player: mPlayers ) {
            player.mIsReady = false;

            if ( !player.mIsWaiting && player.mConnection != network::kNoConnection ) {
                Send( player.mConnection, ToByte( MessageKind::eScene ), writer.GetBytes(), NetworkDelivery::eReliable, network::kEventLane );
            }
        }
    }

    auto NetworkSession::SetSceneReady() -> void {
        if ( mRole == NetworkRole::eClient ) {
            Send( mServer, ToByte( MessageKind::eSceneReady ), {}, NetworkDelivery::eReliable, network::kEventLane );
            return;
        }

        // The host's own player.
        if ( auto *player{ Find( mLocalPlayer ) }; player && !player->mIsReady ) {
            player->mIsReady = true;
            mListener.OnPlayerReady( mLocalPlayer );
        }
    }

    auto NetworkSession::SetTeam( const PlayerID player, const u8 team ) -> void {
        if ( auto *found{ Find( player ) } ) {
            found->mTeam = team;
        }
    }

    // ---------------------------------------------------------------- Sending

    auto NetworkSession::Send( const ConnectionID connection, const u8 kind, const ByteView bytes, const NetworkDelivery delivery, const u8 lane ) -> void {
        if ( connection == network::kNoConnection ) {
            return;
        }

        ByteWriter writer{};
        writer.WriteByte( kind );

        if ( IsOfScene( static_cast<MessageKind>( kind ) ) ) {
            writer.WriteByte( mSceneNumber );
        }

        writer.Append( bytes );
        mSentBytes += writer.GetSize();
        mTransport.Send( {
            .mConnection = connection,
            .mLane = lane,
            .mBytes = writer.GetBytes(),
        }, delivery );
    }

    auto NetworkSession::SendReplicationEvent( const PlayerID player, const ByteView bytes ) -> void {
        if ( const auto *found{ Find( player ) } ) {
            Send( found->mConnection, ToByte( MessageKind::eReplicationEvent ), bytes, NetworkDelivery::eReliable, network::kEventLane );
        }
    }

    auto NetworkSession::SendReplicationState( const PlayerID player, const ByteView bytes ) -> void {
        if ( const auto *found{ Find( player ) } ) {
            Send( found->mConnection, ToByte( MessageKind::eReplicationState ), bytes, NetworkDelivery::eUnreliable, network::kStateLane );
        }
    }

    auto NetworkSession::SendServerTick( const PlayerID player, const ByteView bytes ) -> void {
        if ( const auto *found{ Find( player ) } ) {
            Send( found->mConnection, ToByte( MessageKind::eServerTick ), bytes, NetworkDelivery::eUnreliable, network::kStateLane );
        }
    }

    auto NetworkSession::SendClientTick( const ByteView bytes ) -> void {
        Send( mServer, ToByte( MessageKind::eClientTick ), bytes, NetworkDelivery::eUnreliable, network::kStateLane );
    }

    auto NetworkSession::SendCall( const PlayerID player, const ByteView bytes, const NetworkDelivery delivery ) -> void {
        const auto *found{ IsServer() ? Find( player ) : nullptr };
        const auto connection{ found ? found->mConnection : mServer };

        // With what introduces its actor where it has to arrive, so it never comes first.
        Send( connection, ToByte( MessageKind::eCall ), bytes, delivery, delivery == NetworkDelivery::eReliable ? network::kEventLane : network::kStateLane );
    }

    auto NetworkSession::SpendCall( const ConnectionID connection ) -> bool {
        const auto found{ eastl::find_if( mCallBudgets.begin(), mCallBudgets.end(), [&]( const CallBudget &budget ) { return budget.mConnection == connection; } ) };

        if ( found == mCallBudgets.end() ) {
            return false;
        }

        found->mCalls = eastl::min( found->mCalls + ( mNow - found->mUpdated ) * kCallsPerSecond, kMostCallsAtOnce );
        found->mUpdated = mNow;

        if ( found->mCalls < 1.0 ) {
            return false;
        }

        found->mCalls -= 1.0;
        return true;
    }

    // ---------------------------------------------------------------- What it knows

    auto NetworkSession::GetRole() const -> NetworkRole {
        return mRole;
    }

    auto NetworkSession::IsServer() const -> bool {
        return mRole == NetworkRole::eHost || mRole == NetworkRole::eServer;
    }

    auto NetworkSession::IsJoining() const -> bool {
        return mRole == NetworkRole::eClient && mLocalPlayer == kNobody;
    }

    auto NetworkSession::GetLocalPlayer() const -> PlayerID {
        return mLocalPlayer;
    }

    auto NetworkSession::GetPlayers() const -> const eastl::vector<NetworkPlayer> & {
        return mPlayers;
    }

    auto NetworkSession::GetSettings() const -> const NetworkSettings & {
        return mSettings;
    }

    auto NetworkSession::GetScene() const -> const eastl::string & {
        return mScene;
    }

    auto NetworkSession::GetRefusedCount() const -> u64 {
        return mRefused;
    }

    auto NetworkSession::GetSentBytes() const -> u64 {
        return mSentBytes;
    }

    auto NetworkSession::GetReceivedBytes() const -> u64 {
        return mReceivedBytes;
    }

    auto NetworkSession::GetStatistics( const PlayerID player ) const -> network::ConnectionStatistics {
        const auto *found{ IsServer() ? FindPlayer( player ) : nullptr };
        return mTransport.GetStatistics( found ? found->mConnection : mServer );
    }

    auto NetworkSession::GetAddress( const PlayerID player ) const -> eastl::string {
        const auto *found{ IsServer() ? FindPlayer( player ) : nullptr };
        return mTransport.GetAddress( found ? found->mConnection : mServer );
    }

    auto NetworkSession::FindFreeID() const -> PlayerID {
        for ( u32 id{ 1 }; id <= mSettings.mMostPlayers; ++id ) {
            if ( !FindPlayer( static_cast<PlayerID>( id ) ) ) {
                return static_cast<PlayerID>( id );
            }
        }

        return kNobody;
    }

    auto NetworkSession::FindPlayer( const PlayerID player ) const -> const NetworkPlayer * {
        const auto found{ eastl::find_if( mPlayers.begin(), mPlayers.end(), [&]( const NetworkPlayer &entry ) { return entry.mId == player; } ) };
        return found != mPlayers.end() ? found : nullptr;
    }

    auto NetworkSession::Find( const PlayerID player ) -> NetworkPlayer * {
        return const_cast<NetworkPlayer *>( FindPlayer( player ) );
    }

    auto NetworkSession::FindByConnection( const ConnectionID connection ) -> NetworkPlayer * {
        // The host's own player has none.
        const auto found{ eastl::find_if( mPlayers.begin(), mPlayers.end(), [&]( const NetworkPlayer &entry ) { return connection != network::kNoConnection && entry.mConnection == connection; } ) };
        return found != mPlayers.end() ? found : nullptr;
    }

}// namespace mikoto::multiplayer
