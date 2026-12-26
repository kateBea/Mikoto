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


#ifndef MIKOTO_MULTIPLAYER_ACTOR_REPLICATOR_HH
#define MIKOTO_MULTIPLAYER_ACTOR_REPLICATOR_HH

#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Multiplayer/ActorBinding.hh>
#include <Multiplayer/MovementBuffer.hh>
#include <Multiplayer/NetworkTypes.hh>
#include <Multiplayer/Prediction.hh>
#include <Multiplayer/Replication.hh>

#include <Scene/Components/PhysicsComponents.hh>

namespace mikoto::multiplayer {

    /** An actor of the game that is played together, as this machine has it. */
    struct ReplicatedActor {
        NetworkID mID{};
        core::u64 mActor{};
        PlayerID mOwner{};

        /** None while the actor isn't here: a part of the scene that hasn't loaded. */
        eastl::unique_ptr<ActorBinding> mBinding{};

        /** One of its behaviours has ReadInput and Simulate. */
        bool mPredicts{};
    };

    /**
     * The actors with a NetworkActor component. On the server it finds them and takes their values. On a client it makes
     * those the server tells about, or finds them in the scene, and shows their values.
     */
    class ActorReplicator final : public IReplicationListener {
    public:
        explicit ActorReplicator( scene::World &world, SchemaCache &schemas );

        /** Another scene, or no game anymore.
         * @param removesActors Takes away what the server had made here.
         */
        auto Reset( bool removesActors ) -> void;

        // The server.

        /** Finds what has come and gone, and whose owner has changed. */
        auto Collect() -> void;

        /** Takes the values everybody should have at @p tick. */
        auto Capture( Tick tick ) -> void;

        // A client.

        /** Everything in the scene waits until the server tells about it. */
        auto HideScene() -> void;

        /** Shows the game as it was at @p tick.
         * @param usualGap Ticks from one state to the next.
         * @param player This machine's.
         */
        auto Show( core::f64 tick, core::f64 usualGap, PlayerID player ) -> void;

        auto OnIntroduced( NetworkID actor, ByteView introduction, Tick tick, const ActorValues &values ) -> void override;
        auto OnLeft( NetworkID actor, bool isGone ) -> void override;
        auto OnValue( NetworkID actor, core::usize value, Tick tick, ByteView bytes ) -> void override;

        MKT_NODISCARD auto GetServer() -> ReplicationServer &;
        MKT_NODISCARD auto GetClient() -> ReplicationClient &;

        MKT_NODISCARD auto Find( NetworkID actor ) const -> const ReplicatedActor *;
        MKT_NODISCARD auto FindActor( core::u64 actor ) const -> const ReplicatedActor *;

        /** By number. */
        MKT_NODISCARD auto GetActors() const -> eastl::vector<const ReplicatedActor *>;

        /** What the player's input drives, in the same order on every machine. */
        MKT_NODISCARD auto GetPredicted( PlayerID player ) const -> eastl::vector<PredictedScript>;

        /** The actors whose owner has changed since the last call. */
        MKT_NODISCARD auto TakeOwnerChanges() -> eastl::vector<core::u64>;

    private:
        // [Internal types]

        /** What an actor was before the server took over its movement. */
        struct OwnMovement {
            scene::RigidBodyComponent::BodyType mBody{};
            core::f32 mGravityFactor{};
            bool mSticksToFloor{};
        };

        struct WaitingValue {
            Tick mTick{};
            core::usize mValue{};
            Bytes mBytes{};
        };

        struct Record {
            ReplicatedActor mActor{};

            // A client's side.
            bool mIsMade{}; // by the server's word, from a prefab
            bool mIsActive{ true };
            MovementBuffer mMovement{};
            core::float3 mScale{ 1.0f };
            eastl::optional<Movement> mShown{};
            eastl::vector<WaitingValue> mWaiting{};
            eastl::optional<OwnMovement> mOwnMovement{};
        };

    private:
        // [Internal usage]
        auto Bind( Record &record ) -> void;
        auto ShowActor( Record &record, core::f64 tick, PlayerID player ) -> void;
        auto ApplyValue( Record &record, core::usize value, ByteView bytes, bool isPredicted ) -> void;

        /** Lets the server move the actor, instead of physics here, or gives it back. */
        auto SetFollowsServer( Record &record, bool follows ) -> void;

        /** How other machines make the actor or find it; empty when they can't. */
        MKT_NODISCARD auto Introduce( const scene::Actor &actor ) const -> Bytes;

    private:
        scene::World &mWorld;
        SchemaCache &mSchemas;

        ankerl::unordered_dense::map<NetworkID, Record> mRecords{};
        ankerl::unordered_dense::map<core::u64, NetworkID> mByActor{};
        eastl::vector<core::u64> mOwnerChanges{};

        // The server.
        ReplicationServer mServer{};
        NetworkID mNextID{ 1 };
        ankerl::unordered_dense::set<core::u64> mPrefabParts{};
        ankerl::unordered_dense::set<core::u64> mUnknown{}; // no machine but this one can have them

        // A client.
        ReplicationClient mClient{};
        core::f64 mUsualGap{ 2.0 };
    };

}// namespace mikoto::multiplayer

#endif// MIKOTO_MULTIPLAYER_ACTOR_REPLICATOR_HH
