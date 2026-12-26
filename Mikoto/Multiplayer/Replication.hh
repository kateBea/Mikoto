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


#ifndef MIKOTO_MULTIPLAYER_REPLICATION_HH
#define MIKOTO_MULTIPLAYER_REPLICATION_HH

#include <EASTL/deque.h>
#include <EASTL/functional.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Multiplayer/ByteStream.hh>
#include <Multiplayer/NetworkTypes.hh>

#include <Scene/Components/NetworkActorComponent.hh>

namespace mikoto::multiplayer {

    /** The values every actor has, before those of its own. */
    enum class CommonValue : core::u8 {
        ePosition, /**< three signed numbers, in millimetres */
        eRotation, /**< 32 bits */
        eScale,
        eIsActive,
        eOwner,
        eCount
    };

    inline constexpr core::usize kCommonValueCount{ static_cast<core::usize>( CommonValue::eCount ) };

    /** The values of an actor are told apart by one bit each. */
    inline constexpr core::usize kMostValues{ 64 };

    /** The longest value, in bytes: with its actor it has to fit into a packet. */
    inline constexpr core::usize kMostValueBytes{ 1000 };

    using ActorValues = eastl::vector<Bytes>;

    /** Who gets an actor, and how soon. */
    struct ReplicationRules {
        scene::NetworkRelevance mRelevance{};
        core::f32 mRange{};
        core::f32 mPriority{ 1.0f };
        PlayerID mOwner{};
        core::u8 mTeam{};
    };

    /** From where a player looks at the world. */
    struct PlayerView {
        core::double3 mPosition{};
        core::float3 mDirection{}; /**< 0 where it isn't known */
        core::u8 mTeam{};
        bool mIsKnown{}; /**< a player who is nowhere yet gets what isn't bound to a place */
    };

    /** What the network does for one actor, for the Network panel. */
    struct ReplicationStatistics {
        core::u64 mBytes{};                     /**< to all players together */
        eastl::vector<core::u64> mValueBytes{}; /**< by value */
        core::u32 mPlayers{};                   /**< that have it */
    };

    /**
     * The server's side: keeps a copy of what every actor's values are and of what every player has confirmed to have,
     * and sends the difference. A lost packet needs no care: until its values are confirmed they stay different.
     */
    class ReplicationServer final {
    public:
        explicit ReplicationServer() = default;

        /** Forgets every actor, and what players know: a new scene. */
        auto Clear() -> void;

        auto AddPlayer( PlayerID player ) -> void;
        auto RemovePlayer( PlayerID player ) -> void;

        /** @param introduction What a machine needs to make the actor or to find it; it comes back in ReplicationClient. */
        auto AddActor( NetworkID actor, Bytes introduction ) -> void;
        auto RemoveActor( NetworkID actor ) -> void;

        auto SetRules( NetworkID actor, const ReplicationRules &rules ) -> void;

        /** Takes in the values an actor has at @p tick; the ones that are different go to the players. */
        auto SetValues( NetworkID actor, Tick tick, const core::double3 &position, ActorValues values ) -> void;

        /** Takes in what a player says to have received.
         * @param sequence The newest packet, and in @p earlier a bit for each of the 32 before it.
         * @param introductions How many introductions it has carried out.
         */
        auto Confirm( PlayerID player, core::u32 sequence, core::u32 earlier, core::u32 introductions ) -> void;

        /** Writes what a player should hear now: changes of who is there, which have to arrive, and values, which may not.
         * @param seconds Since the last call.
         */
        auto Write( PlayerID player, const PlayerView &view, Tick tick, core::f32 seconds, core::u32 bytesPerSecond,
            const eastl::function<void( ByteView )> &sendEvent, const eastl::function<void( ByteView )> &sendState ) -> void;

        /** Whether the player has the actor, so that a call on it means something there. */
        MKT_NODISCARD auto IsKnown( PlayerID player, NetworkID actor ) const -> bool;

        MKT_NODISCARD auto GetStatistics( NetworkID actor ) const -> ReplicationStatistics;

    private:
        // [Internal types]
        struct ServerActor {
            Bytes mIntroduction{};
            ReplicationRules mRules{};
            core::double3 mPosition{};
            ActorValues mValues{};
            eastl::vector<Tick> mChanged{}; // when each value became what it is
            eastl::vector<core::u64> mValueBytes{};
        };

        struct KnownActor {
            core::u32 mIntroduction{};        // which one it was; values follow once that is carried out
            core::f32 mWaiting{};             // grows until it is sent
            eastl::vector<Tick> mConfirmed{}; // the newest state of each value the player surely has
            eastl::vector<Tick> mSent{};
        };

        struct SentValues {
            NetworkID mActor{};
            core::u64 mValues{};
        };

        struct SentPacket {
            core::u32 mSequence{};
            Tick mTick{};
            eastl::vector<SentValues> mActors{};
        };

        struct Player {
            ankerl::unordered_dense::map<NetworkID, KnownActor> mActors{};
            eastl::deque<SentPacket> mPackets{};
            core::u32 mSequence{};
            core::u32 mIntroductions{};
            core::u32 mCarriedOut{};
            core::f32 mBudget{};
        };

    private:
        // [Internal usage]
        auto WriteWhoIsThere( Player &player, PlayerID id, const PlayerView &view, Tick tick, const eastl::function<void( ByteView )> &send ) -> void;
        auto WriteValues( Player &player, PlayerID id, const PlayerView &view, Tick tick, core::f32 seconds, const eastl::function<void( ByteView )> &send ) -> void;

        MKT_NODISCARD auto IsRelevant( const ServerActor &actor, PlayerID player, const PlayerView &view, bool isKnown ) const -> bool;

    private:
        ankerl::unordered_dense::map<NetworkID, ServerActor> mActors{};
        ankerl::unordered_dense::map<PlayerID, Player> mPlayers{};
    };

    /** What a client is told about its actors. */
    class IReplicationListener {
    public:
        /** An actor exists here from now on, with these values. */
        virtual auto OnIntroduced( NetworkID actor, ByteView introduction, Tick tick, const ActorValues &values ) -> void = 0;

        /** @param isGone It doesn't exist anymore; otherwise it is only too far away. */
        virtual auto OnLeft( NetworkID actor, bool isGone ) -> void = 0;

        /** Newer values of an actor. The bytes stay valid during the call. */
        virtual auto OnValue( NetworkID actor, core::usize value, Tick tick, ByteView bytes ) -> void = 0;

        virtual ~IReplicationListener() = default;
    };

    /** A client's side: takes in what ReplicationServer writes, in whatever order it comes, and tells what is newer. */
    class ReplicationClient final {
    public:
        explicit ReplicationClient() = default;

        auto Clear() -> void;

        /** Reads one message of either kind.
         * @return False for one that makes no sense.
         */
        MKT_NODISCARD auto ReadEvent( ByteReader &reader, IReplicationListener &listener ) -> bool;
        MKT_NODISCARD auto ReadState( ByteReader &reader, IReplicationListener &listener ) -> bool;

        /** What ReplicationServer::Confirm wants to know. */
        auto WriteConfirmation( ByteWriter &writer ) const -> void;

        /** The newest tick a state has come from. */
        MKT_NODISCARD auto GetNewestTick() const -> Tick;

    private:
        ankerl::unordered_dense::map<NetworkID, eastl::vector<Tick>> mActors{};
        core::u32 mSequence{};
        core::u32 mEarlier{};
        core::u32 mIntroductions{};
        Tick mNewestTick{};
    };

    // ---------------------------------------------------------------- The common values

    MKT_NODISCARD auto PackPosition( const core::double3 &position ) -> Bytes;
    MKT_NODISCARD auto UnpackPosition( ByteView bytes ) -> core::double3;

    /** The three smallest parts in 10 bits each, and which one is missing. */
    MKT_NODISCARD auto PackRotation( const core::quat &rotation ) -> Bytes;
    MKT_NODISCARD auto UnpackRotation( ByteView bytes ) -> core::quat;

    MKT_NODISCARD auto PackScale( const core::float3 &scale ) -> Bytes;
    MKT_NODISCARD auto UnpackScale( ByteView bytes ) -> core::float3;

}// namespace mikoto::multiplayer

#endif// MIKOTO_MULTIPLAYER_REPLICATION_HH
