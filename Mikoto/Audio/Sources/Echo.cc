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
#include <glm/exponential.hpp>

#include <Audio/Echo.hh>

namespace mikoto::audio {
    using namespace mikoto::core;

    static constexpr f32 kSpeedOfSound{ 343.0f };

    static constexpr f32 kShortestSeconds{ 0.1f };
    static constexpr f32 kLongestSeconds{ 20.0f };
    static constexpr f32 kSmallestSize{ 1.0f };
    static constexpr f32 kLargestSize{ 100.0f };

    // The delays as parts of the way between two walls. None is a multiple of another, or they would ring.
    static constexpr eastl::array kLineLengths{ 0.61f, 0.71f, 0.79f, 0.86f, 0.93f, 1.03f, 1.13f, 1.23f };
    static constexpr f32 kShortestLine{ 0.004f }; // seconds
    // The first answer comes from the nearest wall.
    static constexpr f32 kAheadPart{ 0.5f };
    static constexpr f32 kLongestAhead{ 0.1f };

    // Small delays that blur each sound before it goes around, after Dattorro ( 1997 ).
    static constexpr eastl::array kDiffuserSeconds{ 0.00477f, 0.0036f, 0.01273f, 0.00931f };
    static constexpr eastl::array kDiffuserGains{ 0.75f, 0.75f, 0.625f, 0.625f };
    static constexpr f32 kSideOffset{ 1.07f }; // the right ear's are a little longer

    // Left and right add the lines up with other signs, so both hear an echo of their own.
    static constexpr eastl::array kLeftSigns{ 1.0f, -1.0f, 1.0f, -1.0f, 1.0f, -1.0f, 1.0f, -1.0f };
    static constexpr eastl::array kRightSigns{ 1.0f, 1.0f, -1.0f, -1.0f, 1.0f, 1.0f, -1.0f, -1.0f };

    static constexpr f32 kDullestPart{ 0.08f }; // how much shorter the highest sounds last without brightness
    static constexpr f32 kPresenceSeconds{ 0.05f };
    static constexpr f32 kGlide{ 0.05f };      // samples that a delay changes its length by, for each one played
    static constexpr f32 kSilence{ 0.00001f };
    static constexpr f32 kOutput{ 0.6f };      // at full level, the echo carries as much as the sound itself
    static constexpr f32 kDecay{ -3.0f };      // a thousandth, as a power of ten

    auto SanitizeEcho( const EchoSettings &settings ) -> EchoSettings {
        const auto fit = []( const f32 value, const f32 low, const f32 high, const f32 standard ) {
            return value == value ? glm::clamp( value, low, high ) : standard;
        };

        const EchoSettings standard{};
        return {
            .mSeconds = fit( settings.mSeconds, kShortestSeconds, kLongestSeconds, standard.mSeconds ),
            .mSize = fit( settings.mSize, kSmallestSize, kLargestSize, standard.mSize ),
            .mBrightness = fit( settings.mBrightness, 0.0f, 1.0f, standard.mBrightness ),
            .mLevel = fit( settings.mLevel, 0.0f, 1.0f, standard.mLevel ),
        };
    }

    auto GetEchoPreset( const EchoPreset preset ) -> EchoSettings {
        switch ( preset ) {
            case EchoPreset::eHall: return { .mSeconds = 2.2f, .mSize = 28.0f, .mBrightness = 0.5f, .mLevel = 0.4f };
            case EchoPreset::eCathedral: return { .mSeconds = 6.0f, .mSize = 55.0f, .mBrightness = 0.35f, .mLevel = 0.5f };
            case EchoPreset::eCave: return { .mSeconds = 3.2f, .mSize = 18.0f, .mBrightness = 0.25f, .mLevel = 0.55f };
            case EchoPreset::eTunnel: return { .mSeconds = 1.8f, .mSize = 4.0f, .mBrightness = 0.7f, .mLevel = 0.5f };
            case EchoPreset::eForest: return { .mSeconds = 0.9f, .mSize = 40.0f, .mBrightness = 0.15f, .mLevel = 0.12f };
            default: return {};
        }
    }

    auto Echo::Delay::Resize( const usize length ) -> void {
        mSamples.assign( length, 0.0f );
        mCursor = 0;
    }

    auto Echo::Delay::Push( const f32 sample ) -> void {
        mSamples[mCursor] = sample;
        mCursor = mCursor + 1 == mSamples.size() ? 0 : mCursor + 1;
    }

    auto Echo::Delay::Read( const f32 samplesAgo ) const -> f32 {
        const auto whole{ static_cast<usize>( samplesAgo ) };
        const auto between{ samplesAgo - static_cast<f32>( whole ) };
        const auto at = [this]( const usize ago ) {
            return mSamples[mCursor >= ago ? mCursor - ago : mCursor + mSamples.size() - ago];
        };

        return glm::mix( at( whole ), at( whole + 1 ), between );
    }

    auto Echo::Prepare( const f32 sampleRate ) -> void {
        mSampleRate = sampleRate;
        static constexpr usize kSpare{ 4 };
        const auto toSamples = [sampleRate]( const f32 seconds ) {
            return static_cast<usize>( seconds * sampleRate ) + kSpare;
        };

        for ( usize line{}; line < kLines; ++line ) {
            const auto length{ toSamples( kLargestSize * kLineLengths[line] / kSpeedOfSound ) };
            mLines[line].mDelay.Resize( length );
            mLongest = eastl::max( mLongest, length );
        }

        for ( usize side{}; side < mChannels.size(); ++side ) {
            auto &channel{ mChannels[side] };
            channel.mAhead.Resize( toSamples( kLongestAhead ) );

            for ( usize diffuser{}; diffuser < kDiffusers; ++diffuser ) {
                channel.mDiffusers[diffuser].Resize( toSamples( kDiffuserSeconds[diffuser] * ( side == 0 ? 1.0f : kSideOffset ) ) );
            }
        }

        mQuietFrames = mLongest;
        SetSettings( {} );
    }

    auto Echo::SetSettings( const EchoSettings &settings ) -> void {
        const auto values{ SanitizeEcho( settings ) };
        const bool isAtRest{ IsAtRest() };
        const auto wall{ values.mSize / kSpeedOfSound };
        mAhead = glm::max( glm::min( wall * kAheadPart, kLongestAhead ) * mSampleRate, 1.0f );
        f32 kept{};

        for ( usize index{}; index < kLines; ++index ) {
            auto &line{ mLines[index] };
            const auto seconds{ glm::max( wall * kLineLengths[index], kShortestLine * kLineLengths[index] ) };
            line.mTargetLength = seconds * mSampleRate;

            // Nobody hears a jump while it is quiet. Otherwise it glides there.
            if ( isAtRest ) {
                line.mLength = line.mTargetLength;
            }

            // So much is lost on each round that a thousandth is left after the wanted time. High sounds lose more.
            const auto gain{ glm::pow( 10.0f, kDecay * seconds / values.mSeconds ) };
            const auto highGain{ glm::pow( 10.0f, kDecay * seconds / ( values.mSeconds * glm::mix( kDullestPart, 1.0f, values.mBrightness ) ) ) };
            const auto ratio{ highGain / gain };
            line.mGain = gain;
            line.mDamping = ( 1.0f - ratio ) / ( 1.0f + ratio );
            kept += gain * gain / static_cast<f32>( kLines );
        }

        // What goes around adds up: a long echo isn't meant to be a louder one.
        mOutputGain = kOutput * values.mLevel * glm::sqrt( 1.0f - kept );
    }

    auto Echo::SetPresence( const f32 presence ) -> void {
        mTargetPresence = glm::clamp( presence, 0.0f, 1.0f );
    }

    auto Echo::Diffuse( Channel &channel, f32 sample ) const -> f32 {
        for ( usize index{}; index < kDiffusers; ++index ) {
            auto &diffuser{ channel.mDiffusers[index] };
            const auto delayed{ diffuser.Read( static_cast<f32>( diffuser.mSamples.size() - 2 ) ) };
            const auto stored{ sample - kDiffuserGains[index] * delayed };
            diffuser.Push( stored );
            sample = delayed + kDiffuserGains[index] * stored;
        }

        return sample;
    }

    auto Echo::Process( const f32 *input, f32 *output, const u32 frames ) -> void {
        const auto presenceStep{ 1.0f / ( kPresenceSeconds * mSampleRate ) };
        f32 loudest{};

        for ( u32 frame{}; frame < frames; ++frame ) {
            mPresence += glm::clamp( mTargetPresence - mPresence, -presenceStep, presenceStep );
            eastl::array<f32, 2> heard{};

            for ( usize side{}; side < heard.size(); ++side ) {
                auto &channel{ mChannels[side] };
                channel.mAhead.Push( input[frame * 2 + side] * mPresence );
                heard[side] = Diffuse( channel, channel.mAhead.Read( mAhead ) );
            }

            eastl::array<f32, kLines> arriving{};
            f32 sum{};
            f32 left{};
            f32 right{};

            for ( usize index{}; index < kLines; ++index ) {
                auto &line{ mLines[index] };
                line.mLength += glm::clamp( line.mTargetLength - line.mLength, -kGlide, kGlide );
                line.mLast = glm::mix( line.mDelay.Read( line.mLength ), line.mLast, line.mDamping );
                arriving[index] = line.mLast * line.mGain;
                sum += arriving[index];
                left += line.mLast * kLeftSigns[index];
                right += line.mLast * kRightSigns[index];
            }

            // Every line gets something of all the others, and nothing is lost by it ( Householder's reflection ).
            const auto shared{ sum * 2.0f / static_cast<f32>( kLines ) };

            for ( usize index{}; index < kLines; ++index ) {
                mLines[index].mDelay.Push( arriving[index] - shared + heard[index % 2] );
            }

            output[frame * 2] += left * mOutputGain;
            output[frame * 2 + 1] += right * mOutputGain;
            loudest = glm::max( loudest, glm::max( glm::abs( left ), glm::abs( right ) ) );
            loudest = glm::max( loudest, glm::max( glm::abs( heard[0] ), glm::abs( heard[1] ) ) );
        }

        mQuietFrames = loudest < kSilence ? eastl::min( mQuietFrames + frames, mLongest ) : 0;
    }

    auto Echo::IsAtRest() const -> bool {
        return mQuietFrames >= mLongest && mTargetPresence == 0.0f && mPresence == 0.0f;
    }
}// namespace mikoto::audio
