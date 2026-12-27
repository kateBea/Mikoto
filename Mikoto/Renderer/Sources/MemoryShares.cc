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

#include <Renderer/Core/MemoryShares.hh>

namespace mikoto::renderer {

    using namespace core;

    // By MemoryUser, of all the graphics card has.
    static constexpr eastl::array<f64, static_cast<usize>( MemoryUser::eCount )> kShares{ 0.2, 0.25 };

    // Stays free for what comes and goes: one part in this many.
    static constexpr usize kReservePart{ 8 };

    auto MemoryShares::Update( const usize total, const usize available ) -> void {
        mTotal = total;
        mAvailable = available;
        mUses = mReports;
        mReports = {};
    }

    auto MemoryShares::Report( const MemoryUser user, const usize held, const usize wanted ) -> void {
        auto &report{ mReports[static_cast<usize>( user )] };
        report.mHeld += held;
        report.mWanted += wanted;
    }

    auto MemoryShares::CanTake( const MemoryUser user, const usize bytes ) const -> bool {
        return GetHeld( user ) + bytes <= GetLimit( user );
    }

    auto MemoryShares::Take( const MemoryUser user, const usize bytes ) -> void {
        auto &use{ mUses[static_cast<usize>( user )] };
        use.mHeld += bytes;
        use.mWanted = eastl::max( use.mWanted, use.mHeld );
        mAvailable -= eastl::min( mAvailable, bytes );
    }

    auto MemoryShares::GetClaim( const usize user ) const -> usize {
        return eastl::min( mUses[user].mWanted, static_cast<usize>( static_cast<f64>( mTotal ) * kShares[user] ) );
    }

    auto MemoryShares::GetLimit( const MemoryUser user ) const -> usize {
        const auto index{ static_cast<usize>( user ) };
        usize all{ mAvailable };
        usize claims{};
        usize others{};

        for ( usize other{}; other < mUses.size(); ++other ) {
            all += mUses[other].mHeld;
            claims += GetClaim( other );
            others += other != index ? eastl::max( mUses[other].mHeld, GetClaim( other ) ) : 0;
        }

        const auto reserve{ mTotal / kReservePart };
        all -= eastl::min( all, reserve );

        // Too little for everyone: all make do with the same part of what they can count on.
        if ( claims > all ) {
            return static_cast<usize>( static_cast<f64>( GetClaim( index ) ) * static_cast<f64>( all ) / static_cast<f64>( claims ) );
        }

        return eastl::max( GetClaim( index ), all - eastl::min( all, others ) );
    }

    auto MemoryShares::GetHeld( const MemoryUser user ) const -> usize {
        return mUses[static_cast<usize>( user )].mHeld;
    }

    auto MemoryShares::IsShort() const -> bool {
        return mAvailable < mTotal / kReservePart;
    }
}
