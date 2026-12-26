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
#include <glm/gtc/quaternion.hpp>

#include <Multiplayer/MovementBuffer.hh>

namespace mikoto::multiplayer {

    using namespace mikoto::core;

    static constexpr usize kMostStates{ 64 };

    /** Further than this between two states, in metres, is a jump. */
    static constexpr f64 kJump{ 5.0 };

    /** This many times the usual gap without a word means that it stood still. */
    static constexpr f64 kLongBreak{ 8.0 };

    auto MovementBuffer::Add( const f64 tick, const Movement &movement, const f64 usualGap ) -> void {
        // They come in any order, nearly always in the right one.
        auto place{ mStates.end() };

        while ( place != mStates.begin() && ( place - 1 )->mTick >= tick ) {
            --place;
        }

        if ( place != mStates.end() && place->mTick == tick ) {
            place->mMovement = movement;
            return;
        }

        if ( place == mStates.end() && !mStates.empty() && tick - mStates.back().mTick > usualGap * kLongBreak ) {
            const auto rested{ mStates.back().mMovement };
            mStates.push_back( { .mTick = tick - usualGap, .mMovement = rested } );
            place = mStates.end();
        }

        mStates.insert( place, { .mTick = tick, .mMovement = movement } );

        while ( mStates.size() > kMostStates ) {
            mStates.pop_front();
        }
    }

    auto MovementBuffer::Clear() -> void {
        mStates.clear();
    }

    auto MovementBuffer::Sample( const f64 tick ) const -> eastl::optional<Movement> {
        if ( mStates.empty() ) {
            return eastl::nullopt;
        }

        const auto after{ eastl::find_if( mStates.begin(), mStates.end(), [&]( const State &state ) { return state.mTick > tick; } ) };

        if ( after == mStates.begin() ) {
            return mStates.front().mMovement;
        }

        if ( after == mStates.end() ) {
            return mStates.back().mMovement;
        }

        const auto &before{ *( after - 1 ) };
        const auto between{ after->mMovement.mPosition - before.mMovement.mPosition };

        if ( glm::dot( between, between ) > kJump * kJump ) {
            return before.mMovement;
        }

        const auto share{ ( tick - before.mTick ) / ( after->mTick - before.mTick ) };
        return Movement{
            .mPosition = before.mMovement.mPosition + between * share,
            .mRotation = glm::slerp( before.mMovement.mRotation, after->mMovement.mRotation, static_cast<f32>( share ) ),
        };
    }

    auto MovementBuffer::GetLatest() const -> eastl::optional<Movement> {
        return mStates.empty() ? eastl::nullopt : eastl::optional<Movement>{ mStates.back().mMovement };
    }

}// namespace mikoto::multiplayer
