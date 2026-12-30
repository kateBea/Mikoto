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
#include <EASTL/utility.h>

#include <Physics/ContactEvents.hh>

namespace mikoto::physics {
    using namespace mikoto::core;

    static auto SetDetail( ContactEvent &stored, const ContactEvent &detail, const bool isFlipped ) -> void {
        stored.mPoint = detail.mPoint;
        stored.mNormal = isFlipped ? -detail.mNormal : detail.mNormal;
        stored.mRelativeVelocity = isFlipped ? -detail.mRelativeVelocity : detail.mRelativeVelocity;
    }

    auto ContactEventBuffer::SetListeners( ContactListeners listeners ) -> void {
        const auto before{ eastl::exchange( mListeners, eastl::move( listeners ) ) };
        const auto wasHeard{ [&before]( const ContactEvent &event ) { return before.contains( event.mEntityA ) || before.contains( event.mEntityB ); } };

        for ( auto &[key, pair]: mPairs ) {
            if ( !wasHeard( pair.mDetail ) && HasListener( pair.mDetail.mEntityA, pair.mDetail.mEntityB ) ) {
                Enter( pair );
            }
        }
    }

    auto ContactEventBuffer::AddContact( const u64 a, const u64 b, const bool trigger, const ContactEvent &detail ) -> void {
        auto &pair{ mPairs[MakeKey( a, b, trigger )] };
        SetDetail( pair.mDetail, detail, a > b );

        if ( ++pair.mContacts == 1 ) {
            pair.mDetail.mEntityA = eastl::min( a, b );
            pair.mDetail.mEntityB = eastl::max( a, b );
            pair.mDetail.mIsTrigger = trigger;
            Enter( pair );
        }
    }

    auto ContactEventBuffer::UpdateContact( const u64 a, const u64 b, const bool trigger, const ContactEvent &detail ) -> void {
        if ( const auto found{ mPairs.find( MakeKey( a, b, trigger ) ) }; found != mPairs.end() ) {
            SetDetail( found->second.mDetail, detail, a > b );
        }
    }

    auto ContactEventBuffer::RemoveContact( const u64 a, const u64 b, const bool trigger ) -> void {
        const auto found{ mPairs.find( MakeKey( a, b, trigger ) ) };

        if ( found != mPairs.end() && --found->second.mContacts == 0 ) {
            Push( found->second, ContactEvent::Type::eExit );
            mPairs.erase( found );
        }
    }

    auto ContactEventBuffer::FinishStep() -> void {
        for ( const auto &[key, pair]: mPairs ) {
            if ( mListeners.empty() ) {
                break;
            }

            if ( pair.mEnteredStep != mStep ) {
                Push( pair, ContactEvent::Type::eStay );
            }
        }

        ++mStep;
    }

    auto ContactEventBuffer::RestartNotifications() -> void {
        mEvents.clear();

        for ( auto &[key, pair]: mPairs ) {
            Enter( pair );
        }
    }

    auto ContactEventBuffer::Clear() -> void {
        mPairs.clear();
        mEvents.clear();
        mDropped = 0;
    }

    auto ContactEventBuffer::GetEvents() -> eastl::vector<ContactEvent> {
        return eastl::exchange( mEvents, {} );
    }

    auto ContactEventBuffer::GetDroppedEventCount() const -> usize {
        return mDropped;
    }

    auto ContactEventBuffer::HasListener( const u64 a, const u64 b ) const -> bool {
        return !mListeners.empty() && ( mListeners.contains( a ) || mListeners.contains( b ) );
    }

    auto ContactEventBuffer::Enter( Pair &pair ) -> void {
        pair.mEnteredStep = mStep;
        Push( pair, ContactEvent::Type::eEnter );
    }

    auto ContactEventBuffer::Push( const Pair &pair, const ContactEvent::Type type ) -> void {
        if ( !HasListener( pair.mDetail.mEntityA, pair.mDetail.mEntityB ) ) {
            return;
        }

        if ( mEvents.size() >= kMaxQueuedEvents ) {
            ++mDropped;
            return;
        }

        mEvents.push_back( pair.mDetail );
        mEvents.back().mType = type;
    }

    auto ContactEventBuffer::MakeKey( const u64 a, const u64 b, const bool trigger ) -> Key {
        return { eastl::min( a, b ), eastl::max( a, b ), trigger };
    }
}// namespace mikoto::physics
