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


#ifndef MIKOTO_SEQUENCER_CURVE_HH
#define MIKOTO_SEQUENCER_CURVE_HH

#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::sequencer {

    /** A time as a whole number of 1/24000 s: every usual frame rate falls on it, 23.976 fps included,
     * so keys on frames never drift. */
    using Tick = core::i64;

    inline constexpr Tick kTicksPerSecond{ 24'000 };

    MKT_NODISCARD constexpr auto ToSeconds( const core::f64 ticks ) -> core::f64 {
        return ticks / static_cast<core::f64>( kTicksPerSecond );
    }

    /** To the nearest tick. */
    MKT_NODISCARD auto ToTicks( core::f64 seconds ) -> Tick;

    /** From a time up to, and without, another. */
    struct TickRange {
        Tick mStart{};
        Tick mEnd{};

        MKT_NODISCARD constexpr auto GetLength() const -> Tick {
            return mEnd - mStart;
        }

        MKT_NODISCARD constexpr auto Contains( const Tick time ) const -> bool {
            return time >= mStart && time < mEnd;
        }

        auto operator==( const TickRange & ) const -> bool = default;
    };

    /** How a curve gets from a key to the next one. */
    enum class CurveInterpolation : core::u8 {
        eCubic,
        eLinear,
        eConstant,
        eCount,
    };

    /** Who shapes a cubic key's tangents. */
    enum class CurveTangent : core::u8 {
        eAuto,   /**< smooth, and never past the values of the keys beside it */
        eFree,   /**< set by hand, one line through the key */
        eBroken, /**< set by hand, each side for itself */
        eCount,
    };

    /** What a curve does before its first key and after its last. */
    enum class CurveEnd : core::u8 {
        eHold,
        eRepeat,
        eRepeatWithOffset, /**< each round starts where the last one ended */
        eCount,
    };

    struct CurveKey {
        Tick mTime{};
        core::f64 mValue{};
        /** Slopes in units per second, into the key and out of it. */
        core::f64 mArrive{};
        core::f64 mLeave{};
        CurveInterpolation mInterpolation{ CurveInterpolation::eCubic };
        CurveTangent mTangent{ CurveTangent::eAuto };

        auto operator==( const CurveKey & ) const -> bool = default;
    };

    /** A number over time: keys in the order of their times, at most one at a time. */
    class Curve final {
    public:
        /** Replaces the keys, in any order. */
        auto SetKeys( eastl::vector<CurveKey> keys ) -> void;

        /** Adds a key, or replaces the one at its time. */
        auto SetKey( const CurveKey &key ) -> void;

        /** Changes the value at a time and keeps how its key moves; a new key moves like the one before it. */
        auto SetValue( Tick time, core::f64 value ) -> void;

        auto RemoveKey( Tick time ) -> void;

        auto SetEnds( CurveEnd before, CurveEnd after ) -> void;

        /** Moves every key by @p offset. */
        auto Move( Tick offset ) -> void;

        /** Removes the keys the curve passes within @p tolerance of without. */
        auto Simplify( core::f64 tolerance ) -> void;

        /** @p time may lie between ticks. Without keys it is @p fallback. */
        MKT_NODISCARD auto Evaluate( core::f64 time, core::f64 fallback = 0.0 ) const -> core::f64;

        MKT_NODISCARD auto IsEmpty() const -> bool;
        MKT_NODISCARD auto GetKeys() const -> eastl::span<const CurveKey>;
        MKT_NODISCARD auto FindKey( Tick time ) const -> const CurveKey *;
        MKT_NODISCARD auto GetEndBefore() const -> CurveEnd;
        MKT_NODISCARD auto GetEndAfter() const -> CurveEnd;

        auto operator==( const Curve & ) const -> bool = default;

    private:
        // [Internal usage]
        auto UpdateTangents() -> void;

        /** The first key after @p time. */
        MKT_NODISCARD auto FindNext( core::f64 time ) const -> core::usize;

    private:
        eastl::vector<CurveKey> mKeys{};
        CurveEnd mBefore{ CurveEnd::eHold };
        CurveEnd mAfter{ CurveEnd::eHold };
    };

}// namespace mikoto::sequencer

#endif// MIKOTO_SEQUENCER_CURVE_HH
