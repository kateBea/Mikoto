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


#ifndef MIKOTO_MULTIPLAYER_MULTIPLAYER_SYSTEM_HH
#define MIKOTO_MULTIPLAYER_MULTIPLAYER_SYSTEM_HH

#include <EASTL/deque.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Multiplayer/ActorReplicator.hh>
#include <Multiplayer/HitHistory.hh>
#include <Multiplayer/NetworkSession.hh>
#include <Multiplayer/NetworkTypes.hh>
#include <Multiplayer/Prediction.hh>

#include <Scene/WorldSystem.hh>

#include <Scripting/Behaviour/BehaviourRuntime.hh>

namespace mikoto::multiplayer {

    class LanDiscovery;
    struct FoundGame;

    /** What an actor costs, for the Network panel. */
    struct ActorReport {
        core::u64 mActor{};
        NetworkID mID{};
        PlayerID mOwner{};
        core::u32 mPlayers{};
        core::u64 mBytes{};
        eastl::vector<eastl::string> mNames{};
        eastl::vector<core::u64> mValueBytes{}; /**< by name */
    };

    /** What went over the network in one send interval, in bytes. */
    struct TrafficSample {
        core::u32 mSent{};
        core::u32 mReceived{};
    };

    /**
     * A world that is played together with others. While it is played alone the system only runs the behaviours that predict,
     * and nothing else of it exists.
     *
     * A frame: what has arrived is taken in before the scripts; with every physics step the players' inputs are used, on the
     * server and ahead of it on their own machines; and at the end of the frame everybody is sent what has changed.
     */
    class MultiplayerSystem final : public scene::WorldSystem, private ISessionListener {
    public:
        MultiplayerSystem();

        auto Attach( scene::World &world ) -> void override;
        auto Detach( scene::World &world ) -> void override;

        auto Update( scene::WorldFrame &frame ) -> void override;
        auto LateUpdate( scene::WorldFrame &frame ) -> void override;
        auto FixedUpdate( scene::WorldFrame &frame, core::f32 step ) -> bool override;

        auto OnClear( scene::World &world ) -> void override;
        auto OnStateChanged( scene::World &world, scene::WorldState previous, scene::WorldState next ) -> void override;

        // What the next Host uses.
        auto SetSettings( const NetworkSettings &settings ) -> void;

        // What the next Host or Connect says about this machine.
        auto SetName( eastl::string_view name ) -> void;
        auto SetLogin( eastl::string_view login ) -> void;

        auto SetNeedsLogin( bool needsLogin ) -> void;

        /** What the local network finds; empty for nothing. */
        auto SetAnnouncedName( eastl::string_view name ) -> void;
        auto SearchGames() -> void;

        auto Leave() -> void;

        /** @param port 0 takes nobody from other machines. */
        MKT_NODISCARD auto Host( core::u16 port, bool hasPlayer ) -> bool;

        /** False as well inside a call or a message of the running game: it can't end while it speaks. */
        MKT_NODISCARD auto Connect( eastl::string_view address ) -> bool;

        /** Joins the game of another world of this process, which has the same scene already.
         * @param usesSockets Goes through the machine's network, where a bad line can be made up.
         */
        MKT_NODISCARD auto ConnectLocally( MultiplayerSystem &server, bool usesSockets ) -> bool;

        // The server's side.
        auto AcceptPlayer( PlayerID player ) -> void;
        auto Kick( PlayerID player, eastl::string_view reason ) -> void;
        auto SetTeam( PlayerID player, core::u8 team ) -> void;

        /** Runs a behaviour's ServerCall where it belongs. Throws a ScriptError for one that isn't, or that may not be called. */
        auto CallServer( core::u64 actor, core::u64 slot, eastl::string_view method, eastl::string_view arguments ) -> void;

        /** Runs a behaviour's ClientCall for a player, or for everybody. */
        auto CallClients( PlayerID player, core::u64 actor, core::u64 slot, eastl::string_view method, eastl::string_view arguments ) -> void;

        /** A shot, as the player who makes it now saw the world. */
        MKT_NODISCARD auto Cast( HitQuery query ) -> eastl::optional<Hit>;

        MKT_NODISCARD auto GetPhase() const -> scene::WorldPhase override;

        MKT_NODISCARD auto GetRole() const -> NetworkRole;
        MKT_NODISCARD auto IsJoining() const -> bool;

        /** Whether this machine decides what happens: always, unless it is a client. */
        MKT_NODISCARD auto IsServer() const -> bool;
        MKT_NODISCARD auto GetLocalPlayer() const -> PlayerID;

        /** Who makes the ServerCall that runs now, or nobody. */
        MKT_NODISCARD auto GetCaller() const -> PlayerID;
        MKT_NODISCARD auto IsReplaying() const -> bool;

        /** Every player has the scene, or had time enough. */
        MKT_NODISCARD auto IsEveryoneReady() const -> bool;

        MKT_NODISCARD auto NeedsLogin() const -> bool;
        MKT_NODISCARD auto GetName() const -> const eastl::string &;
        MKT_NODISCARD auto GetLogin() const -> const eastl::string &;
        MKT_NODISCARD auto GetAnnouncedName() const -> const eastl::string &;
        MKT_NODISCARD auto GetSettings() const -> const NetworkSettings &;
        MKT_NODISCARD auto GetFoundGames() const -> const eastl::vector<FoundGame> &;

        MKT_NODISCARD auto GetSession() const -> const NetworkSession &;
        MKT_NODISCARD auto GetCorrectionCount() const -> core::u64;

        MKT_NODISCARD auto GetActorReports() -> eastl::vector<ActorReport>;
        MKT_NODISCARD auto FindActor( core::u64 actor ) const -> const ReplicatedActor *;

        /** The last few seconds, the newest last. */
        MKT_NODISCARD auto GetTraffic() const -> const eastl::deque<TrafficSample> &;

        /** The system of @p world, if it has one. */
        MKT_NODISCARD static auto Find( const scene::World &world ) -> MultiplayerSystem *;

        static auto Register() -> void;
        static auto Unregister() -> void;

        ~MultiplayerSystem() override;

    private:
        // [Internal types]

        /** What the server knows of a player's machine. */
        struct Guest {
            PlayerView mView{};
            core::f64 mDelay{}; // ticks between what it does and what it sees of the others
        };

        /** A message for every script, sent when none is running. */
        struct Announcement {
            scripting::BehaviourMessage mMessage{};
            core::i32 mPlayer{};
            eastl::string mText{};
        };

        /** A call whose behaviour isn't there yet. */
        struct LateCall {
            NetworkID mActor{};
            core::u8 mScript{};
            core::u8 mCall{};
            eastl::string mArguments{};
            core::f64 mSince{};
        };

        /** The behaviours of an actor that predict. */
        struct Predicting {
            core::u64 mRevision{};
            eastl::vector<core::u64> mSlots{};
        };

        /** The replicated fields of an actor while the game is played alone. */
        struct Listener {
            core::u64 mRevision{}; // of its behaviours
            eastl::unique_ptr<ActorBinding> mBinding{};
        };

    private:
        // [Internal usage]
        auto OnPlayerJoined( PlayerID player ) -> void override;
        auto OnPlayerLeft( PlayerID player ) -> void override;
        auto OnPlayerReady( PlayerID player ) -> void override;
        auto OnLogin( PlayerID player ) -> void override;
        auto OnScene( eastl::string_view path ) -> void override;
        auto OnReplicationEvent( ByteReader &reader ) -> void override;
        auto OnReplicationState( ByteReader &reader ) -> void override;
        auto OnServerTick( ByteReader &reader ) -> void override;
        auto OnClientTick( PlayerID player, ByteReader &reader ) -> void override;
        auto OnCall( PlayerID player, ByteReader &reader ) -> void override;
        auto OnEnded( network::DisconnectReason reason, eastl::string_view text ) -> void override;

        auto Announce( scripting::BehaviourMessage message, core::i32 player = 0, eastl::string_view text = {} ) -> void;
        auto DeliverAnnouncements() -> void;
        auto UpdateScene() -> void;
        auto UpdateDiscovery() -> void;

        /** Sets the clocks after what the server says about its own and about this machine's input. */
        auto FollowClock( Tick server, core::i32 lead, bool hasLead ) -> void;

        // The parts of a frame in which scripts can run while the game's state is in use.
        auto TakeInMessages() -> void;
        auto StepScripts( core::f32 step ) -> void;
        auto SendWhatIsDue() -> void;
        auto HearChanges() -> void;

        auto SendToPlayers( core::f32 seconds ) -> void;
        auto SendToServer() -> void;
        auto TakeTraffic() -> void;

        auto RunCall( const LateCall &call ) -> bool;

        /** Everything back to a world that is played alone. */
        auto Forget( bool removesActors ) -> void;

        MKT_NODISCARD auto MakeIdentity() -> NetworkIdentity;

        /** The tick others are shown at on this machine. */
        MKT_NODISCARD auto GetShownTick() const -> core::f64;

        /** How many ticks a shot can go back. */
        MKT_NODISCARD auto GetMostRewind() const -> core::f64;

        /** What predicts without a network between: alone everything, otherwise what other machines don't have. */
        MKT_NODISCARD auto FindLocalScripts() -> eastl::vector<PredictedScript>;

        /** The behaviour a call names, and which of its calls that is. */
        MKT_NODISCARD auto FindCall( core::u64 actor, core::u64 slot, eastl::string_view method, bool isForServer, core::u8 &script, core::u8 &call )
            -> const scripting::BehaviourCall *;

        MKT_NODISCARD static auto GetNow() -> core::f64;

    private:
        scene::World *mWorld{};
        bool mIsPlaying{};
        bool mIsBusy{};
        bool mWantsToLeave{};

        NetworkSession mSession{ *this };
        NetworkSettings mSettings{};
        NetworkIdentity mIdentity{};
        bool mNeedsLogin{};

        SchemaCache mSchemas{};
        ankerl::unordered_dense::map<core::u64, Predicting> mPredicting{};
        ankerl::unordered_dense::map<core::u64, Listener> mListeners{};

        eastl::unique_ptr<ActorReplicator> mActors{};
        eastl::unique_ptr<Prediction> mPrediction{};
        eastl::unique_ptr<HitHistory> mHistory{};
        eastl::unique_ptr<LanDiscovery> mDiscovery{};
        eastl::string mAnnouncedName{};
        core::u16 mPort{};

        eastl::vector<Announcement> mAnnouncements{};
        eastl::vector<core::u64> mOwnerChanges{};
        eastl::vector<LateCall> mLateCalls{};

        // The scene.
        core::u32 mLevelNumber{};
        core::f64 mSceneSince{};
        bool mAwaitsScene{}; // a client, whose scene is loading
        bool mHasScene{};
        bool mKeepsScene{};

        // Time.
        core::f32 mStep{ 1.0f / 60.0f };
        Tick mTick{};      // the server's, or on a client the one its input is for
        Tick mSentTick{};
        core::f64 mSentTime{};
        core::f64 mServerClock{}; // the server's tick at time zero of this machine's clock
        core::f64 mLead{};
        core::f64 mLeadSince{};
        bool mHasClock{};

        // Who does something now.
        PlayerID mCaller{};
        PlayerID mActing{};

        // What the player saw when it made the call that runs now.
        eastl::optional<core::f64> mSeenTick{};
        ankerl::unordered_dense::map<PlayerID, Guest> mGuests{};

        eastl::deque<TrafficSample> mTraffic{};
        core::u64 mTrafficSent{};
        core::u64 mTrafficReceived{};
    };

}// namespace mikoto::multiplayer

#endif// MIKOTO_MULTIPLAYER_MULTIPLAYER_SYSTEM_HH
