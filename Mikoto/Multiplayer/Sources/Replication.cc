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


#include <cmath>

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Core/Profiler.hh>

#include <Multiplayer/Replication.hh>

#include <Networking/NetworkTransport.hh>

namespace mikoto::multiplayer {

    using namespace mikoto::core;

    // What an event says.
    static constexpr u8 kIntroduce{ 0 };
    static constexpr u8 kHide{ 1 };
    static constexpr u8 kRemove{ 2 };

    /** Room for the numbers in front of a packet's actors. */
    static constexpr usize kPacketHeadBytes{ 24 };

    /** An actor and its set of values take this much at most, before the values. */
    static constexpr usize kActorHeadBytes{ 15 };
    static constexpr usize kValueHeadBytes{ 2 };

    /** New actors for one player per call: a big scene arrives over several. */
    static constexpr usize kMostIntroductionBytes{ 32 * 1024 };
    static constexpr usize kMostIntroduction{ 16 * 1024 };

    /** Packets whose arrival can still be confirmed. */
    static constexpr usize kMostPackets{ 128 };
    static constexpr u32 kEarlierPackets{ 32 };

    /** A value that wasn't confirmed is sent again after this many ticks, unless it changes before. */
    static constexpr Tick kResendTicks{ 12 };

    /** Bytes that weren't used can be used later, but not for longer than this, in seconds. */
    static constexpr f32 kMostSaved{ 0.1f };

    /** An actor has to go this much further to disappear than it had to come near. */
    static constexpr f32 kLeavingRange{ 1.1f };

    // How much sooner something is sent that is close, or in front of the player.
    static constexpr f32 kNearDistance{ 10.0f };
    static constexpr f32 kFarShare{ 0.1f };
    static constexpr f32 kBehindShare{ 0.5f };
    static constexpr f32 kOwnActor{ 4.0f };

    static constexpr f64 kMillimetres{ 1000.0 };
    static constexpr f32 kRotationSteps{ 1023.0f };
    static constexpr u32 kRotationBits{ 10 };
    static constexpr u32 kRotationMask{ 0x3ff };
    static constexpr f32 kLargestSmallPart{ 0.70710678f };// of a unit quaternion, all but its largest

    MKT_NODISCARD static auto GetBit( const usize value ) -> u64 {
        return u64{ 1 } << value;
    }

    // Positions and rotations say themselves how long they are; every other value has its length in front.
    static auto WriteValue( ByteWriter &writer, const usize value, const ByteView bytes ) -> void {
        if ( value <= static_cast<usize>( CommonValue::eRotation ) ) {
            writer.Append( bytes );
        }
        else {
            writer.WriteBlock( bytes );
        }
    }

    // The bytes of the value, however it is written. A position is read to see where it ends.
    MKT_NODISCARD static auto ReadValue( ByteReader &reader, const usize value, Bytes &scratch ) -> ByteView {
        if ( value == static_cast<usize>( CommonValue::ePosition ) ) {
            ByteWriter writer{};
            writer.WriteSigned( reader.ReadSigned() );
            writer.WriteSigned( reader.ReadSigned() );
            writer.WriteSigned( reader.ReadSigned() );
            scratch = writer.GetBytes();
            return scratch;
        }

        return value == static_cast<usize>( CommonValue::eRotation ) ? reader.ReadBytes( sizeof( u32 ) ) : reader.ReadBlock( kMostValueBytes );
    }

    // ---------------------------------------------------------------- The server

    auto ReplicationServer::Clear() -> void {
        mActors.clear();

        for ( auto &[id, player]: mPlayers ) {
            // Packets keep counting: a late one of the old scene must not confirm anything of the new.
            const auto sequence{ player.mSequence };
            player = {};
            player.mSequence = sequence;
        }
    }

    auto ReplicationServer::AddPlayer( const PlayerID player ) -> void {
        mPlayers[player] = {};
    }

    auto ReplicationServer::RemovePlayer( const PlayerID player ) -> void {
        mPlayers.erase( player );
    }

    auto ReplicationServer::AddActor( const NetworkID actor, Bytes introduction ) -> void {
        mActors[actor] = {
            .mIntroduction = eastl::move( introduction ),
        };
    }

    // The players hear of it with the next Write.
    auto ReplicationServer::RemoveActor( const NetworkID actor ) -> void {
        mActors.erase( actor );
    }

    auto ReplicationServer::SetRules( const NetworkID actor, const ReplicationRules &rules ) -> void {
        if ( const auto found{ mActors.find( actor ) }; found != mActors.end() ) {
            found->second.mRules = rules;
        }
    }

    auto ReplicationServer::SetValues( const NetworkID actor, const Tick tick, const double3 &position, ActorValues values ) -> void {
        const auto found{ mActors.find( actor ) };

        if ( found == mActors.end() ) {
            return;
        }

        auto &state{ found->second };
        const auto count{ eastl::min( values.size(), kMostValues ) };
        state.mPosition = position;
        state.mValues.resize( count );
        state.mChanged.resize( count, tick );
        state.mValueBytes.resize( count );

        for ( usize index{}; index < count; ++index ) {
            if ( state.mValues[index] != values[index] ) {
                state.mValues[index] = eastl::move( values[index] );
                state.mChanged[index] = tick;
            }
        }
    }

    auto ReplicationServer::Confirm( const PlayerID player, const u32 sequence, const u32 earlier, const u32 introductions ) -> void {
        const auto found{ mPlayers.find( player ) };

        if ( found == mPlayers.end() ) {
            return;
        }

        auto &state{ found->second };
        state.mCarriedOut = eastl::max( state.mCarriedOut, eastl::min( introductions, state.mIntroductions ) );

        for ( auto packet{ state.mPackets.begin() }; packet != state.mPackets.end(); ) {
            const auto age{ sequence - packet->mSequence };
            const bool hasArrived{ sequence >= packet->mSequence && ( age == 0 || ( age <= kEarlierPackets && ( earlier & ( 1u << ( age - 1 ) ) ) != 0 ) ) };

            if ( !hasArrived ) {
                ++packet;
                continue;
            }

            for ( const auto &sent: packet->mActors ) {
                const auto known{ state.mActors.find( sent.mActor ) };

                if ( known == state.mActors.end() ) {
                    continue;
                }

                auto &confirmed{ known->second.mConfirmed };

                for ( usize value{}; value < confirmed.size(); ++value ) {
                    if ( ( sent.mValues & GetBit( value ) ) != 0 ) {
                        confirmed[value] = eastl::max( confirmed[value], packet->mTick );
                    }
                }
            }

            packet = state.mPackets.erase( packet );
        }
    }

    auto ReplicationServer::IsKnown( const PlayerID player, const NetworkID actor ) const -> bool {
        const auto found{ mPlayers.find( player ) };
        return found != mPlayers.end() && found->second.mActors.contains( actor );
    }

    auto ReplicationServer::GetStatistics( const NetworkID actor ) const -> ReplicationStatistics {
        const auto found{ mActors.find( actor ) };

        if ( found == mActors.end() ) {
            return {};
        }

        ReplicationStatistics statistics{
            .mValueBytes = found->second.mValueBytes,
        };

        for ( const auto bytes: statistics.mValueBytes ) {
            statistics.mBytes += bytes;
        }

        for ( const auto &[id, player]: mPlayers ) {
            statistics.mPlayers += player.mActors.contains( actor ) ? 1 : 0;
        }

        return statistics;
    }

    auto ReplicationServer::IsRelevant( const ServerActor &actor, const PlayerID player, const PlayerView &view, const bool isKnown ) const -> bool {
        const auto &rules{ actor.mRules };

        if ( rules.mOwner == player ) {
            return true;
        }

        switch ( rules.mRelevance ) {
            case scene::NetworkRelevance::eAlways:
                return true;

            case scene::NetworkRelevance::eOwner:
                return false;

            case scene::NetworkRelevance::eTeam:
                return rules.mTeam == view.mTeam;

            default: {
                const f64 range{ rules.mRange * ( isKnown ? kLeavingRange : 1.0f ) };
                const auto between{ actor.mPosition - view.mPosition };
                return view.mIsKnown && glm::dot( between, between ) <= range * range;
            }
        }
    }

    auto ReplicationServer::Write( const PlayerID player, const PlayerView &view, const Tick tick, const f32 seconds, const u32 bytesPerSecond,
        const eastl::function<void( ByteView )> &sendEvent, const eastl::function<void( ByteView )> &sendState ) -> void {
        MKT_BEGIN_PROFILER();

        const auto found{ mPlayers.find( player ) };

        if ( found == mPlayers.end() ) {
            return;
        }

        auto &state{ found->second };
        const auto rate{ static_cast<f32>( bytesPerSecond ) };
        state.mBudget = eastl::min( state.mBudget + rate * seconds, rate * eastl::max( seconds, kMostSaved ) );
        WriteWhoIsThere( state, player, view, tick, sendEvent );
        WriteValues( state, player, view, tick, seconds, sendState );
    }

    auto ReplicationServer::WriteWhoIsThere( Player &player, const PlayerID id, const PlayerView &view, const Tick tick, const eastl::function<void( ByteView )> &send ) -> void {
        ByteWriter writer{};

        for ( auto known{ player.mActors.begin() }; known != player.mActors.end(); ) {
            const auto actor{ mActors.find( known->first ) };
            const bool isGone{ actor == mActors.end() };

            if ( !isGone && IsRelevant( actor->second, id, view, true ) ) {
                ++known;
                continue;
            }

            writer.Clear();
            writer.WriteByte( isGone ? kRemove : kHide );
            writer.WriteUnsigned( known->first );
            send( writer.GetBytes() );
            known = player.mActors.erase( known );
        }

        usize written{};

        // In the order they were made: a prefab's first actor comes before those inside it.
        eastl::vector<NetworkID> missing{};

        for ( const auto &[actor, state]: mActors ) {
            if ( !state.mValues.empty() && !player.mActors.contains( actor ) && IsRelevant( state, id, view, false ) ) {
                missing.push_back( actor );
            }
        }

        eastl::sort( missing.begin(), missing.end() );

        for ( const auto actor: missing ) {
            if ( written >= kMostIntroductionBytes ) {
                break;
            }

            const auto &state{ mActors.at( actor ) };
            writer.Clear();
            writer.WriteByte( kIntroduce );
            writer.WriteUnsigned( actor );
            writer.WriteUnsigned( tick );
            writer.WriteBlock( state.mIntroduction );
            writer.WriteUnsigned( state.mValues.size() );

            for ( const auto &value: state.mValues ) {
                writer.WriteBlock( value );
            }

            send( writer.GetBytes() );
            written += writer.GetSize();

            player.mActors[actor] = {
                .mIntroduction = ++player.mIntroductions,
                .mConfirmed = eastl::vector<Tick>( state.mValues.size(), tick ),
                .mSent = eastl::vector<Tick>( state.mValues.size(), tick ),
            };
        }

        player.mBudget -= static_cast<f32>( written );
    }

    auto ReplicationServer::WriteValues( Player &player, const PlayerID id, const PlayerView &view, const Tick tick, const f32 seconds, const eastl::function<void( ByteView )> &send ) -> void {
        struct Candidate {
            NetworkID mActor{};
            ServerActor *mState{};
            KnownActor *mKnown{};
            u64 mValues{};
        };

        eastl::vector<Candidate> candidates{};

        for ( auto &[actor, known]: player.mActors ) {
            // It has to be there before anything can be said about it.
            if ( known.mIntroduction > player.mCarriedOut ) {
                continue;
            }

            auto &state{ mActors.at( actor ) };

            // A script added to it has brought more values.
            known.mConfirmed.resize( state.mValues.size(), 0 );
            known.mSent.resize( state.mValues.size(), 0 );
            u64 values{};

            for ( usize value{}; value < state.mValues.size(); ++value ) {
                const bool isOld{ state.mChanged[value] > known.mConfirmed[value] };
                const bool isOnItsWay{ known.mSent[value] >= state.mChanged[value] && tick - known.mSent[value] < kResendTicks };

                if ( isOld && !isOnItsWay ) {
                    values |= GetBit( value );
                }
            }

            if ( values == 0 ) {
                continue;
            }

            auto importance{ state.mRules.mPriority };

            if ( state.mRules.mOwner == id ) {
                importance *= kOwnActor;
            }
            else if ( view.mIsKnown ) {
                const float3 between{ state.mPosition - view.mPosition };
                const auto distance{ glm::length( between ) };
                importance *= glm::max( kNearDistance / glm::max( distance, kNearDistance ), kFarShare );
                importance *= glm::dot( between, view.mDirection ) < 0.0f && distance > kNearDistance ? kBehindShare : 1.0f;
            }

            known.mWaiting += importance * glm::max( seconds, 1.0e-3f );
            candidates.push_back( { .mActor = actor, .mState = &state, .mKnown = &known, .mValues = values } );
        }

        eastl::sort( candidates.begin(), candidates.end(), []( const Candidate &a, const Candidate &b ) {
            return a.mKnown->mWaiting != b.mKnown->mWaiting ? a.mKnown->mWaiting > b.mKnown->mWaiting : a.mActor < b.mActor;
        } );

        usize next{};

        while ( next < candidates.size() && player.mBudget > 0.0f ) {
            SentPacket packet{
                .mSequence = ++player.mSequence,
                .mTick = tick,
            };
            usize size{ kPacketHeadBytes };

            // As many actors as fit; one that doesn't is split by its values.
            while ( next < candidates.size() ) {
                auto &candidate{ candidates[next] };
                SentValues sent{ .mActor = candidate.mActor };
                usize needed{ kActorHeadBytes };

                for ( usize value{}; value < candidate.mState->mValues.size(); ++value ) {
                    if ( ( candidate.mValues & GetBit( value ) ) == 0 ) {
                        continue;
                    }

                    const auto bytes{ candidate.mState->mValues[value].size() + kValueHeadBytes };

                    if ( size + needed + bytes > network::kMostPacketBytes ) {
                        break;
                    }

                    needed += bytes;
                    sent.mValues |= GetBit( value );
                }

                if ( sent.mValues == 0 ) {
                    break;
                }

                size += needed;
                candidate.mValues &= ~sent.mValues;
                packet.mActors.push_back( sent );

                if ( candidate.mValues != 0 ) {
                    break;
                }

                candidate.mKnown->mWaiting = 0.0f;
                ++next;
            }

            if ( packet.mActors.empty() ) {
                break;
            }

            // Neighbours in number take a byte.
            eastl::sort( packet.mActors.begin(), packet.mActors.end(), []( const SentValues &a, const SentValues &b ) { return a.mActor < b.mActor; } );

            ByteWriter writer{};
            writer.WriteUnsigned( packet.mSequence );
            writer.WriteUnsigned( tick );
            NetworkID previous{};

            for ( const auto &sent: packet.mActors ) {
                auto &state{ mActors.at( sent.mActor ) };
                auto &known{ player.mActors.at( sent.mActor ) };
                writer.WriteUnsigned( sent.mActor - previous );
                writer.WriteUnsigned( sent.mValues );
                previous = sent.mActor;

                for ( usize value{}; value < state.mValues.size(); ++value ) {
                    if ( ( sent.mValues & GetBit( value ) ) != 0 ) {
                        const auto before{ writer.GetSize() };
                        WriteValue( writer, value, state.mValues[value] );
                        state.mValueBytes[value] += writer.GetSize() - before;
                        known.mSent[value] = tick;
                    }
                }
            }

            send( writer.GetBytes() );
            player.mBudget -= static_cast<f32>( writer.GetSize() );
            player.mPackets.push_back( eastl::move( packet ) );

            if ( player.mPackets.size() > kMostPackets ) {
                player.mPackets.pop_front();
            }
        }
    }

    // ---------------------------------------------------------------- A client

    auto ReplicationClient::Clear() -> void {
        mActors.clear();
        mIntroductions = 0;
    }

    auto ReplicationClient::ReadEvent( ByteReader &reader, IReplicationListener &listener ) -> bool {
        const auto kind{ reader.ReadByte() };
        const auto actor{ static_cast<NetworkID>( reader.ReadUnsigned() ) };

        if ( reader.HasFailed() ) {
            return false;
        }

        if ( kind != kIntroduce ) {
            mActors.erase( actor );
            listener.OnLeft( actor, kind == kRemove );
            return true;
        }

        const auto tick{ static_cast<Tick>( reader.ReadUnsigned() ) };
        const auto introduction{ reader.ReadBlock( kMostIntroduction ) };
        const auto count{ reader.ReadCount() };

        if ( reader.HasFailed() || count > kMostValues ) {
            return false;
        }

        ActorValues values{};

        for ( usize index{}; index < count; ++index ) {
            const auto value{ reader.ReadBlock( kMostValueBytes ) };
            values.push_back( Bytes( value.begin(), value.end() ) );
        }

        if ( reader.HasFailed() ) {
            return false;
        }

        ++mIntroductions;
        mActors[actor] = eastl::vector<Tick>( count, tick );
        listener.OnIntroduced( actor, introduction, tick, values );
        return true;
    }

    auto ReplicationClient::ReadState( ByteReader &reader, IReplicationListener &listener ) -> bool {
        const auto sequence{ static_cast<u32>( reader.ReadUnsigned() ) };
        const auto tick{ static_cast<Tick>( reader.ReadUnsigned() ) };

        if ( reader.HasFailed() || sequence == 0 ) {
            return false;
        }

        if ( sequence > mSequence ) {
            const auto distance{ sequence - mSequence };
            mEarlier = distance > kEarlierPackets ? 0 : ( distance == kEarlierPackets ? 0 : mEarlier << distance ) | ( mSequence != 0 ? 1u << ( distance - 1 ) : 0 );
            mSequence = sequence;
        }
        else if ( const auto age{ mSequence - sequence }; age > 0 && age <= kEarlierPackets ) {
            mEarlier |= 1u << ( age - 1 );
        }

        mNewestTick = eastl::max( mNewestTick, tick );
        NetworkID actor{};
        Bytes scratch{};

        while ( !reader.IsAtEnd() ) {
            actor += static_cast<NetworkID>( reader.ReadUnsigned() );
            const auto values{ reader.ReadUnsigned() };
            const auto found{ mActors.find( actor ) };

            for ( usize value{}; value < kMostValues; ++value ) {
                if ( ( values & GetBit( value ) ) == 0 ) {
                    continue;
                }

                const auto bytes{ ReadValue( reader, value, scratch ) };

                if ( reader.HasFailed() ) {
                    return false;
                }

                if ( found == mActors.end() ) {
                    continue;
                }

                auto &ticks{ found->second };

                if ( value >= ticks.size() ) {
                    ticks.resize( value + 1, 0 );
                }

                if ( tick > ticks[value] ) {
                    ticks[value] = tick;
                    listener.OnValue( actor, value, tick, bytes );
                }
            }
        }

        return !reader.HasFailed();
    }

    auto ReplicationClient::WriteConfirmation( ByteWriter &writer ) const -> void {
        writer.WriteUnsigned( mSequence );
        writer.WriteFixed32( mEarlier );
        writer.WriteUnsigned( mIntroductions );
    }

    auto ReplicationClient::GetNewestTick() const -> Tick {
        return mNewestTick;
    }

    // ---------------------------------------------------------------- The common values

    auto PackPosition( const double3 &position ) -> Bytes {
        ByteWriter writer{};
        writer.WriteSigned( std::llround( position.x * kMillimetres ) );
        writer.WriteSigned( std::llround( position.y * kMillimetres ) );
        writer.WriteSigned( std::llround( position.z * kMillimetres ) );
        return writer.GetBytes();
    }

    auto UnpackPosition( const ByteView bytes ) -> double3 {
        ByteReader reader{ bytes };
        const auto x{ static_cast<f64>( reader.ReadSigned() ) };
        const auto y{ static_cast<f64>( reader.ReadSigned() ) };
        const auto z{ static_cast<f64>( reader.ReadSigned() ) };
        return double3{ x, y, z } / kMillimetres;
    }

    auto PackRotation( const quat &rotation ) -> Bytes {
        const auto unit{ glm::normalize( rotation ) };
        const f32 parts[]{ unit.x, unit.y, unit.z, unit.w };
        u32 largest{};

        for ( u32 index{ 1 }; index < 4; ++index ) {
            largest = std::abs( parts[index] ) > std::abs( parts[largest] ) ? index : largest;
        }

        // The opposite quaternion is the same rotation, so the largest part needs no sign.
        const auto sign{ parts[largest] < 0.0f ? -1.0f : 1.0f };
        u32 packed{ largest };

        for ( u32 index{}; index < 4; ++index ) {
            if ( index != largest ) {
                const auto share{ ( parts[index] * sign / kLargestSmallPart + 1.0f ) * 0.5f };
                packed = packed << kRotationBits | static_cast<u32>( glm::clamp( std::round( share * kRotationSteps ), 0.0f, kRotationSteps ) );
            }
        }

        ByteWriter writer{};
        writer.WriteFixed32( packed );
        return writer.GetBytes();
    }

    auto UnpackRotation( const ByteView bytes ) -> quat {
        auto packed{ ByteReader{ bytes }.ReadFixed32() };
        const auto largest{ packed >> ( 3 * kRotationBits ) };
        f32 parts[4]{};
        f32 sum{};

        for ( u32 index{ 4 }; index-- > 0; ) {
            if ( index != largest ) {
                parts[index] = ( static_cast<f32>( packed & kRotationMask ) / kRotationSteps * 2.0f - 1.0f ) * kLargestSmallPart;
                sum += parts[index] * parts[index];
                packed >>= kRotationBits;
            }
        }

        parts[largest] = std::sqrt( glm::max( 1.0f - sum, 0.0f ) );
        return glm::normalize( quat{ parts[3], parts[0], parts[1], parts[2] } );
    }

    auto PackScale( const float3 &scale ) -> Bytes {
        ByteWriter writer{};
        writer.WriteFloat( scale.x );

        // Nearly everything is scaled evenly.
        if ( scale.y != scale.x || scale.z != scale.x ) {
            writer.WriteFloat( scale.y );
            writer.WriteFloat( scale.z );
        }

        return writer.GetBytes();
    }

    auto UnpackScale( const ByteView bytes ) -> float3 {
        ByteReader reader{ bytes };
        const auto x{ reader.ReadFloat() };

        if ( reader.IsAtEnd() ) {
            return float3{ x };
        }

        const auto y{ reader.ReadFloat() };
        const auto z{ reader.ReadFloat() };
        return { x, y, z };
    }

}// namespace mikoto::multiplayer
