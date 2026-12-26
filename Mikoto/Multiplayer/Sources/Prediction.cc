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

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Multiplayer/PackedJson.hh>
#include <Multiplayer/Prediction.hh>

#include <Physics/Features/PhysicsCharacterSimulation.hh>
#include <Physics/PhysicsSceneBridge.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Behaviour/BehaviourWorldSystem.hh>

namespace mikoto::multiplayer {

    using namespace mikoto::core;

    static constexpr eastl::string_view kReadInput{ "ReadInput" };
    static constexpr eastl::string_view kSimulate{ "Simulate" };

    /** Steps that are kept until the server has answered: two seconds. */
    static constexpr usize kMostSteps{ 128 };

    /** Inputs in one packet, the newest and those before it. */
    static constexpr usize kMostInputsSent{ 8 };

    /** An input this many ticks ahead of the server can't be meant. */
    static constexpr Tick kMostAhead{ 120 };

    /** So many behaviours can predict for one player. */
    static constexpr usize kMostScripts{ 16 };

    /** One input of a player, in bytes, and the predicted fields of one behaviour. */
    static constexpr usize kMostInputBytes{ 256 };
    static constexpr usize kMostFieldBytes{ 900 };

    /** The last input stands in for missing ones this many steps, then the actor stops. */
    static constexpr u32 kMostMissed{ 15 };

    // Differences nobody sees: the way back and forth between machines rounds a little.
    static constexpr f64 kSameplace{ 0.01 };

    /** A correction is shown over this many seconds, unless it is further than this many metres. */
    static constexpr f32 kSmoothSeconds{ 0.1f };
    static constexpr f32 kMostSmoothed{ 2.0f };

    Prediction::Prediction( scene::World &world )
        : mWorld{ world } {
    }

    auto Prediction::Reset() -> void {
        mSteps.clear();
        mStepped.clear();
        mPlayers.clear();
        mCorrections = 0;
    }

    auto Prediction::RemovePlayer( const PlayerID player ) -> void {
        mPlayers.erase( player );
    }

    auto Prediction::IsReplaying() const -> bool {
        return mIsReplaying;
    }

    auto Prediction::GetCorrectionCount() const -> u64 {
        return mCorrections;
    }

    // ---------------------------------------------------------------- One behaviour

    auto Prediction::ReadInput( const PredictedScript &script ) -> Bytes {
        auto *behaviours{ scripting::BehaviourWorldSystem::Find( mWorld ) };
        const auto input{ behaviours ? behaviours->Invoke( script.mActor, script.mSlot, kReadInput, "[]" ) : eastl::nullopt };
        return input ? PackJson( *input ) : Bytes{};
    }

    // The input comes out of its packed form on every machine, so all of them get the same.
    auto Prediction::Simulate( const PredictedScript &script, const ByteView input, const f32 step ) -> void {
        auto *behaviours{ scripting::BehaviourWorldSystem::Find( mWorld ) };
        const auto text{ UnpackJson( input ) };

        if ( behaviours && text ) {
            const scripting::ScriptContext::FixedScope fixed{ mWorld };
            ( void )behaviours->Invoke( script.mActor, script.mSlot, kSimulate, string::Format( "[{},{}]", *text, step ) );
        }
    }

    auto Prediction::Capture( const PredictedScript &script ) const -> Result {
        auto *actor{ mWorld.FindByID( script.mActor ) };

        if ( !actor ) {
            return {};
        }

        Result result{
            .mFields = script.mBinding ? eastl::string{} : eastl::string{ "{}" },
        };

        if ( script.mBinding ) {
            result.mFields = script.mBinding->CapturePredicted( script.mBinding->GetScripts()[script.mIndex] );
        }

        const auto *physics{ mWorld.GetPhysics() };

        if ( const auto character{ physics ? physics->ReadCharacterState( actor->Get() ) : eastl::nullopt } ) {
            result.mPosition = character->mPose.mPosition;
            result.mRotation = character->mPose.mRotation;
            result.mVelocity = character->mVelocity;
            result.mIsGrounded = character->mGrounded;
            return result;
        }

        const auto movement{ CaptureMovement( mWorld, *actor ) };
        result.mPosition = movement.mPosition;
        result.mRotation = movement.mRotation;
        return result;
    }

    auto Prediction::Restore( const PredictedScript &script, const Result &result ) -> void {
        auto *actor{ mWorld.FindByID( script.mActor ) };
        auto *behaviours{ scripting::BehaviourWorldSystem::Find( mWorld ) };

        if ( !actor || !behaviours ) {
            return;
        }

        if ( result.mFields != "{}" ) {
            behaviours->WriteFields( script.mActor, script.mSlot, result.mFields );
        }

        if ( auto *physics{ mWorld.GetPhysics() }; physics && physics->ReadCharacterState( actor->Get() ) ) {
            physics->SetCharacterState( actor->Get(), {
                .mPose = {
                    .mPosition = result.mPosition,
                    .mRotation = result.mRotation,
                },
                .mVelocity = result.mVelocity,
                .mGrounded = result.mIsGrounded,
            } );
            return;
        }

        const auto &basis{ actor->GetComponent<scene::TransformComponent>().GetWorldPose().mBasis };
        mWorld.SetActorWorldPose( actor->Get(), result.mPosition, result.mRotation, { glm::length( basis[0] ), glm::length( basis[1] ), glm::length( basis[2] ) } );
    }

    auto Prediction::IsFar( const Result &mine, const Result &theirs ) -> bool {
        return glm::distance( mine.mPosition, theirs.mPosition ) > kSameplace || !IsAlmostSameJson( mine.mFields, theirs.mFields );
    }

    auto Prediction::Find( const eastl::span<const PredictedScript> scripts, const Input &input ) -> const PredictedScript * {
        const auto found{ eastl::find_if( scripts.begin(), scripts.end(), [&]( const PredictedScript &script ) {
            return script.mNetworkID == input.mNetworkID && script.mIndex == input.mIndex;
        } ) };
        return found != scripts.end() ? &*found : nullptr;
    }

    auto Prediction::StepAlone( const eastl::span<const PredictedScript> scripts, const f32 step ) -> void {
        for ( const auto &script: scripts ) {
            Simulate( script, ReadInput( script ), step );
        }
    }

    // ---------------------------------------------------------------- The owner's machine

    auto Prediction::StepOwner( const eastl::span<const PredictedScript> scripts, const Tick tick, const f32 step ) -> void {
        KeepResult();

        // The count was set back or forth: the steps before mean other ticks.
        if ( !mSteps.empty() && tick <= mSteps.back().mTick ) {
            mSteps.clear();
        }

        Step taken{ .mTick = tick };

        for ( const auto &script: scripts ) {
            taken.mInputs.push_back( {
                .mNetworkID = script.mNetworkID,
                .mIndex = script.mIndex,
                .mBytes = ReadInput( script ),
            } );
            Simulate( script, taken.mInputs.back().mBytes, step );
        }

        mStepped.assign( scripts.begin(), scripts.end() );
        mSteps.push_back( eastl::move( taken ) );

        while ( mSteps.size() > kMostSteps ) {
            mSteps.pop_front();
        }
    }

    auto Prediction::KeepResult() -> void {
        if ( mSteps.empty() || mSteps.back().mHasResult ) {
            return;
        }

        for ( auto &input: mSteps.back().mInputs ) {
            if ( const auto *script{ Find( mStepped, input ) } ) {
                input.mResult = Capture( *script );
            }
        }

        mSteps.back().mHasResult = true;
    }

    auto Prediction::WriteInputs( ByteWriter &writer ) const -> void {
        const auto count{ eastl::min( mSteps.size(), kMostInputsSent ) };
        writer.WriteUnsigned( count );

        // The newest first; the others are told by how much older they are.
        for ( usize index{}; index < count; ++index ) {
            const auto &step{ mSteps[mSteps.size() - 1 - index] };
            writer.WriteUnsigned( index == 0 ? step.mTick : mSteps.back().mTick - step.mTick );
            writer.WriteUnsigned( step.mInputs.size() );

            for ( const auto &input: step.mInputs ) {
                writer.WriteUnsigned( input.mNetworkID );
                writer.WriteByte( input.mIndex );
                writer.WriteBlock( input.mBytes );
            }
        }
    }

    auto Prediction::ReadResults( ByteReader &reader, const eastl::span<const PredictedScript> scripts, const Tick tick, const f32 step ) -> bool {
        const auto count{ reader.ReadCount() };

        if ( reader.HasFailed() || count > kMostScripts ) {
            return false;
        }

        Step theirs{ .mTick = tick };

        for ( usize index{}; index < count; ++index ) {
            Input input{
                .mNetworkID = static_cast<NetworkID>( reader.ReadUnsigned() ),
                .mIndex = reader.ReadByte(),
            };
            auto &result{ input.mResult };

            for ( i32 axis{}; axis < 3; ++axis ) {
                // In a tenth of a millimetre, from the whole metre below.
                const auto metres{ static_cast<f64>( reader.ReadSigned() ) };
                result.mPosition[axis] = metres + static_cast<f64>( reader.ReadUnsigned() ) * 1.0e-4;
            }

            for ( i32 part{}; part < 4; ++part ) {
                result.mRotation[part] = reader.ReadFloat();
            }

            for ( i32 axis{}; axis < 3; ++axis ) {
                result.mVelocity[axis] = reader.ReadFloat();
            }

            result.mIsGrounded = reader.ReadByte() != 0;
            const auto fields{ UnpackJson( reader.ReadBlock( kMostFieldBytes ) ) };

            if ( reader.HasFailed() || !fields ) {
                return false;
            }

            result.mFields = *fields;
            theirs.mInputs.push_back( eastl::move( input ) );
        }

        KeepResult();

        const auto mine{ eastl::find_if( mSteps.begin(), mSteps.end(), [&]( const Step &candidate ) { return candidate.mTick == tick; } ) };

        if ( mine == mSteps.end() ) {
            return true;
        }

        const bool isWrong{ eastl::any_of( theirs.mInputs.begin(), theirs.mInputs.end(), [&]( const Input &input ) {
            const auto found{ eastl::find_if( mine->mInputs.begin(), mine->mInputs.end(), [&]( const Input &candidate ) {
                return candidate.mNetworkID == input.mNetworkID && candidate.mIndex == input.mIndex;
            } ) };
            return found != mine->mInputs.end() && IsFar( found->mResult, input.mResult );
        } ) };

        mSteps.erase( mSteps.begin(), mine + 1 );

        if ( !isWrong ) {
            return true;
        }

        ++mCorrections;

        // The picture stays where it is and follows within a moment.
        eastl::vector<double3> places{};

        for ( const auto &script: scripts ) {
            places.push_back( Capture( script ).mPosition );
        }

        for ( const auto &input: theirs.mInputs ) {
            if ( const auto *script{ Find( scripts, input ) } ) {
                Restore( *script, input.mResult );
            }
        }

        Replay( scripts, tick, step );

        for ( usize index{}; index < scripts.size(); ++index ) {
            const auto *actor{ mWorld.FindByID( scripts[index].mActor ) };
            const float3 offset{ places[index] - Capture( scripts[index] ).mPosition };

            if ( auto *physics{ mWorld.GetPhysics() }; actor && physics && glm::length( offset ) < kMostSmoothed ) {
                physics->SetCharacterOffset( actor->Get(), offset, kSmoothSeconds );
            }
        }

        return true;
    }

    auto Prediction::Replay( const eastl::span<const PredictedScript> scripts, const Tick from, const f32 step ) -> void {
        MKT_BEGIN_PROFILER();

        mIsReplaying = true;

        for ( auto &taken: mSteps ) {
            if ( taken.mTick <= from ) {
                continue;
            }

            for ( const auto &input: taken.mInputs ) {
                if ( const auto *script{ Find( scripts, input ) } ) {
                    Simulate( *script, input.mBytes, step );
                }
            }

            // Each character once, however many behaviours it has.
            u64 moved{};

            for ( auto &input: taken.mInputs ) {
                const auto *script{ Find( scripts, input ) };
                const auto *actor{ script ? mWorld.FindByID( script->mActor ) : nullptr };

                if ( !actor ) {
                    continue;
                }

                if ( auto *physics{ mWorld.GetPhysics() }; physics && script->mActor != moved ) {
                    physics->StepCharacter( actor->Get(), step );
                    moved = script->mActor;
                }

                input.mResult = Capture( *script );
            }
        }

        mIsReplaying = false;
    }

    // ---------------------------------------------------------------- The server

    auto Prediction::ReadInputs( const PlayerID player, ByteReader &reader, const Tick now ) -> bool {
        const auto count{ reader.ReadCount() };

        if ( reader.HasFailed() || count > kMostInputsSent ) {
            return false;
        }

        auto &inputs{ mPlayers[player] };
        Tick newest{};

        for ( usize index{}; index < count; ++index ) {
            const auto number{ static_cast<Tick>( reader.ReadUnsigned() ) };
            newest = index == 0 ? number : newest;
            Step step{ .mTick = index == 0 ? number : newest - number };
            const auto scripts{ reader.ReadCount() };

            if ( reader.HasFailed() || scripts > kMostScripts ) {
                return false;
            }

            for ( usize script{}; script < scripts; ++script ) {
                Input input{
                    .mNetworkID = static_cast<NetworkID>( reader.ReadUnsigned() ),
                    .mIndex = reader.ReadByte(),
                };
                const auto bytes{ reader.ReadBlock( kMostInputBytes ) };
                input.mBytes.assign( bytes.begin(), bytes.end() );
                step.mInputs.push_back( eastl::move( input ) );
            }

            if ( reader.HasFailed() ) {
                return false;
            }

            // Too late, not meant, or here already.
            if ( step.mTick <= now || step.mTick > now + kMostAhead ) {
                continue;
            }

            const auto place{ eastl::find_if( inputs.mSteps.begin(), inputs.mSteps.end(), [&]( const Step &waiting ) { return waiting.mTick >= step.mTick; } ) };

            if ( place == inputs.mSteps.end() || place->mTick != step.mTick ) {
                inputs.mSteps.insert( place, eastl::move( step ) );
            }
        }

        if ( count != 0 ) {
            inputs.mNewest = eastl::max( inputs.mNewest, eastl::min( newest, now + kMostAhead ) );
        }

        return true;
    }

    auto Prediction::StepPlayer( const PlayerID player, const eastl::span<const PredictedScript> scripts, const Tick tick, const f32 step ) -> void {
        auto &inputs{ mPlayers[player] };

        while ( !inputs.mSteps.empty() && inputs.mSteps.front().mTick < tick ) {
            inputs.mSteps.pop_front();
        }

        if ( !inputs.mSteps.empty() && inputs.mSteps.front().mTick == tick ) {
            inputs.mLast = eastl::move( inputs.mSteps.front() );
            inputs.mSteps.pop_front();
            inputs.mMissed = 0;
        }
        else if ( ++inputs.mMissed > kMostMissed ) {
            inputs.mLast = {};

            for ( const auto &script: scripts ) {
                if ( auto *actor{ mWorld.FindByID( script.mActor ) }; actor && actor->HasComponent<scene::CharacterControllerComponent>() ) {
                    actor->GetComponent<scene::CharacterControllerComponent>().SetMoveVelocity( {} );
                }
            }
        }

        for ( const auto &input: inputs.mLast.mInputs ) {
            if ( const auto *script{ Find( scripts, input ) } ) {
                Simulate( *script, input.mBytes, step );
            }
        }
    }

    auto Prediction::WriteResults( const eastl::span<const PredictedScript> scripts, ByteWriter &writer ) const -> void {
        const auto count{ eastl::min( scripts.size(), kMostScripts ) };
        writer.WriteUnsigned( count );

        for ( const auto &script: scripts.first( count ) ) {
            const auto result{ Capture( script ) };
            writer.WriteUnsigned( script.mNetworkID );
            writer.WriteByte( script.mIndex );

            for ( i32 axis{}; axis < 3; ++axis ) {
                const auto metres{ glm::floor( result.mPosition[axis] ) };
                writer.WriteSigned( static_cast<i64>( metres ) );
                writer.WriteUnsigned( static_cast<u64>( glm::round( ( result.mPosition[axis] - metres ) * 1.0e4 ) ) );
            }

            for ( i32 part{}; part < 4; ++part ) {
                writer.WriteFloat( result.mRotation[part] );
            }

            for ( i32 axis{}; axis < 3; ++axis ) {
                writer.WriteFloat( result.mVelocity[axis] );
            }

            writer.WriteByte( result.mIsGrounded ? 1 : 0 );
            writer.WriteBlock( PackJson( result.mFields ) );
        }
    }

    auto Prediction::GetLead( const PlayerID player, const Tick now ) const -> eastl::optional<i32> {
        const auto found{ mPlayers.find( player ) };

        if ( found == mPlayers.end() || found->second.mNewest == 0 ) {
            return eastl::nullopt;
        }

        return static_cast<i32>( found->second.mNewest - now );
    }

}// namespace mikoto::multiplayer
