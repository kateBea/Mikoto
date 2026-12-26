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


#ifndef MIKOTO_NETWORKING_NETWORK_TRANSPORT_HH
#define MIKOTO_NETWORKING_NETWORK_TRANSPORT_HH

#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::network {

    /** One end of a connection, valid until it closes. */
    using ConnectionID = core::u32;

    inline constexpr ConnectionID kNoConnection{};

    /** Lanes don't wait for each other: a message that needs to be sent again holds up only its own. */
    inline constexpr core::u8 kStateLane{ 0 };
    inline constexpr core::u8 kEventLane{ 1 };
    inline constexpr core::u32 kNetworkLaneCount{ 2 };

    /** The longest message that still travels as one packet, in bytes; a longer unreliable one is lost with any of its parts. */
    inline constexpr core::usize kMostPacketBytes{ 1100 };

    /** How a message travels. */
    enum class NetworkDelivery : core::u8 {
        eUnreliable, /**< may be lost: positions, inputs */
        eReliable,   /**< arrives, in order within its lane: events, spawning */
    };

    /** Why a connection ended. */
    enum class DisconnectReason : core::u32 {
        eLeft,          /**< the other end closed it */
        eKicked,        /**< the server doesn't want the player; the text says why */
        eFull,
        eOtherVersion,  /**< another version of the engine's protocol */
        eOtherProject,  /**< another game, or another version of it */
        eRefused,       /**< the login was refused; the text says why */
        eLost,          /**< nothing has been heard for too long */
        eUnreachable,   /**< nobody answered */
    };

    /** A message on its way; the bytes belong to whoever hands it over. */
    struct NetworkMessage {
        ConnectionID mConnection{};
        core::u8 mLane{};
        eastl::span<const core::u8> mBytes{};
    };

    /** A connection opened or closed. */
    struct ConnectionEvent {
        ConnectionID mConnection{};
        bool mIsOpen{};

        // Only when it closed.
        DisconnectReason mReason{};
        eastl::string mText{};
    };

    /** How a connection is doing. */
    struct ConnectionStatistics {
        core::f32 mRoundTrip{};     /**< seconds */
        core::f32 mJitter{};        /**< seconds, the most of late */
        core::f32 mLoss{};          /**< 0 to 1, of the packets either way */
        core::f32 mBytesIn{};       /**< per second */
        core::f32 mBytesOut{};      /**< per second */
        core::f32 mPacketsIn{};     /**< per second */
        core::f32 mPacketsOut{};    /**< per second */
        core::u32 mWaitingBytes{};  /**< handed over but not sent yet */
    };

    /** A bad line, made up to test with. */
    struct NetworkConditions {
        core::f32 mDelay{};  /**< seconds, there and back */
        core::f32 mJitter{}; /**< seconds more, on average, in no order */
        core::f32 mLoss{};   /**< 0 to 1 */

        MKT_NODISCARD auto operator==( const NetworkConditions & ) const -> bool = default;
    };

    /** Moves messages between machines, on Valve's GameNetworkingSockets. Everything runs on the thread that made it. */
    class NetworkTransport final {
    public:
        explicit NetworkTransport() = default;

        DISABLE_COPY_AND_MOVE_FOR( NetworkTransport );

        /** Starts Valve's library with the first transport of the process.
         * @return False when it can't start ( logged ).
         */
        auto Initialize() -> bool;

        /** Closes every connection and gives the library back. */
        auto Shutdown() -> void;

        /** Makes up a bad line for every transport of this process, over real sockets only. */
        static auto SetConditions( const NetworkConditions &conditions ) -> void;

        /** Takes in what happened to the connections. Call once per frame, before TakeEvents and Receive. */
        auto Update() -> void;

        auto Send( const NetworkMessage &message, NetworkDelivery delivery ) -> void;

        /** Hands every message that has arrived to @p handle. */
        auto Receive( const eastl::function<void( const NetworkMessage & )> &handle ) -> void;

        /** Closes a connection; what was sent reliably still arrives. */
        auto Disconnect( ConnectionID connection, DisconnectReason reason, eastl::string_view text = {} ) -> void;

        /** Takes connections from other machines on @p port, at most @p mostConnections of them.
         * @return False when the port is taken ( logged ).
         */
        MKT_NODISCARD auto Listen( core::u16 port, core::u32 mostConnections ) -> bool;

        /** Starts connecting; an event says whether it worked.
         * @param address Numbers, with the port: "192.168.0.7:7777" or "[::1]:7777". FindAddress turns names into them.
         * @return kNoConnection for something that is no address.
         */
        MKT_NODISCARD auto Connect( eastl::string_view address ) -> ConnectionID;

        /** Connects two transports of this process; both ends are open at once, without an event.
         * @param usesSockets Goes through the machine's own network, where SetConditions applies.
         */
        MKT_NODISCARD static auto ConnectLocally( NetworkTransport &a, NetworkTransport &b, bool usesSockets ) -> eastl::pair<ConnectionID, ConnectionID>;

        /** What happened to the connections since the last call. */
        MKT_NODISCARD auto TakeEvents() -> eastl::vector<ConnectionEvent>;

        MKT_NODISCARD auto GetStatistics( ConnectionID connection ) const -> ConnectionStatistics;

        /** The other end as numbers, for logs. */
        MKT_NODISCARD auto GetAddress( ConnectionID connection ) const -> eastl::string;

        MKT_NODISCARD auto IsInitialized() const -> bool;

        /** Turns "play.example.com:7777" into numbers with a port. Asks the network for names, which can take seconds.
         * @param port Used where @p text has none.
         */
        MKT_NODISCARD static auto FindAddress( eastl::string_view text, core::u16 port ) -> eastl::optional<eastl::string>;

        ~NetworkTransport();

    private:
        // [Internal usage]
        auto Adopt( ConnectionID connection ) -> void;
        auto Forget( ConnectionID connection ) -> void;

        MKT_NODISCARD auto Owns( ConnectionID connection ) const -> bool;

        /** Called by the library while Update runs, for the connections of every transport. */
        static auto OnStatusChanged( void *change ) -> void;

    private:
        bool mIsInitialized{};

        core::u32 mSocket{};
        core::u32 mPollGroup{};
        core::u32 mMostConnections{};

        eastl::vector<ConnectionID> mConnections{};
        eastl::vector<ConnectionEvent> mEvents{};
    };

}// namespace mikoto::network

#endif// MIKOTO_NETWORKING_NETWORK_TRANSPORT_HH
