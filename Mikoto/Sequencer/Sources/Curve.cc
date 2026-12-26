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

#include <Sequencer/Curve.hh>

namespace mikoto::sequencer {

    using namespace mikoto::core;

    static auto Seconds( const CurveKey &from, const CurveKey &to ) -> f64 {
        return ToSeconds( static_cast<f64>( to.mTime - from.mTime ) );
    }

    static auto Slope( const CurveKey &from, const CurveKey &to ) -> f64 {
        return ( to.mValue - from.mValue ) / Seconds( from, to );
    }

    // Between two keys, by @p share of the way.
    static auto Interpolate( const CurveKey &from, const CurveKey &to, const f64 share ) -> f64 {
        switch ( from.mInterpolation ) {
            case CurveInterpolation::eConstant: return from.mValue;
            case CurveInterpolation::eLinear: return from.mValue + ( to.mValue - from.mValue ) * share;
            default: break;
        }

        // Cubic Hermite.
        const auto seconds{ Seconds( from, to ) };
        const auto square{ share * share };
        const auto cube{ square * share };

        return ( 2.0 * cube - 3.0 * square + 1.0 ) * from.mValue + ( cube - 2.0 * square + share ) * seconds * from.mLeave +
               ( 3.0 * square - 2.0 * cube ) * to.mValue + ( cube - square ) * seconds * to.mArrive;
    }

    auto ToTicks( const f64 seconds ) -> Tick {
        return std::llround( seconds * static_cast<f64>( kTicksPerSecond ) );
    }

    auto Curve::SetKeys( eastl::vector<CurveKey> keys ) -> void {
        eastl::stable_sort( keys.begin(), keys.end(), []( const CurveKey &left, const CurveKey &right ) { return left.mTime < right.mTime; } );

        // Of several at one time the last one counts.
        mKeys.clear();

        for ( const auto &key: keys ) {
            if ( !mKeys.empty() && mKeys.back().mTime == key.mTime ) {
                mKeys.back() = key;
            }
            else {
                mKeys.push_back( key );
            }
        }

        UpdateTangents();
    }

    auto Curve::SetKey( const CurveKey &key ) -> void {
        const auto place{ eastl::lower_bound( mKeys.begin(), mKeys.end(), key.mTime, []( const CurveKey &candidate, const Tick time ) {
            return candidate.mTime < time;
        } ) };

        if ( place != mKeys.end() && place->mTime == key.mTime ) {
            *place = key;
        }
        else {
            mKeys.insert( place, key );
        }

        UpdateTangents();
    }

    auto Curve::SetValue( const Tick time, const f64 value ) -> void {
        CurveKey key{ .mTime = time };

        if ( const auto *existing{ FindKey( time ) } ) {
            key = *existing;
        }
        else if ( !mKeys.empty() ) {
            const auto next{ FindNext( static_cast<f64>( time ) ) };
            key.mInterpolation = mKeys[next > 0 ? next - 1 : 0].mInterpolation;
        }

        key.mValue = value;
        SetKey( key );
    }

    auto Curve::RemoveKey( const Tick time ) -> void {
        eastl::erase_if( mKeys, [time]( const CurveKey &key ) { return key.mTime == time; } );
        UpdateTangents();
    }

    auto Curve::SetEnds( const CurveEnd before, const CurveEnd after ) -> void {
        mBefore = before;
        mAfter = after;
    }

    auto Curve::Move( const Tick offset ) -> void {
        for ( auto &key: mKeys ) {
            key.mTime += offset;
        }
    }

    // Ramer, Douglas and Peucker: keeps the key farthest from the curve without it, until none is far.
    auto Curve::Simplify( const f64 tolerance ) -> void {
        if ( mKeys.size() < 3 ) {
            return;
        }

        const auto all{ mKeys };
        eastl::vector<usize> kept{ 0, all.size() - 1 };

        for ( auto added{ true }; added; ) {
            added = false;
            Curve candidate{};
            eastl::vector<CurveKey> keys{};

            for ( const auto index: kept ) {
                keys.push_back( all[index] );
            }

            candidate.SetKeys( eastl::move( keys ) );
            eastl::vector<usize> next{ kept };

            // One more key in every stretch that is too far off, then again with their tangents.
            for ( usize stretch{}; stretch + 1 < kept.size(); ++stretch ) {
                usize farthest{};
                auto distance{ tolerance };

                for ( auto index{ kept[stretch] + 1 }; index < kept[stretch + 1]; ++index ) {
                    const auto error{ std::abs( candidate.Evaluate( static_cast<f64>( all[index].mTime ) ) - all[index].mValue ) };

                    if ( error > distance ) {
                        distance = error;
                        farthest = index;
                    }
                }

                if ( farthest != 0 ) {
                    next.push_back( farthest );
                    added = true;
                }
            }

            eastl::sort( next.begin(), next.end() );
            kept = eastl::move( next );
        }

        eastl::vector<CurveKey> keys{};

        for ( const auto index: kept ) {
            keys.push_back( all[index] );
        }

        SetKeys( eastl::move( keys ) );

        // What never moves needs a single key.
        const auto still{ eastl::all_of( mKeys.begin(), mKeys.end(), [this, tolerance]( const CurveKey &key ) {
            return std::abs( key.mValue - mKeys.front().mValue ) <= tolerance;
        } ) };

        if ( still && kept.size() == 2 ) {
            mKeys.resize( 1 );
        }
    }

    // Fritsch and Butland's slopes: the weighted harmonic mean of the two beside a key, and level where
    // the values turn, so the curve stays between its keys.
    auto Curve::UpdateTangents() -> void {
        for ( usize index{}; index < mKeys.size(); ++index ) {
            auto &key{ mKeys[index] };

            if ( key.mTangent != CurveTangent::eAuto ) {
                continue;
            }

            key.mArrive = 0.0;
            key.mLeave = 0.0;

            if ( index == 0 || index + 1 == mKeys.size() ) {
                continue;
            }

            const auto &previous{ mKeys[index - 1] };
            const auto &next{ mKeys[index + 1] };
            const auto before{ Slope( previous, key ) };
            const auto after{ Slope( key, next ) };

            if ( before * after <= 0.0 ) {
                continue;
            }

            const auto toKey{ Seconds( previous, key ) };
            const auto fromKey{ Seconds( key, next ) };
            const auto first{ 2.0 * fromKey + toKey };
            const auto second{ fromKey + 2.0 * toKey };
            key.mArrive = ( first + second ) / ( first / before + second / after );
            key.mLeave = key.mArrive;
        }
    }

    auto Curve::FindNext( const f64 time ) const -> usize {
        const auto next{ eastl::upper_bound( mKeys.begin(), mKeys.end(), time, []( const f64 value, const CurveKey &key ) {
            return value < static_cast<f64>( key.mTime );
        } ) };

        return static_cast<usize>( next - mKeys.begin() );
    }

    auto Curve::Evaluate( f64 time, const f64 fallback ) const -> f64 {
        if ( mKeys.empty() ) {
            return fallback;
        }

        const auto start{ static_cast<f64>( mKeys.front().mTime ) };
        const auto end{ static_cast<f64>( mKeys.back().mTime ) };
        const auto behaviour{ time < start ? mBefore : time > end ? mAfter : CurveEnd::eHold };
        f64 offset{};

        if ( behaviour != CurveEnd::eHold && end > start ) {
            const auto round{ std::floor( ( time - start ) / ( end - start ) ) };
            time -= round * ( end - start );
            offset = behaviour == CurveEnd::eRepeatWithOffset ? round * ( mKeys.back().mValue - mKeys.front().mValue ) : 0.0;
        }

        const auto next{ FindNext( time ) };

        if ( next == 0 ) {
            return mKeys.front().mValue + offset;
        }

        if ( next == mKeys.size() ) {
            return mKeys.back().mValue + offset;
        }

        const auto &from{ mKeys[next - 1] };
        const auto &to{ mKeys[next] };

        return Interpolate( from, to, ( time - static_cast<f64>( from.mTime ) ) / static_cast<f64>( to.mTime - from.mTime ) ) + offset;
    }

    auto Curve::IsEmpty() const -> bool {
        return mKeys.empty();
    }

    auto Curve::GetKeys() const -> eastl::span<const CurveKey> {
        return mKeys;
    }

    auto Curve::FindKey( const Tick time ) const -> const CurveKey * {
        const auto found{ eastl::find_if( mKeys.begin(), mKeys.end(), [time]( const CurveKey &key ) { return key.mTime == time; } ) };
        return found != mKeys.end() ? &*found : nullptr;
    }

    auto Curve::GetEndBefore() const -> CurveEnd {
        return mBefore;
    }

    auto Curve::GetEndAfter() const -> CurveEnd {
        return mAfter;
    }

}// namespace mikoto::sequencer
