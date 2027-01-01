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

#include <glm/geometric.hpp>

#include <Assets/Prefab.hh>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Multiplayer/ActorReplicator.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Scripting/Api/PrefabFiles.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>

namespace mikoto::multiplayer {

    using namespace mikoto::core;

    // How an introduction begins.
    static constexpr u8 kIsThere{ 0 };  // in the scene, or part of a prefab that came before
    static constexpr u8 kIsPrefab{ 1 };

    static constexpr usize kMostPathBytes{ 1024 };

    ActorReplicator::ActorReplicator( scene::World &world, SchemaCache &schemas )
        : mWorld{ world },
          mSchemas{ schemas } {
    }

    auto ActorReplicator::Reset( const bool removesActors ) -> void {
        for ( auto &[id, record]: mRecords ) {
            SetFollowsServer( record, false );

            if ( removesActors && record.mIsMade && mWorld.FindByID( record.mActor.mActor ) ) {
                mWorld.RemoveActor( record.mActor.mActor );
            }
        }

        mRecords.clear();
        mByActor.clear();
        mOwnerChanges.clear();
        mPrefabParts.clear();
        mUnknown.clear();
        mServer.Clear();
        mClient.Clear();
        mNextID = 1;
    }

    auto ActorReplicator::GetServer() -> ReplicationServer & {
        return mServer;
    }

    auto ActorReplicator::GetClient() -> ReplicationClient & {
        return mClient;
    }

    auto ActorReplicator::Find( const NetworkID actor ) const -> const ReplicatedActor * {
        const auto found{ mRecords.find( actor ) };
        return found != mRecords.end() ? &found->second.mActor : nullptr;
    }

    auto ActorReplicator::FindActor( const u64 actor ) const -> const ReplicatedActor * {
        const auto found{ mByActor.find( actor ) };
        return found != mByActor.end() ? Find( found->second ) : nullptr;
    }

    auto ActorReplicator::GetActors() const -> eastl::vector<const ReplicatedActor *> {
        eastl::vector<const ReplicatedActor *> actors{};

        for ( const auto &[id, record]: mRecords ) {
            actors.push_back( &record.mActor );
        }

        eastl::sort( actors.begin(), actors.end(), []( const ReplicatedActor *a, const ReplicatedActor *b ) { return a->mID < b->mID; } );
        return actors;
    }

    auto ActorReplicator::GetPredicted( const PlayerID player ) const -> eastl::vector<PredictedScript> {
        eastl::vector<PredictedScript> scripts{};

        for ( const auto &[id, record]: mRecords ) {
            const auto &entry{ record.mActor };

            if ( !entry.mPredicts || entry.mOwner != player || player == kNobody || !entry.mBinding ) {
                continue;
            }

            const auto *actor{ entry.mBinding->GetActor() };

            if ( !actor || !actor->GetComponent<scene::TagComponent>().IsActive() || !actor->HasComponent<scene::BehaviourComponent>() ) {
                continue;
            }

            const auto &own{ entry.mBinding->GetScripts() };

            for ( usize index{}; index < own.size(); ++index ) {
                const auto *slot{ own[index].mSchema->mPredicts ? actor->GetComponent<scene::BehaviourComponent>().Find( own[index].mSlot ) : nullptr };

                if ( slot && slot->mEnabled ) {
                    scripts.push_back( {
                        .mActor = entry.mActor,
                        .mSlot = own[index].mSlot,
                        .mNetworkID = id,
                        .mIndex = static_cast<u8>( index ),
                        .mOwner = player,
                        .mBinding = entry.mBinding.get(),
                    } );
                }
            }
        }

        eastl::sort( scripts.begin(), scripts.end(), []( const PredictedScript &a, const PredictedScript &b ) {
            return a.mNetworkID != b.mNetworkID ? a.mNetworkID < b.mNetworkID : a.mIndex < b.mIndex;
        } );
        return scripts;
    }

    auto ActorReplicator::TakeOwnerChanges() -> eastl::vector<u64> {
        return eastl::exchange( mOwnerChanges, {} );
    }

    auto ActorReplicator::Bind( Record &record ) -> void {
        auto &entry{ record.mActor };
        entry.mBinding = eastl::make_unique<ActorBinding>( mWorld, entry.mActor, mSchemas );
        const auto &scripts{ entry.mBinding->GetScripts() };
        entry.mPredicts = eastl::any_of( scripts.begin(), scripts.end(), []( const ActorBinding::Script &script ) { return script.mSchema->mPredicts; } );
        mByActor[entry.mActor] = entry.mID;
    }

    // ---------------------------------------------------------------- The server

    auto ActorReplicator::Introduce( const scene::Actor &actor ) const -> Bytes {
        const auto id{ static_cast<u64>( actor.GetComponent<scene::TagComponent>().GetGuid() ) };
        const auto &network{ actor.GetComponent<scene::NetworkActorComponent>() };
        ByteWriter writer{};

        if ( network.mIsInScene || mPrefabParts.contains( id ) ) {
            writer.WriteByte( kIsThere );
            writer.WriteFixed64( id );
            return writer.GetBytes();
        }

        const auto *prefab{ actor.HasComponent<scene::PrefabInstanceComponent>() ? &actor.GetComponent<scene::PrefabInstanceComponent>() : nullptr };

        if ( !prefab || prefab->GetSourcePath().IsEmpty() || network.mPrefabActors.empty() ) {
            return {};
        }

        writer.WriteByte( kIsPrefab );
        writer.WriteFixed64( id );
        writer.WriteText( scripting::ProjectScripts::MakeRelative( prefab->GetSourcePath() ) );
        writer.WriteUnsigned( network.mPrefabActors.size() );

        for ( const auto part: network.mPrefabActors ) {
            writer.WriteFixed64( part );
        }

        return writer.GetBytes();
    }

    auto ActorReplicator::Collect() -> void {
        MKT_BEGIN_PROFILER();

        for ( auto entry{ mRecords.begin() }; entry != mRecords.end(); ) {
            if ( mWorld.FindByID( entry->second.mActor.mActor ) ) {
                ++entry;
                continue;
            }

            mServer.RemoveActor( entry->first );
            mByActor.erase( entry->second.mActor.mActor );
            entry = mRecords.erase( entry );
        }

        auto &registry{ mWorld.GetRegistry() };
        eastl::vector<scene::Actor *> found{};

        for ( auto [entity, network, tag]: registry.view<scene::NetworkActorComponent, scene::TagComponent>().each() ) {
            const auto id{ static_cast<u64>( tag.GetGuid() ) };

            if ( const auto known{ mByActor.find( id ) }; known != mByActor.end() ) {
                auto &entry{ mRecords.at( known->second ).mActor };

                if ( entry.mOwner != network.mOwner ) {
                    entry.mOwner = network.mOwner;
                    mOwnerChanges.push_back( id );
                }

                continue;
            }

            if ( auto *actor{ mUnknown.contains( id ) ? nullptr : mWorld.FindByHandle( entity ) } ) {
                found.push_back( actor );
                mPrefabParts.insert( network.mPrefabActors.begin(), network.mPrefabActors.end() );

                // The first one makes the others.
                if ( !network.mPrefabActors.empty() ) {
                    mPrefabParts.erase( id );
                }
            }
        }

        // What makes others comes before them.
        eastl::stable_sort( found.begin(), found.end(), []( const scene::Actor *a, const scene::Actor *b ) {
            return a->GetComponent<scene::NetworkActorComponent>().mPrefabActors.size() > b->GetComponent<scene::NetworkActorComponent>().mPrefabActors.size();
        } );

        for ( const auto *actor: found ) {
            const auto id{ static_cast<u64>( actor->GetComponent<scene::TagComponent>().GetGuid() ) };
            auto introduction{ Introduce( *actor ) };

            if ( introduction.empty() ) {
                mUnknown.insert( id );
                MKT_CORE_LOGGER_WARN( "Network: '{}' has a NetworkActor but is neither in the scene nor made from a prefab file, so other machines can't have it.",
                    actor->GetComponent<scene::TagComponent>().GetTag() );
                continue;
            }

            const auto number{ mNextID++ };
            auto &record{ mRecords[number] };
            record.mActor = {
                .mID = number,
                .mActor = id,
                .mOwner = actor->GetComponent<scene::NetworkActorComponent>().mOwner,
            };
            Bind( record );
            mServer.AddActor( number, eastl::move( introduction ) );

            if ( record.mActor.mOwner != kNobody ) {
                mOwnerChanges.push_back( id );
            }
        }
    }

    auto ActorReplicator::Capture( const Tick tick ) -> void {
        MKT_BEGIN_PROFILER();

        // Taking a value can run a script, which can remove an actor or make one.
        for ( const auto *entry: GetActors() ) {
            const auto *actor{ entry->mBinding->GetActor() };

            if ( !actor ) {
                continue;
            }

            const auto &network{ actor->GetComponent<scene::NetworkActorComponent>() };
            mServer.SetRules( entry->mID, {
                .mRelevance = network.mRelevance,
                .mRange = network.mRange,
                .mPriority = network.mPriority,
                .mOwner = network.mOwner,
                .mTeam = network.mTeam,
            } );
            const auto position{ actor->GetComponent<scene::TransformComponent>().GetWorldPose().mPosition };
            mServer.SetValues( entry->mID, tick, position, entry->mBinding->Capture() );
        }
    }

    // ---------------------------------------------------------------- A client

    auto ActorReplicator::HideScene() -> void {
        for ( auto [entity, network, tag]: mWorld.GetRegistry().view<scene::NetworkActorComponent, scene::TagComponent>().each() ) {
            if ( network.mIsInScene && !mByActor.contains( tag.GetGuid() ) ) {
                tag.SetActive( false );
            }
        }
    }

    auto ActorReplicator::OnIntroduced( const NetworkID actor, const ByteView introduction, const Tick tick, const ActorValues &values ) -> void {
        ( void )tick;
        ByteReader reader{ introduction };
        const auto kind{ reader.ReadByte() };
        const auto id{ reader.ReadFixed64() };
        const eastl::string path{ kind == kIsPrefab ? reader.ReadText( kMostPathBytes ) : eastl::string_view{} };
        eastl::vector<u64> parts{};

        for ( usize left{ kind == kIsPrefab ? reader.ReadCount() : 0 }; left != 0; --left ) {
            parts.push_back( reader.ReadFixed64() );
        }

        if ( reader.HasFailed() ) {
            return;
        }

        auto &record{ mRecords[actor] };
        record = {};
        record.mActor = {
            .mID = actor,
            .mActor = id,
        };

        if ( kind == kIsPrefab && !mWorld.FindByID( id ) ) {
            try {
                record.mIsMade = scripting::api::LoadPrefab( path ).Instantiate( mWorld, { .mActorIDs = parts } ) != nullptr;
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "Network: the server's '{}' can't be made: {}", path, error.what() );
            }
        }

        if ( values.size() < kCommonValueCount ) {
            return;
        }

        // Before anything that may come.
        record.mMovement.Add( 0.0, {
            .mPosition = UnpackPosition( values[static_cast<usize>( CommonValue::ePosition )] ),
            .mRotation = UnpackRotation( values[static_cast<usize>( CommonValue::eRotation )] ),
        }, mUsualGap );

        for ( usize value{ static_cast<usize>( CommonValue::eScale ) }; value < values.size(); ++value ) {
            record.mWaiting.push_back( { .mTick = 0, .mValue = value, .mBytes = values[value] } );
        }
    }

    auto ActorReplicator::OnLeft( const NetworkID actor, const bool isGone ) -> void {
        const auto found{ mRecords.find( actor ) };

        if ( found == mRecords.end() ) {
            return;
        }

        auto &record{ found->second };
        const auto id{ record.mActor.mActor };
        SetFollowsServer( record, false );

        if ( auto *here{ mWorld.FindByID( id ) } ) {
            if ( isGone || record.mIsMade ) {
                mWorld.RemoveActor( id );
            }
            else {
                here->GetComponent<scene::TagComponent>().SetActive( false );
            }
        }

        mByActor.erase( id );
        mRecords.erase( found );
    }

    auto ActorReplicator::OnValue( const NetworkID actor, const usize value, const Tick tick, const ByteView bytes ) -> void {
        const auto found{ mRecords.find( actor ) };

        if ( found == mRecords.end() ) {
            return;
        }

        auto &record{ found->second };

        // Places are blended; everything else happens when its time has come, together with them.
        const auto latest{ record.mMovement.GetLatest() };

        if ( value == static_cast<usize>( CommonValue::ePosition ) ) {
            record.mMovement.Add( tick, { .mPosition = UnpackPosition( bytes ), .mRotation = latest ? latest->mRotation : quat{ 1.0f, 0.0f, 0.0f, 0.0f } }, mUsualGap );
        }
        else if ( value == static_cast<usize>( CommonValue::eRotation ) ) {
            record.mMovement.Add( tick, { .mPosition = latest ? latest->mPosition : double3{}, .mRotation = UnpackRotation( bytes ) }, mUsualGap );
        }
        else {
            record.mWaiting.push_back( { .mTick = tick, .mValue = value, .mBytes = Bytes( bytes.begin(), bytes.end() ) } );
        }
    }

    auto ActorReplicator::Show( const f64 tick, const f64 usualGap, const PlayerID player ) -> void {
        MKT_BEGIN_PROFILER();

        mUsualGap = usualGap;

        // Showing a value can run a script, but on a client only messages make or remove records.
        for ( auto &[id, record]: mRecords ) {
            auto &entry{ record.mActor };

            if ( !entry.mBinding && mWorld.FindByID( entry.mActor ) ) {
                Bind( record );
            }

            if ( entry.mBinding && entry.mBinding->GetActor() ) {
                ShowActor( record, tick, player );
            }
        }
    }

    auto ActorReplicator::ShowActor( Record &record, const f64 tick, const PlayerID player ) -> void {
        auto &entry{ record.mActor };
        auto &waiting{ record.mWaiting };
        const auto isPredicted{ [&] { return entry.mPredicts && entry.mOwner == player && player != kNobody; } };

        // In the order they were sent; the list is short, and empty for what stands around.
        eastl::stable_sort( waiting.begin(), waiting.end(), []( const WaitingValue &a, const WaitingValue &b ) { return a.mTick < b.mTick; } );
        const auto due{ eastl::find_if( waiting.begin(), waiting.end(), [&]( const WaitingValue &value ) { return value.mTick > tick; } ) };
        const eastl::vector<WaitingValue> now( waiting.begin(), due );
        waiting.erase( waiting.begin(), due );

        for ( const auto &value: now ) {
            // Whose it is decides what else counts.
            if ( value.mValue == static_cast<usize>( CommonValue::eOwner ) ) {
                ApplyValue( record, value.mValue, value.mBytes, false );
            }
        }

        for ( const auto &value: now ) {
            if ( value.mValue != static_cast<usize>( CommonValue::eOwner ) ) {
                ApplyValue( record, value.mValue, value.mBytes, isPredicted() );
            }
        }

        entry.mBinding->ApplyWaiting();
        auto *actor{ entry.mBinding->GetActor() };

        if ( !actor ) {
            return;
        }

        auto &tag{ actor->GetComponent<scene::TagComponent>() };

        if ( tag.IsActiveSelf() != record.mIsActive ) {
            tag.SetActive( record.mIsActive );
        }

        const auto &network{ actor->GetComponent<scene::NetworkActorComponent>() };
        SetFollowsServer( record, network.mSendsMovement && !isPredicted() );

        if ( !network.mSendsMovement || isPredicted() ) {
            record.mShown.reset();
            return;
        }

        const auto movement{ network.mSmoothing == scene::NetworkSmoothing::eNone ? record.mMovement.GetLatest() : record.mMovement.Sample( tick ) };
        const bool isSame{ movement && record.mShown && movement->mPosition == record.mShown->mPosition && movement->mRotation == record.mShown->mRotation };

        if ( movement && !isSame ) {
            mWorld.SetActorWorldPose( actor->Get(), movement->mPosition, movement->mRotation, record.mScale );
            record.mShown = movement;
        }
    }

    auto ActorReplicator::ApplyValue( Record &record, const usize value, const ByteView bytes, const bool isPredicted ) -> void {
        auto &entry{ record.mActor };

        switch ( static_cast<CommonValue>( value ) ) {
            case CommonValue::eScale:
                record.mScale = UnpackScale( bytes );
                record.mShown.reset();
                break;

            case CommonValue::eIsActive:
                record.mIsActive = !bytes.empty() && bytes[0] != 0;
                break;

            case CommonValue::eOwner: {
                const auto owner{ bytes.empty() ? kNobody : bytes[0] };

                if ( auto *actor{ entry.mBinding->GetActor() }; actor && owner != entry.mOwner ) {
                    entry.mOwner = owner;
                    actor->GetComponent<scene::NetworkActorComponent>().mOwner = owner;
                    mOwnerChanges.push_back( entry.mActor );
                }

                break;
            }

            default:
                entry.mBinding->Apply( value, bytes, isPredicted );
                break;
        }
    }

    auto ActorReplicator::SetFollowsServer( Record &record, const bool follows ) -> void {
        if ( follows == record.mOwnMovement.has_value() ) {
            return;
        }

        auto *actor{ mWorld.FindByID( record.mActor.mActor ) };

        if ( !actor ) {
            record.mOwnMovement.reset();
            return;
        }

        auto *body{ actor->HasComponent<scene::RigidBodyComponent>() ? &actor->GetComponent<scene::RigidBodyComponent>() : nullptr };
        auto *controller{ actor->HasComponent<scene::CharacterControllerComponent>() ? &actor->GetComponent<scene::CharacterControllerComponent>() : nullptr };

        if ( follows ) {
            record.mOwnMovement = {
                .mBody = body ? body->GetBodyType() : scene::RigidBodyComponent::BodyType::eStatic,
                .mGravityFactor = controller ? controller->GetGravityFactor() : 0.0f,
                .mSticksToFloor = controller && controller->DoesStickToFloor(),
            };

            // Physics here only pushes others with it.
            if ( body && body->GetBodyType() == scene::RigidBodyComponent::BodyType::eDynamic ) {
                body->SetBodyType( scene::RigidBodyComponent::BodyType::eKinematic );
            }

            if ( controller ) {
                controller->SetGravityFactor( 0.0f );
                controller->SetStickToFloor( false );
                controller->SetMoveVelocity( {} );
            }

            return;
        }

        const auto own{ *record.mOwnMovement };
        record.mOwnMovement.reset();

        if ( body ) {
            body->SetBodyType( own.mBody );
        }

        if ( controller ) {
            controller->SetGravityFactor( own.mGravityFactor );
            controller->SetStickToFloor( own.mSticksToFloor );
        }
    }

}// namespace mikoto::multiplayer
