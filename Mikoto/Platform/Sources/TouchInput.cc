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

#include <Platform/TouchInput.hh>

namespace mikoto::platform {

    using namespace mikoto::core;

    auto TouchInput::Add( const FingerEvent &event ) -> void {
        mEvents.push_back( event );
    }

    auto TouchInput::Clear() -> void {
        mTouches.clear();
        mEvents.clear();
    }

    auto TouchInput::FindFreeId() const -> i32 {
        i32 id{};

        while ( eastl::any_of( mTouches.begin(), mTouches.end(), [id]( const Touch &touch ) { return touch.mId == id; } ) ) {
            ++id;
        }

        return id;
    }

    auto TouchInput::Apply( const FingerEvent &event ) -> bool {
        const auto touch{ eastl::find_if( mTouches.begin(), mTouches.end(), [&event]( const Touch &other ) {
            return other.mFinger == event.mFinger;
        } ) };

        if ( event.mKind == FingerEvent::Kind::eDown ) {
            // The system gives the number of a lifted finger to the next one.
            if ( touch != mTouches.end() ) {
                return touch->IsDown();
            }

            mTouches.push_back( { .mFinger = event.mFinger, .mId = FindFreeId(), .mPosition = event.mPosition } );
            return true;
        }

        if ( touch == mTouches.end() || !touch->IsDown() ) {
            return true;
        }

        const bool isLifted{ event.mKind != FingerEvent::Kind::eMove };

        if ( isLifted && touch->mPhase == TouchPhase::eBegan ) {
            return false;
        }

        touch->mDelta += event.mPosition - touch->mPosition;
        touch->mPosition = event.mPosition;

        if ( isLifted ) {
            touch->mPhase = event.mKind == FingerEvent::Kind::eUp ? TouchPhase::eEnded : TouchPhase::eCanceled;
        }
        else if ( touch->mPhase != TouchPhase::eBegan ) {
            touch->mPhase = TouchPhase::eMoved;
        }

        return true;
    }

    auto TouchInput::Advance() -> void {
        eastl::erase_if( mTouches, []( const Touch &touch ) { return !touch.IsDown(); } );

        for ( auto &touch: mTouches ) {
            touch.mPhase = TouchPhase::eStationary;
            touch.mDelta = {};
        }

        // What follows an event that waits, waits with it.
        eastl::vector<FingerEvent> waiting{};

        for ( const auto &event: eastl::exchange( mEvents, {} ) ) {
            const bool isBehind{ eastl::any_of( waiting.begin(), waiting.end(), [&event]( const FingerEvent &other ) {
                return other.mFinger == event.mFinger;
            } ) };

            if ( isBehind || !Apply( event ) ) {
                waiting.push_back( event );
            }
        }

        mEvents = eastl::move( waiting );
    }
}// namespace mikoto::platform
