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
#include <cmath>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/sort.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Logging/Logger.hh>

#include <Multiplayer/LanDiscovery.hh>
#include <Multiplayer/MultiplayerSystem.hh>
#include <Multiplayer/PackedJson.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Behaviour/BehaviourWorldSystem.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Game/GameFlow.hh>

namespace mikoto::multiplayer {

    using namespace mikoto::core;
    using scripting::BehaviourMessage;
    using scripting::BehaviourWorldSystem;
    using scripting::GameFlowWorldSystem;

    static constexpr eastl::string_view kSystemName{ "Multiplayer" };

    /** The machines of a game that don't have the scene after so many seconds aren't waited for. */
    static constexpr f64 kSceneSeconds{ 20.0 };

    /** A call waits so many seconds for its behaviour. */
    static constexpr f64 kLateCallSeconds{ 2.0 };

    // The arguments of a call, packed, from a player and to one.
    static constexpr usize kMostPlayerCallBytes{ 1024 };
    static constexpr usize kMostCallBytes{ 16 * 1024 };

    // Clocks. Input arrives this many ticks before the server needs it, and more on a bad line.
    static constexpr f64 kWantedLead{ 2.0 };
    static constexpr f64 kMostExtraLead{ 6.0 };
    static constexpr f64 kJumpTicks{ 10.0 };
    static constexpr f64 kLeadShare{ 0.1 };        // of each answer, for the average
    static constexpr f64 kCorrectionPerTick{ 0.005 };
    static constexpr f64 kMostCorrection{ 0.03 };  // of the speed of time
    static constexpr f64 kClockShareUp{ 0.1 };     // an answer that took less time than usual is nearer to the truth
    static constexpr f64 kClockShareDown{ 0.02 };
    static constexpr f64 kClockJump{ 30.0 };

    /** A shot goes back no further than this, beyond what everybody waits for smooth movement. */
    static constexpr f64 kMostRewind{ 0.2 };

    /** Moments and delays that a player reports, in parts of a tick. */
    static constexpr f64 kTickParts{ 4.0 };

    static constexpr usize kMostTrafficSamples{ 300 };

    static ankerl::unordered_dense::map<const scene::World *, MultiplayerSystem *> sSystems{};

    /** Sets a value while a scope runs. */
    template<typename Value>
    class Scoped final {
    public:
        explicit Scoped( Value &target, const Value value )
            : mTarget{ target },
              mBefore{ target } {
            target = value;
        }

        DISABLE_COPY_AND_MOVE_FOR( Scoped );

        ~Scoped() {
            mTarget = mBefore;
        }

    private:
        Value &mTarget;
        Value mBefore{};
    };

    MKT_NODISCARD static auto Describe( const network::DisconnectReason reason ) -> eastl::string_view {
        switch ( reason ) {
            case network::DisconnectReason::eKicked: return "The server removed you from the game.";
            case network::DisconnectReason::eFull: return "The game is full.";
            case network::DisconnectReason::eOtherVersion: return "The server runs another version of the engine.";
            case network::DisconnectReason::eOtherProject: return "The server plays another game, or another version of this one.";
            case network::DisconnectReason::eRefused: return "The server refused the login.";
            case network::DisconnectReason::eLost: return "The connection was lost.";
            case network::DisconnectReason::eUnreachable: return "The server could not be reached.";
            default: return "The server ended the game.";
        }
    }

    /** The level as other machines find it: relative to the project. */
    MKT_NODISCARD static auto GetScenePath( const GameFlowWorldSystem &flow ) -> eastl::string {
        return scripting::ProjectScripts::MakeRelative( scripting::ProjectScripts::Resolve( eastl::string_view{ flow.GetActiveScene() } ) );
    }

    // ---------------------------------------------------------------- The system

    MultiplayerSystem::MultiplayerSystem() = default;

    MultiplayerSystem::~MultiplayerSystem() = default;

    auto MultiplayerSystem::Register() -> void {
        scene::WorldSystemRegistry::Register( kSystemName, [] { return eastl::make_unique<MultiplayerSystem>(); } );
    }

    auto MultiplayerSystem::Unregister() -> void {
        scene::WorldSystemRegistry::Unregister( kSystemName );
    }

    auto MultiplayerSystem::Find( const scene::World &world ) -> MultiplayerSystem * {
        const auto found{ sSystems.find( &world ) };
        return found != sSystems.end() ? found->second : nullptr;
    }

    auto MultiplayerSystem::GetPhase() const -> scene::WorldPhase {
        return scene::WorldPhase::eScripts;
    }

    auto MultiplayerSystem::Attach( scene::World &world ) -> void {
        mWorld = &world;
        sSystems[&world] = this;
    }

    auto MultiplayerSystem::Detach( scene::World &world ) -> void {
        Leave();
        sSystems.erase( &world );
        mWorld = nullptr;
    }

    auto MultiplayerSystem::OnClear( scene::World &world ) -> void {
        ( void )world;
        Leave();
        mPredicting.clear();
        mListeners.clear();
    }

    auto MultiplayerSystem::OnStateChanged( scene::World &world, const scene::WorldState previous, const scene::WorldState next ) -> void {
        ( void )world;

        if ( previous == next ) {
            return;
        }

        Leave();
        mIsPlaying = next == scene::WorldState::ePlaying;
        mSchemas.Clear();
        mPredicting.clear();
        mListeners.clear();
        mAnnouncements.clear();
        mDiscovery.reset();
        mAnnouncedName.clear();
        mSettings = {};
        mIdentity = {};
        mNeedsLogin = false;
    }

    auto MultiplayerSystem::GetNow() -> f64 {
        return std::chrono::duration<f64>( std::chrono::steady_clock::now().time_since_epoch() ).count();
    }

    // ---------------------------------------------------------------- Starting and ending

    // The same on every machine whose scripts mean the same by their messages.
    auto MultiplayerSystem::MakeIdentity() -> NetworkIdentity {
        eastl::vector<eastl::string> parts{};

        scripting::BehaviourRuntimes::ForEachProjectClass( [&]( scripting::ScriptLanguage, const filesystem::Path &, const scripting::BehaviourSchema &schema ) {
            eastl::string part{ schema.mClassName };

            for ( const auto &field: schema.mFields ) {
                if ( field.mIsReplicated ) {
                    part += string::Format( ";{}:{}", field.mName, static_cast<u32>( field.mType ) );
                }
            }

            for ( const auto &call: schema.mCalls ) {
                part += string::Format( ";{}()", call.mName );
            }

            parts.push_back( eastl::move( part ) );
        } );
        eastl::sort( parts.begin(), parts.end() );

        // FNV-1a: http://www.isthe.com/chongo/tech/comp/fnv/
        u64 hash{ 0xcbf29ce484222325ull };

        for ( const auto &part: parts ) {
            for ( const char character: part ) {
                hash = ( hash ^ static_cast<u8>( character ) ) * 0x100000001b3ull;
            }

            hash = ( hash ^ 0xffull ) * 0x100000001b3ull;
        }

        auto identity{ mIdentity };
        identity.mGame = hash;
        return identity;
    }

    auto MultiplayerSystem::Forget( const bool removesActors ) -> void {
        if ( mActors ) {
            mActors->Reset( removesActors );
        }

        mActors.reset();
        mPrediction.reset();
        mHistory.reset();
        mGuests.clear();
        mOwnerChanges.clear();
        mLateCalls.clear();
        mTraffic.clear();
        mTrafficSent = 0;
        mTrafficReceived = 0;
        mAwaitsScene = false;
        mHasScene = false;
        mKeepsScene = false;
        mHasClock = false;
        mTick = 0;
        mSentTick = 0;
        mPort = 0;

        if ( mWorld ) {
            mWorld->SetClockCorrection( 1.0f );
        }

        UpdateDiscovery();
    }

    auto MultiplayerSystem::Leave() -> void {
        // A script that leaves while its actor is being shown would take that away under it.
        if ( mIsBusy ) {
            mWantsToLeave = true;
            return;
        }

        mWantsToLeave = false;

        if ( mSession.GetRole() != NetworkRole::eOffline ) {
            mSession.Leave();
            Forget( false );
        }
    }

    auto MultiplayerSystem::Host( const u16 port, const bool hasPlayer ) -> bool {
        const auto *flow{ mWorld ? GameFlowWorldSystem::Find( *mWorld ) : nullptr };

        if ( !mIsPlaying || !flow || mIsBusy ) {
            return false;
        }

        Leave();
        mSession.SetIdentity( MakeIdentity() );
        mSession.SetNeedsLogin( mNeedsLogin );
        mActors = eastl::make_unique<ActorReplicator>( *mWorld, mSchemas );
        mPrediction = eastl::make_unique<Prediction>( *mWorld );
        mHistory = eastl::make_unique<HitHistory>( *mWorld );
        const auto scene{ GetScenePath( *flow ) };

        if ( !mSession.Host( port, mSettings, hasPlayer, scene ) ) {
            Forget( false );
            return false;
        }

        mPort = port;
        mTick = 1;
        mLevelNumber = flow->GetLevelNumber();
        mSceneSince = GetNow();
        mSession.SetSceneReady();
        UpdateDiscovery();
        return true;
    }

    auto MultiplayerSystem::Connect( const eastl::string_view address ) -> bool {
        if ( !mIsPlaying || mIsBusy ) {
            return false;
        }

        Leave();
        mSession.SetIdentity( MakeIdentity() );

        if ( !mSession.Connect( address ) ) {
            return false;
        }

        mActors = eastl::make_unique<ActorReplicator>( *mWorld, mSchemas );
        mPrediction = eastl::make_unique<Prediction>( *mWorld );
        mHistory = eastl::make_unique<HitHistory>( *mWorld );
        return true;
    }

    auto MultiplayerSystem::ConnectLocally( MultiplayerSystem &server, const bool usesSockets ) -> bool {
        if ( !mIsPlaying || mIsBusy ) {
            return false;
        }

        Leave();
        mSession.SetIdentity( MakeIdentity() );

        if ( !mSession.ConnectLocally( server.mSession, usesSockets ) ) {
            return false;
        }

        mActors = eastl::make_unique<ActorReplicator>( *mWorld, mSchemas );
        mPrediction = eastl::make_unique<Prediction>( *mWorld );
        mHistory = eastl::make_unique<HitHistory>( *mWorld );
        mKeepsScene = true;
        return true;
    }

    auto MultiplayerSystem::OnEnded( const network::DisconnectReason reason, const eastl::string_view text ) -> void {
        const eastl::string sentence{ text.empty() ? Describe( reason ) : text };
        Forget( false );
        Announce( BehaviourMessage::eOnDisconnected, 0, sentence );
    }

    // ---------------------------------------------------------------- What scripts hear

    auto MultiplayerSystem::Announce( const BehaviourMessage message, const i32 player, const eastl::string_view text ) -> void {
        mAnnouncements.push_back( { .mMessage = message, .mPlayer = player, .mText = eastl::string{ text } } );
    }

    auto MultiplayerSystem::DeliverAnnouncements() -> void {
        auto *behaviours{ BehaviourWorldSystem::Find( *mWorld ) };

        if ( !behaviours ) {
            return;
        }

        // An owner is told a frame after the change, when a new actor has had its Start.
        for ( const auto actor: eastl::exchange( mOwnerChanges, mActors ? mActors->TakeOwnerChanges() : eastl::vector<u64>{} ) ) {
            behaviours->Notify( actor, BehaviourMessage::eOnOwnerChanged );
        }

        for ( const auto &announcement: eastl::exchange( mAnnouncements, {} ) ) {
            switch ( announcement.mMessage ) {
                case BehaviourMessage::eOnConnected:
                    behaviours->Broadcast( announcement.mMessage );
                    break;

                case BehaviourMessage::eOnDisconnected:
                    behaviours->Broadcast( announcement.mMessage, announcement.mText.c_str() );
                    break;

                default:
                    behaviours->Broadcast( announcement.mMessage, &announcement.mPlayer );
                    break;
            }
        }
    }

    auto MultiplayerSystem::OnPlayerJoined( const PlayerID player ) -> void {
        if ( IsServer() && player != mSession.GetLocalPlayer() ) {
            mActors->GetServer().AddPlayer( player );
        }

        Announce( BehaviourMessage::eOnPlayerJoined, player );
        UpdateDiscovery();
    }

    auto MultiplayerSystem::OnPlayerLeft( const PlayerID player ) -> void {
        if ( mActors ) {
            mActors->GetServer().RemovePlayer( player );
            mPrediction->RemovePlayer( player );
        }

        mGuests.erase( player );
        Announce( BehaviourMessage::eOnPlayerLeft, player );
        UpdateDiscovery();
    }

    auto MultiplayerSystem::OnPlayerReady( const PlayerID player ) -> void {
        Announce( BehaviourMessage::eOnPlayerReady, player );
    }

    auto MultiplayerSystem::OnLogin( const PlayerID player ) -> void {
        Announce( BehaviourMessage::eOnPlayerLogin, player );
    }

    // ---------------------------------------------------------------- Scenes

    auto MultiplayerSystem::OnScene( const eastl::string_view path ) -> void {
        auto *flow{ GameFlowWorldSystem::Find( *mWorld ) };

        if ( !mHasScene && !mAwaitsScene ) {
            Announce( BehaviourMessage::eOnConnected );
        }

        mActors->Reset( true );
        mPrediction->Reset();
        mLateCalls.clear();
        mHasScene = false;
        mAwaitsScene = true;
        mSceneSince = GetNow();

        if ( eastl::exchange( mKeepsScene, false ) ) {
            // UpdateScene sees another number at once.
            mLevelNumber = flow->GetLevelNumber() - 1;
            return;
        }

        mLevelNumber = flow->GetLevelNumber();
        flow->LoadScene( path, 0.0f, {} );
    }

    auto MultiplayerSystem::UpdateScene() -> void {
        const auto *flow{ GameFlowWorldSystem::Find( *mWorld ) };

        if ( !flow || flow->IsLoading() ) {
            return;
        }

        const bool hasChanged{ flow->GetLevelNumber() != mLevelNumber };

        if ( mSession.GetRole() == NetworkRole::eClient ) {
            if ( !mAwaitsScene ) {
                return;
            }

            if ( !hasChanged ) {
                mSession.Leave();
                OnEnded( network::DisconnectReason::eOtherProject, "The scene of the game could not be loaded." );
                return;
            }

            mLevelNumber = flow->GetLevelNumber();
            mAwaitsScene = false;
            mHasScene = true;
            mActors->HideScene();
            mSession.SetSceneReady();
            return;
        }

        if ( hasChanged ) {
            mLevelNumber = flow->GetLevelNumber();
            mSceneSince = GetNow();
            mActors->Reset( false );
            mPrediction->Reset();
            mHistory->Reset();
            mGuests.clear();
            mSession.ChangeScene( GetScenePath( *flow ) );
            mSession.SetSceneReady();
        }
    }

    auto MultiplayerSystem::IsEveryoneReady() const -> bool {
        const auto &players{ mSession.GetPlayers() };
        return GetNow() - mSceneSince > kSceneSeconds || eastl::all_of( players.begin(), players.end(), []( const NetworkPlayer &player ) { return player.mIsReady; } );
    }

    // ---------------------------------------------------------------- A frame

    auto MultiplayerSystem::Update( scene::WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mIsPlaying || frame.mState != scene::WorldState::ePlaying ) {
            return;
        }

        if ( mDiscovery ) {
            mDiscovery->Update();
        }

        TakeInMessages();

        if ( mWantsToLeave ) {
            Leave();
        }

        DeliverAnnouncements();
    }

    auto MultiplayerSystem::TakeInMessages() -> void {
        const Scoped busy{ mIsBusy, true };
        mSession.Update( GetNow() );

        if ( mSession.GetRole() != NetworkRole::eOffline ) {
            UpdateScene();
        }

        if ( mSession.GetRole() == NetworkRole::eClient && mHasScene && mHasClock ) {
            const auto usualGap{ 1.0 / ( mStep * mSession.GetSettings().mSendRate ) };
            mActors->Show( GetShownTick(), usualGap, mSession.GetLocalPlayer() );
        }
        else if ( mSession.IsServer() ) {
            mActors->Collect();
        }

        const auto now{ GetNow() };

        for ( const auto &call: eastl::exchange( mLateCalls, {} ) ) {
            if ( !RunCall( call ) && now - call.mSince < kLateCallSeconds ) {
                mLateCalls.push_back( call );
            }
        }
    }

    auto MultiplayerSystem::FixedUpdate( scene::WorldFrame &frame, const f32 step ) -> bool {
        ( void )frame;

        if ( !mIsPlaying ) {
            return false;
        }

        mStep = step;
        StepScripts( step );

        if ( mWantsToLeave ) {
            Leave();
        }

        return true;
    }

    auto MultiplayerSystem::StepScripts( const f32 step ) -> void {
        const Scoped busy{ mIsBusy, true };

        if ( const auto alone{ FindLocalScripts() }; !alone.empty() ) {
            Prediction{ *mWorld }.StepAlone( alone, step );
        }

        const auto player{ mSession.GetLocalPlayer() };

        if ( mSession.GetRole() == NetworkRole::eClient ) {
            if ( mHasScene && mHasClock ) {
                ++mTick;
                const Scoped acting{ mActing, player };
                mPrediction->StepOwner( mActors->GetPredicted( player ), mTick, step );
            }

            return;
        }

        if ( !mSession.IsServer() ) {
            return;
        }

        if ( !mGuests.empty() ) {
            mHistory->Record( mTick );
        }

        ++mTick;

        // Players can come and go while their scripts run.
        eastl::vector<PlayerID> ready{};

        for ( const auto &entry: mSession.GetPlayers() ) {
            if ( entry.mIsReady ) {
                ready.push_back( entry.mId );
            }
        }

        for ( const auto id: ready ) {
            const Scoped acting{ mActing, id };
            const auto scripts{ mActors->GetPredicted( id ) };

            if ( id == player ) {
                mPrediction->StepAlone( scripts, step );
            }
            else {
                mPrediction->StepPlayer( id, scripts, mTick, step );
            }
        }
    }

    auto MultiplayerSystem::LateUpdate( scene::WorldFrame &frame ) -> void {
        ( void )frame;

        if ( mIsPlaying && mSession.GetRole() != NetworkRole::eOffline ) {
            SendWhatIsDue();
        }
        else if ( mIsPlaying ) {
            HearChanges();
        }

        if ( mWantsToLeave ) {
            Leave();
        }
    }

    // Alone as well a script hears what has become of its replicated fields: it is the same script.
    auto MultiplayerSystem::HearChanges() -> void {
        const Scoped busy{ mIsBusy, true };
        const auto now{ GetNow() };

        if ( now - mSentTime < 1.0 / mSettings.mSendRate ) {
            return;
        }

        mSentTime = now;
        eastl::vector<u64> actors{};

        for ( auto [entity, network, behaviours, tag]: mWorld->GetRegistry().view<scene::NetworkActorComponent, scene::BehaviourComponent, scene::TagComponent>().each() ) {
            const auto id{ static_cast<u64>( tag.GetGuid() ) };
            auto &listener{ mListeners[id] };

            if ( !listener.mBinding || listener.mRevision != behaviours.GetRevision() ) {
                listener = {
                    .mRevision = behaviours.GetRevision(),
                    .mBinding = eastl::make_unique<ActorBinding>( *mWorld, id, mSchemas ),
                };
            }

            actors.push_back( id );
        }

        // A script can remove actors, or make some.
        for ( const auto id: actors ) {
            mListeners.at( id ).mBinding->HearChanges();
        }

        if ( mListeners.size() > actors.size() ) {
            erase_if( mListeners, [&]( const auto &entry ) { return mWorld->FindByID( entry.first ) == nullptr; } );
        }
    }

    auto MultiplayerSystem::SendWhatIsDue() -> void {
        const Scoped busy{ mIsBusy, true };
        const auto now{ GetNow() };
        const auto interval{ 1.0 / mSession.GetSettings().mSendRate };

        if ( mSession.IsServer() ) {
            const auto ticks{ static_cast<Tick>( eastl::max( std::lround( interval / mStep ), 1l ) ) };
            const bool isDue{ mTick - mSentTick >= ticks };

            // While the game is paused scripts still change things; a state needs a tick of its own.
            if ( !isDue && now - mSentTime < 2.0 * interval ) {
                return;
            }

            mTick += mTick == mSentTick ? 1 : 0;
            mSentTick = mTick;
            const auto seconds{ static_cast<f32>( eastl::min( now - mSentTime, 1.0 ) ) };
            mSentTime = now;
            SendToPlayers( seconds );
            TakeTraffic();
            return;
        }

        if ( mHasScene && now - mSentTime >= interval ) {
            mSentTime = now;
            SendToServer();
            TakeTraffic();
        }
    }

    auto MultiplayerSystem::FindLocalScripts() -> eastl::vector<PredictedScript> {
        const bool isAlone{ mSession.GetRole() == NetworkRole::eOffline };
        auto &registry{ mWorld->GetRegistry() };
        eastl::vector<PredictedScript> scripts{};

        for ( auto [entity, behaviours, tag]: registry.view<scene::BehaviourComponent, scene::TagComponent>().each() ) {
            auto &predicting{ mPredicting[tag.GetGuid()] };

            if ( predicting.mRevision != behaviours.GetRevision() ) {
                predicting = { .mRevision = behaviours.GetRevision() };

                for ( const auto &slot: behaviours.GetSlots() ) {
                    if ( mSchemas.Find( slot )->mPredicts ) {
                        predicting.mSlots.push_back( slot.mId );
                    }
                }
            }

            if ( predicting.mSlots.empty() || !tag.IsActive() || ( !isAlone && registry.all_of<scene::NetworkActorComponent>( entity ) ) ) {
                continue;
            }

            for ( const auto id: predicting.mSlots ) {
                if ( const auto *slot{ behaviours.Find( id ) }; slot && slot->mEnabled ) {
                    scripts.push_back( { .mActor = tag.GetGuid(), .mSlot = id } );
                }
            }
        }

        return scripts;
    }

    // ---------------------------------------------------------------- The server sends

    auto MultiplayerSystem::SendToPlayers( const f32 seconds ) -> void {
        MKT_BEGIN_PROFILER();

        mActors->Capture( mTick );

        for ( const auto &player: mSession.GetPlayers() ) {
            const auto guest{ mGuests.find( player.mId ) };

            if ( !player.mIsReady || guest == mGuests.end() ) {
                continue;
            }

            // It is where its actor is; without one, where it looks from.
            auto view{ guest->second.mView };
            view.mTeam = player.mTeam;

            for ( auto [entity, network, transform]: mWorld->GetRegistry().view<scene::NetworkActorComponent, scene::TransformComponent>().each() ) {
                if ( network.mOwner == player.mId ) {
                    view.mPosition = transform.GetWorldPose().mPosition;
                    view.mIsKnown = true;
                    break;
                }
            }

            mActors->GetServer().Write( player.mId, view, mTick, seconds, mSession.GetSettings().mBytesPerSecond,
                [&]( const ByteView bytes ) { mSession.SendReplicationEvent( player.mId, bytes ); },
                [&]( const ByteView bytes ) { mSession.SendReplicationState( player.mId, bytes ); } );

            ByteWriter writer{};
            const auto lead{ mPrediction->GetLead( player.mId, mTick ) };
            writer.WriteUnsigned( mTick );
            writer.WriteByte( lead ? 1 : 0 );
            writer.WriteSigned( lead.value_or( 0 ) );
            mPrediction->WriteResults( mActors->GetPredicted( player.mId ), writer );
            mSession.SendServerTick( player.mId, writer.GetBytes() );
        }
    }

    auto MultiplayerSystem::OnClientTick( const PlayerID player, ByteReader &reader ) -> void {
        const auto sequence{ static_cast<u32>( reader.ReadUnsigned() ) };
        const auto earlier{ reader.ReadFixed32() };
        const auto introductions{ static_cast<u32>( reader.ReadUnsigned() ) };
        const auto delay{ static_cast<f64>( reader.ReadUnsigned() ) / kTickParts };
        PlayerView view{ .mIsKnown = reader.ReadByte() != 0 };

        if ( view.mIsKnown ) {
            for ( i32 axis{}; axis < 3; ++axis ) {
                view.mPosition[axis] = static_cast<f64>( reader.ReadSigned() );
            }

            for ( i32 axis{}; axis < 3; ++axis ) {
                view.mDirection[axis] = static_cast<f32>( reader.ReadSigned() ) / 100.0f;
            }
        }

        if ( reader.HasFailed() || !mPrediction->ReadInputs( player, reader, mTick ) ) {
            return;
        }

        mActors->GetServer().Confirm( player, sequence, earlier, introductions );

        mGuests[player] = {
            .mView = view,
            .mDelay = eastl::min( delay, GetMostRewind() ),
        };
    }

    // ---------------------------------------------------------------- A client sends and follows

    auto MultiplayerSystem::SendToServer() -> void {
        ByteWriter writer{};
        mActors->GetClient().WriteConfirmation( writer );
        writer.WriteUnsigned( static_cast<u64>( eastl::max( std::round( ( mTick - GetShownTick() ) * kTickParts ), 0.0 ) ) );
        const auto *camera{ mWorld->GetMainCamera() };
        writer.WriteByte( camera ? 1 : 0 );

        if ( camera ) {
            const auto pose{ camera->GetComponent<scene::TransformComponent>().GetWorldPose() };
            const auto forward{ -glm::normalize( pose.mBasis[2] ) };

            for ( i32 axis{}; axis < 3; ++axis ) {
                writer.WriteSigned( std::llround( pose.mPosition[axis] ) );
            }

            for ( i32 axis{}; axis < 3; ++axis ) {
                writer.WriteSigned( std::lround( forward[axis] * 100.0f ) );
            }
        }

        mPrediction->KeepResult();
        mPrediction->WriteInputs( writer );
        mSession.SendClientTick( writer.GetBytes() );
    }

    auto MultiplayerSystem::OnReplicationEvent( ByteReader &reader ) -> void {
        if ( mHasScene && !mActors->GetClient().ReadEvent( reader, *mActors ) ) {
            MKT_CORE_LOGGER_WARN( "Network: the server introduced an actor in a way that makes no sense." );
        }
    }

    auto MultiplayerSystem::OnReplicationState( ByteReader &reader ) -> void {
        if ( mHasScene ) {
            ( void )mActors->GetClient().ReadState( reader, *mActors );
        }
    }

    auto MultiplayerSystem::OnServerTick( ByteReader &reader ) -> void {
        const auto tick{ static_cast<Tick>( reader.ReadUnsigned() ) };
        const bool hasLead{ reader.ReadByte() != 0 };
        const auto lead{ static_cast<i32>( reader.ReadSigned() ) };

        if ( reader.HasFailed() || !mHasScene ) {
            return;
        }

        const Scoped acting{ mActing, mSession.GetLocalPlayer() };
        ( void )mPrediction->ReadResults( reader, mActors->GetPredicted( mSession.GetLocalPlayer() ), tick, mStep );
        FollowClock( tick, lead, hasLead );
    }

    auto MultiplayerSystem::FollowClock( const Tick server, const i32 lead, const bool hasLead ) -> void {
        const auto now{ GetNow() };
        const auto statistics{ mSession.GetStatistics( kNobody ) };
        const auto wanted{ kWantedLead + eastl::min( static_cast<f64>( statistics.mJitter / mStep ), kMostExtraLead ) };
        const auto clock{ server - now / mStep };

        if ( !mHasClock ) {
            mHasClock = true;
            mServerClock = clock;
            mTick = server + static_cast<Tick>( std::ceil( statistics.mRoundTrip * 0.5 / mStep + wanted ) );
            mLead = wanted;
            mLeadSince = now + statistics.mRoundTrip + 0.25;
            return;
        }

        const auto difference{ clock - mServerClock };
        mServerClock += std::abs( difference ) > kClockJump ? difference : difference * ( difference > 0.0 ? kClockShareUp : kClockShareDown );

        // After a jump the answers are still about the time before.
        if ( !hasLead || now < mLeadSince ) {
            return;
        }

        mLead += ( lead - mLead ) * kLeadShare;
        const auto error{ mLead - wanted };

        if ( std::abs( lead - wanted ) > kJumpTicks ) {
            mTick = static_cast<Tick>( static_cast<i64>( mTick ) - std::llround( lead - wanted ) );
            mLead = wanted;
            mLeadSince = now + statistics.mRoundTrip + 0.25;
            mWorld->SetClockCorrection( 1.0f );
            return;
        }

        mWorld->SetClockCorrection( static_cast<f32>( 1.0 - eastl::clamp( error * kCorrectionPerTick, -kMostCorrection, kMostCorrection ) ) );
    }

    // What a player can't have seen, it can't have shot at.
    auto MultiplayerSystem::GetMostRewind() const -> f64 {
        return ( mSession.GetSettings().mInterpolationDelay + kMostRewind ) / mStep;
    }

    auto MultiplayerSystem::GetShownTick() const -> f64 {
        return mServerClock + ( GetNow() - mSession.GetSettings().mInterpolationDelay ) / mStep;
    }

    // ---------------------------------------------------------------- Calls

    auto MultiplayerSystem::FindCall( const u64 actor, const u64 slot, const eastl::string_view method, const bool isForServer, u8 &script, u8 &call ) -> const scripting::BehaviourCall * {
        const auto *found{ mWorld->FindByID( actor ) };

        if ( !found || !found->HasComponent<scene::BehaviourComponent>() ) {
            return nullptr;
        }

        const auto slots{ found->GetComponent<scene::BehaviourComponent>().GetSlots() };

        for ( usize index{}; index < slots.size(); ++index ) {
            if ( slots[index].mId != slot ) {
                continue;
            }

            // The schema outlives this: the cache keeps it.
            const auto &calls{ mSchemas.Find( slots[index] )->mCalls };
            const auto named{ eastl::find_if( calls.begin(), calls.end(), [&]( const scripting::BehaviourCall &candidate ) {
                return candidate.mName == method && candidate.mIsForServer == isForServer;
            } ) };

            if ( named == calls.end() ) {
                return nullptr;
            }

            script = static_cast<u8>( index );
            call = static_cast<u8>( named - calls.begin() );
            return named;
        }

        return nullptr;
    }

    MKT_NODISCARD static auto WriteCall( ByteWriter writer, const NetworkID actor, const u8 script, const u8 call, const eastl::string_view arguments ) -> Bytes {
        writer.WriteUnsigned( actor );
        writer.WriteByte( script );
        writer.WriteByte( call );
        writer.WriteBlock( PackJson( arguments ) );
        return writer.GetBytes();
    }

    auto MultiplayerSystem::CallServer( const u64 actor, const u64 slot, const eastl::string_view method, const eastl::string_view arguments ) -> void {
        u8 script{};
        u8 call{};
        const auto *found{ FindCall( actor, slot, method, true, script, call ) };

        if ( !found ) {
            scripting::ThrowScriptError( "the behaviour has no ServerCall of this name" );
        }

        const auto player{ GetLocalPlayer() };
        const auto *replicated{ mActors ? mActors->FindActor( actor ) : nullptr };
        const auto role{ mSession.GetRole() };

        if ( role != NetworkRole::eOffline && role != NetworkRole::eServer && found->mRequiresOwner && ( !replicated || replicated->mOwner != player ) ) {
            scripting::ThrowScriptError( "only the actor's owner may call this; RequiresOwner = false lets everybody" );
        }

        if ( role != NetworkRole::eClient ) {
            const Scoped caller{ mCaller, player };
            const Scoped acting{ mActing, player };
            ( void )BehaviourWorldSystem::Find( *mWorld )->Invoke( actor, slot, method, arguments );
            return;
        }

        if ( !replicated ) {
            scripting::ThrowScriptError( "the actor needs a NetworkActor component" );
        }

        // With the moment it shows: a shot is for what the player saw, however long the call travels.
        ByteWriter writer{};
        writer.WriteUnsigned( static_cast<u64>( eastl::max( std::round( GetShownTick() * kTickParts ), 0.0 ) ) );
        const auto bytes{ WriteCall( eastl::move( writer ), replicated->mID, script, call, arguments ) };

        if ( bytes.size() > kMostPlayerCallBytes ) {
            scripting::ThrowScriptError( "a ServerCall takes 1 KB of arguments at most" );
        }

        mSession.SendCall( kNobody, bytes, found->mIsReliable ? network::NetworkDelivery::eReliable : network::NetworkDelivery::eUnreliable );
    }

    auto MultiplayerSystem::CallClients( const PlayerID player, const u64 actor, const u64 slot, const eastl::string_view method, const eastl::string_view arguments ) -> void {
        u8 script{};
        u8 call{};
        const auto *found{ FindCall( actor, slot, method, false, script, call ) };

        if ( !found ) {
            scripting::ThrowScriptError( "the behaviour has no ClientCall of this name" );
        }

        if ( !IsServer() ) {
            scripting::ThrowScriptError( "only the server makes ClientCalls" );
        }

        const auto *replicated{ mActors ? mActors->FindActor( actor ) : nullptr };

        if ( mSession.IsServer() && !replicated && !mWorld->FindByID( actor )->HasComponent<scene::NetworkActorComponent>() ) {
            scripting::ThrowScriptError( "the actor needs a NetworkActor component" );
        }

        if ( replicated ) {
            const auto bytes{ WriteCall( ByteWriter{}, replicated->mID, script, call, arguments ) };

            if ( bytes.size() > kMostCallBytes ) {
                scripting::ThrowScriptError( "a ClientCall takes 16 KB of arguments at most" );
            }

            for ( const auto &entry: mSession.GetPlayers() ) {
                const bool isMeant{ player == kNobody || player == entry.mId };

                if ( isMeant && entry.mId != mSession.GetLocalPlayer() && mActors->GetServer().IsKnown( entry.mId, replicated->mID ) ) {
                    mSession.SendCall( entry.mId, bytes, found->mIsReliable ? network::NetworkDelivery::eReliable : network::NetworkDelivery::eUnreliable );
                }
            }
        }

        const auto local{ GetLocalPlayer() };

        if ( local != kNobody && ( player == kNobody || player == local ) ) {
            ( void )BehaviourWorldSystem::Find( *mWorld )->Invoke( actor, slot, method, arguments );
        }
    }

    auto MultiplayerSystem::OnCall( const PlayerID player, ByteReader &reader ) -> void {
        const auto shown{ player != kNobody ? static_cast<f64>( reader.ReadUnsigned() ) / kTickParts : 0.0 };
        LateCall call{
            .mActor = static_cast<NetworkID>( reader.ReadUnsigned() ),
            .mScript = reader.ReadByte(),
            .mCall = reader.ReadByte(),
            .mSince = GetNow(),
        };
        const auto arguments{ UnpackJson( reader.ReadBlock( player == kNobody ? kMostCallBytes : kMostPlayerCallBytes ) ) };

        if ( reader.HasFailed() || !arguments ) {
            return;
        }

        call.mArguments = *arguments;

        if ( player == kNobody ) {
            if ( mHasScene && !RunCall( call ) ) {
                mLateCalls.push_back( eastl::move( call ) );
            }

            return;
        }

        // Whatever a player sends: the actor exists for it, the call is one for the server, and it may make it.
        const auto *replicated{ mActors->Find( call.mActor ) };
        const auto *script{ replicated && call.mScript < replicated->mBinding->GetScripts().size() ? &replicated->mBinding->GetScripts()[call.mScript] : nullptr };
        const auto *found{ script && call.mCall < script->mSchema->mCalls.size() ? &script->mSchema->mCalls[call.mCall] : nullptr };

        if ( !found || !found->mIsForServer || !mActors->GetServer().IsKnown( player, call.mActor ) || ( found->mRequiresOwner && replicated->mOwner != player ) ) {
            return;
        }

        const Scoped caller{ mCaller, player };
        const Scoped acting{ mActing, player };
        const Scoped<eastl::optional<f64>> seen{ mSeenTick, eastl::clamp( shown, mTick - GetMostRewind(), static_cast<f64>( mTick ) ) };
        ( void )BehaviourWorldSystem::Find( *mWorld )->Invoke( replicated->mActor, script->mSlot, found->mName, call.mArguments );
    }

    // On a client: what the server calls.
    auto MultiplayerSystem::RunCall( const LateCall &call ) -> bool {
        const auto *replicated{ mActors ? mActors->Find( call.mActor ) : nullptr };
        auto *behaviours{ BehaviourWorldSystem::Find( *mWorld ) };

        if ( !replicated || !replicated->mBinding || !behaviours || call.mScript >= replicated->mBinding->GetScripts().size() ) {
            return false;
        }

        const auto &script{ replicated->mBinding->GetScripts()[call.mScript] };

        if ( call.mCall >= script.mSchema->mCalls.size() || script.mSchema->mCalls[call.mCall].mIsForServer ) {
            return true;
        }

        if ( !behaviours->HasInstance( replicated->mActor, script.mSlot ) ) {
            return false;
        }

        ( void )behaviours->Invoke( replicated->mActor, script.mSlot, script.mSchema->mCalls[call.mCall].mName, call.mArguments );
        return true;
    }

    auto MultiplayerSystem::Cast( HitQuery query ) -> eastl::optional<Hit> {
        // The server shoots for a player who saw everybody else a little in the past.
        const auto guest{ mGuests.find( mActing ) };

        if ( mSession.IsServer() && guest != mGuests.end() ) {
            query.mTick = mSeenTick.value_or( mTick - guest->second.mDelay );
        }

        return mHistory ? mHistory->Cast( query ) : HitHistory{ *mWorld }.Cast( query );
    }

    // ---------------------------------------------------------------- The local network

    auto MultiplayerSystem::UpdateDiscovery() -> void {
        const bool isOpen{ mSession.IsServer() && mPort != 0 && !mAnnouncedName.empty() };

        if ( !isOpen && !mDiscovery ) {
            return;
        }

        if ( !mDiscovery ) {
            mDiscovery = eastl::make_unique<LanDiscovery>( MakeIdentity().mGame );
        }

        mDiscovery->Announce( {
            .mName = isOpen ? mAnnouncedName : eastl::string{},
            .mPort = mPort,
            .mPlayers = static_cast<u32>( mSession.GetPlayers().size() ),
            .mMostPlayers = mSession.GetSettings().mMostPlayers,
        } );
    }

    auto MultiplayerSystem::SetAnnouncedName( const eastl::string_view name ) -> void {
        mAnnouncedName = name;
        UpdateDiscovery();
    }

    auto MultiplayerSystem::SearchGames() -> void {
        if ( !mDiscovery ) {
            mDiscovery = eastl::make_unique<LanDiscovery>( MakeIdentity().mGame );
        }

        mDiscovery->Search();
    }

    auto MultiplayerSystem::GetFoundGames() const -> const eastl::vector<FoundGame> & {
        static const eastl::vector<FoundGame> sNone{};
        return mDiscovery ? mDiscovery->GetGames() : sNone;
    }

    // ---------------------------------------------------------------- What it knows

    auto MultiplayerSystem::SetSettings( const NetworkSettings &settings ) -> void {
        mSettings = settings;
    }

    auto MultiplayerSystem::SetName( const eastl::string_view name ) -> void {
        mIdentity.mName = name;
    }

    auto MultiplayerSystem::SetLogin( const eastl::string_view login ) -> void {
        mIdentity.mLogin = login;
    }

    auto MultiplayerSystem::SetNeedsLogin( const bool needsLogin ) -> void {
        mNeedsLogin = needsLogin;
        mSession.SetNeedsLogin( needsLogin );
    }

    auto MultiplayerSystem::AcceptPlayer( const PlayerID player ) -> void {
        mSession.AcceptPlayer( player );
    }

    auto MultiplayerSystem::Kick( const PlayerID player, const eastl::string_view reason ) -> void {
        const auto *found{ mSession.FindPlayer( player ) };
        mSession.Kick( player, found && found->mIsWaiting ? network::DisconnectReason::eRefused : network::DisconnectReason::eKicked, reason );
    }

    auto MultiplayerSystem::SetTeam( const PlayerID player, const u8 team ) -> void {
        mSession.SetTeam( player, team );
    }

    auto MultiplayerSystem::GetRole() const -> NetworkRole {
        return mSession.GetRole();
    }

    auto MultiplayerSystem::IsJoining() const -> bool {
        return mSession.IsJoining();
    }

    auto MultiplayerSystem::IsServer() const -> bool {
        return mSession.GetRole() != NetworkRole::eClient;
    }

    auto MultiplayerSystem::GetLocalPlayer() const -> PlayerID {
        return mSession.GetRole() == NetworkRole::eOffline ? kHostPlayer : mSession.GetLocalPlayer();
    }

    auto MultiplayerSystem::GetCaller() const -> PlayerID {
        return mCaller;
    }

    auto MultiplayerSystem::IsReplaying() const -> bool {
        return mPrediction && mPrediction->IsReplaying();
    }

    auto MultiplayerSystem::NeedsLogin() const -> bool {
        return mNeedsLogin;
    }

    auto MultiplayerSystem::GetName() const -> const eastl::string & {
        return mIdentity.mName;
    }

    auto MultiplayerSystem::GetLogin() const -> const eastl::string & {
        return mIdentity.mLogin;
    }

    auto MultiplayerSystem::GetAnnouncedName() const -> const eastl::string & {
        return mAnnouncedName;
    }

    auto MultiplayerSystem::GetSettings() const -> const NetworkSettings & {
        return mSettings;
    }

    auto MultiplayerSystem::GetSession() const -> const NetworkSession & {
        return mSession;
    }

    auto MultiplayerSystem::GetCorrectionCount() const -> u64 {
        return mPrediction ? mPrediction->GetCorrectionCount() : 0;
    }

    auto MultiplayerSystem::FindActor( const u64 actor ) const -> const ReplicatedActor * {
        return mActors ? mActors->FindActor( actor ) : nullptr;
    }

    auto MultiplayerSystem::GetActorReports() -> eastl::vector<ActorReport> {
        eastl::vector<ActorReport> reports{};

        if ( !mActors ) {
            return reports;
        }

        for ( const auto *actor: mActors->GetActors() ) {
            auto statistics{ mActors->GetServer().GetStatistics( actor->mID ) };
            reports.push_back( {
                .mActor = actor->mActor,
                .mID = actor->mID,
                .mOwner = actor->mOwner,
                .mPlayers = statistics.mPlayers,
                .mBytes = statistics.mBytes,
                .mNames = actor->mBinding ? actor->mBinding->GetValueNames() : eastl::vector<eastl::string>{},
                .mValueBytes = eastl::move( statistics.mValueBytes ),
            } );
        }

        return reports;
    }

    auto MultiplayerSystem::TakeTraffic() -> void {
        const auto sent{ mSession.GetSentBytes() };
        const auto received{ mSession.GetReceivedBytes() };
        mTraffic.push_back( {
            .mSent = static_cast<u32>( sent - eastl::exchange( mTrafficSent, sent ) ),
            .mReceived = static_cast<u32>( received - eastl::exchange( mTrafficReceived, received ) ),
        } );

        while ( mTraffic.size() > kMostTrafficSamples ) {
            mTraffic.pop_front();
        }
    }

    auto MultiplayerSystem::GetTraffic() const -> const eastl::deque<TrafficSample> & {
        return mTraffic;
    }

}// namespace mikoto::multiplayer
