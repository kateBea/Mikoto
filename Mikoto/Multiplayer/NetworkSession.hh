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


#ifndef MIKOTO_MULTIPLAYER_NETWORK_SESSION_HH
#define MIKOTO_MULTIPLAYER_NETWORK_SESSION_HH

#include <future>

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Multiplayer/ByteStream.hh>
#include <Multiplayer/NetworkTypes.hh>

#include <Networking/NetworkTransport.hh>

namespace mikoto::multiplayer {

    /** What a machine says about itself when it joins. */
    struct NetworkIdentity {
        core::u64 mGame{}; /**< the same on machines that can play together: the project and its replicated scripts */
        eastl::string mName{ "Player" };
        eastl::string mLogin{}; /**< for the game's own check, such as a ticket of a shop or a password; the engine doesn't look at it */
    };

    /** Somebody in the game. */
    struct NetworkPlayer {
        PlayerID mId{};
        eastl::string mName{};
        core::u8 mTeam{};

        /** It has the scene and gets the actors. */
        bool mIsReady{};

        // The server's side.
        network::ConnectionID mConnection{}; /**< none for the host's own player */
        eastl::string mLogin{};
        bool mIsWaiting{}; /**< for AcceptPlayer */
    };

    /** What a session tells about the game it keeps. */
    class ISessionListener {
    public:
        /** A player is in the game: on the server and on every client. */
        virtual auto OnPlayerJoined( PlayerID player ) -> void = 0;
        virtual auto OnPlayerLeft( PlayerID player ) -> void = 0;

        /** The server: the player waits for AcceptPlayer or Kick. */
        virtual auto OnLogin( PlayerID player ) -> void = 0;

        /** The server: the player has the scene. */
        virtual auto OnPlayerReady( PlayerID player ) -> void = 0;

        /** A client: the server plays this scene. Answer with SetSceneReady once it is there. */
        virtual auto OnScene( eastl::string_view path ) -> void = 0;

        /** A client: something about the actors. */
        virtual auto OnReplicationEvent( ByteReader &reader ) -> void = 0;
        virtual auto OnReplicationState( ByteReader &reader ) -> void = 0;

        /** A client: the state of what it predicts, and the server: what a player has received and pressed. */
        virtual auto OnServerTick( ByteReader &reader ) -> void = 0;
        virtual auto OnClientTick( PlayerID player, ByteReader &reader ) -> void = 0;

        /** @param player Who calls, on the server; nobody on a client. */
        virtual auto OnCall( PlayerID player, ByteReader &reader ) -> void = 0;

        /** The session is over: the server closed it, or can't be reached. */
        virtual auto OnEnded( network::DisconnectReason reason, eastl::string_view text ) -> void = 0;

        virtual ~ISessionListener() = default;
    };

    /** Who plays, and which scene; and the way messages take between them. */
    class NetworkSession final {
    public:
        explicit NetworkSession( ISessionListener &listener );

        DISABLE_COPY_AND_MOVE_FOR( NetworkSession );

        auto SetIdentity( const NetworkIdentity &identity ) -> void;

        /** The server: players wait for AcceptPlayer before they are in. */
        auto SetNeedsLogin( bool needsLogin ) -> void;

        /** Takes in what has arrived. @param now Seconds on a clock that never goes back. */
        auto Update( core::f64 now ) -> void;

        /** Ends it; the others are told. */
        auto Leave() -> void;

        /** Starts a game that others can join.
         * @param port 0 takes nobody from other machines.
         * @param hasPlayer Somebody plays on this machine.
         */
        MKT_NODISCARD auto Host( core::u16 port, const NetworkSettings &settings, bool hasPlayer, eastl::string_view scene ) -> bool;

        /** Joins a game: an address or a name, with a port or without. Whether it works out, the listener hears. */
        MKT_NODISCARD auto Connect( eastl::string_view address ) -> bool;

        /** Joins a game of this process.
         * @param usesSockets Goes through the machine's network, where a bad line can be made up.
         */
        MKT_NODISCARD auto ConnectLocally( NetworkSession &server, bool usesSockets ) -> bool;

        // The server's side.
        auto AcceptPlayer( PlayerID player ) -> void;
        auto Kick( PlayerID player, network::DisconnectReason reason, eastl::string_view text ) -> void;
        auto SetTeam( PlayerID player, core::u8 team ) -> void;

        /** Everybody goes to another scene; nobody is ready anymore. */
        auto ChangeScene( eastl::string_view path ) -> void;

        /** The machine has the scene the session is in. */
        auto SetSceneReady() -> void;

        // Messages. Those of an earlier scene are left out where they arrive.
        auto SendReplicationEvent( PlayerID player, ByteView bytes ) -> void;
        auto SendReplicationState( PlayerID player, ByteView bytes ) -> void;
        auto SendServerTick( PlayerID player, ByteView bytes ) -> void;
        auto SendClientTick( ByteView bytes ) -> void;

        /** @param player The one to call, on the server; nobody on a client, whose calls go to the server. */
        auto SendCall( PlayerID player, ByteView bytes, network::NetworkDelivery delivery ) -> void;

        MKT_NODISCARD auto GetRole() const -> NetworkRole;
        MKT_NODISCARD auto IsServer() const -> bool;

        /** A client that isn't in yet. */
        MKT_NODISCARD auto IsJoining() const -> bool;

        /** This machine's player, or nobody. */
        MKT_NODISCARD auto GetLocalPlayer() const -> PlayerID;
        MKT_NODISCARD auto GetPlayers() const -> const eastl::vector<NetworkPlayer> &;
        MKT_NODISCARD auto FindPlayer( PlayerID player ) const -> const NetworkPlayer *;

        MKT_NODISCARD auto GetSettings() const -> const NetworkSettings &;
        MKT_NODISCARD auto GetScene() const -> const eastl::string &;

        /** Of the player's connection on the server, of the one to the server on a client. */
        MKT_NODISCARD auto GetStatistics( PlayerID player ) const -> network::ConnectionStatistics;
        MKT_NODISCARD auto GetAddress( PlayerID player ) const -> eastl::string;

        /** Messages that made no sense, or came too often. */
        MKT_NODISCARD auto GetRefusedCount() const -> core::u64;

        /** Bytes of all messages so far, without what the way itself costs. */
        MKT_NODISCARD auto GetSentBytes() const -> core::u64;
        MKT_NODISCARD auto GetReceivedBytes() const -> core::u64;

    private:
        // [Internal types]

        /** A connection that hasn't said who it is. */
        struct Stranger {
            network::ConnectionID mConnection{};
            core::f64 mSince{};
        };

        /** How many calls a player may still make. */
        struct CallBudget {
            network::ConnectionID mConnection{};
            core::f64 mCalls{};
            core::f64 mUpdated{};
        };

    private:
        // [Internal usage]
        auto HandleEvents() -> void;
        auto HandleMessage( const network::NetworkMessage &message ) -> void;
        auto HandleFromClient( network::ConnectionID connection, core::u8 kind, ByteReader &reader ) -> void;
        auto HandleFromServer( core::u8 kind, ByteReader &reader ) -> void;

        auto ReadHello( network::ConnectionID connection, ByteReader &reader ) -> void;
        auto ReadWelcome( ByteReader &reader ) -> void;
        auto ReadPlayer( ByteReader &reader ) -> void;

        auto SayHello() -> void;
        auto Admit( NetworkPlayer &player ) -> void;
        auto RemovePlayer( PlayerID player ) -> void;
        auto End( network::DisconnectReason reason, eastl::string_view text ) -> void;

        auto Send( network::ConnectionID connection, core::u8 kind, ByteView bytes, network::NetworkDelivery delivery, core::u8 lane ) -> void;

        MKT_NODISCARD auto SpendCall( network::ConnectionID connection ) -> bool;
        MKT_NODISCARD auto FindFreeID() const -> PlayerID;
        MKT_NODISCARD auto Find( PlayerID player ) -> NetworkPlayer *;
        MKT_NODISCARD auto FindByConnection( network::ConnectionID connection ) -> NetworkPlayer *;

    private:
        ISessionListener &mListener;
        network::NetworkTransport mTransport{};
        NetworkIdentity mIdentity{};
        NetworkSettings mSettings{};
        NetworkRole mRole{ NetworkRole::eOffline };

        bool mNeedsLogin{};
        core::f64 mNow{};
        core::u64 mRefused{};
        core::u64 mSentBytes{};
        core::u64 mReceivedBytes{};

        // Whoever hears a message can end the session: the sockets close once all are heard.
        bool mIsReceiving{};
        bool mIsClosing{};

        PlayerID mLocalPlayer{};
        eastl::vector<NetworkPlayer> mPlayers{};
        eastl::vector<Stranger> mStrangers{};
        eastl::vector<CallBudget> mCallBudgets{};

        /** Counts the scenes, so that late messages of the last one can be told. */
        core::u8 mSceneNumber{};
        eastl::string mScene{};

        // A client's side.
        network::ConnectionID mServer{};
        std::future<eastl::optional<eastl::string>> mAddress{};
    };

}// namespace mikoto::multiplayer

#endif// MIKOTO_MULTIPLAYER_NETWORK_SESSION_HH
