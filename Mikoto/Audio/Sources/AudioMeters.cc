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

#include <Math/Math.hh>

#include <Audio/AudioMeters.hh>

namespace mikoto::audio {

    using namespace mikoto::core;

    static constexpr f32 kFallDecibels{ 24.0f }; /**< a second */

    // New measurements count this much against those before, which evens out the number.
    static constexpr f32 kLoadShare{ 0.05f };

    static auto GetFall( const u64 frames ) -> f32 {
        return glm::pow( 10.0f, -kFallDecibels / 20.0f * static_cast<f32>( frames ) / static_cast<f32>( kSampleRate ) );
    }

    auto LevelMeter::Measure( const f32 *samples, const u32 frames, const u64 time ) -> void {
        eastl::array<f32, 2> peaks{};

        for ( u32 sample{}; sample < frames * 2; ++sample ) {
            peaks[sample % 2] = glm::max( peaks[sample % 2], glm::abs( samples[sample] ) );
        }

        const auto held{ Read( time ) };
        mPeaks[0].store( glm::max( peaks[0], held.x ), std::memory_order_relaxed );
        mPeaks[1].store( glm::max( peaks[1], held.y ), std::memory_order_relaxed );
        mTime.store( time, std::memory_order_relaxed );
    }

    auto LevelMeter::Read( const u64 time ) const -> float2 {
        // What stopped playing isn't measured any more, and falls off here.
        const auto measured{ mTime.load( std::memory_order_relaxed ) };
        const auto fall{ GetFall( time > measured ? time - measured : 0 ) };
        return float2{ mPeaks[0].load( std::memory_order_relaxed ), mPeaks[1].load( std::memory_order_relaxed ) } * fall;
    }

    auto LoadMeter::Measure( const f64 seconds, const u32 frames ) -> void {
        if ( frames == 0 ) {
            return;
        }

        const auto share{ static_cast<f32>( seconds * kSampleRate / frames ) };
        const auto before{ mShare.load( std::memory_order_relaxed ) };
        mShare.store( before + ( share - before ) * kLoadShare, std::memory_order_relaxed );
    }

    auto LoadMeter::Read() const -> f32 {
        return mShare.load( std::memory_order_relaxed );
    }

}// namespace mikoto::audio
