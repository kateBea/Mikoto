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


#include <Scene/Components/WeatherComponent.hh>

namespace mikoto::scene {

    using namespace core;

    static constexpr f32 kMaxPrecipitation{ 300.0f };
    static constexpr f32 kMinTemperature{ -60.0f };
    static constexpr f32 kMaxTemperature{ 60.0f };
    static constexpr f32 kMaxSnowDepth{ 2.0f };

    auto WeatherComponent::TransitionTo( const WeatherState &state, const f32 seconds ) -> void {
        const auto share{ mTransition.mSeconds > 0.0f ? mTransition.mPassed / mTransition.mSeconds : 1.0f };
        mTransition = { .mFrom = Mix( mTransition.mFrom, mState, glm::clamp( share, 0.0f, 1.0f ) ), .mSeconds = glm::max( seconds, 0.0f ) };
        mState = state;
        Sanitize();
    }

    auto WeatherComponent::Sanitize() -> void {
        mSize = glm::max( mSize, float3{ 0.1f } );
        mBlendDistance = glm::max( mBlendDistance, 0.0f );
        mState.mPrecipitation = glm::clamp( mState.mPrecipitation, 0.0f, kMaxPrecipitation );
        mState.mTemperature = glm::clamp( mState.mTemperature, kMinTemperature, kMaxTemperature );
        mState.mVisibility = glm::clamp( mState.mVisibility, 1.0f, kClearVisibility );
        mState.mLightningPerMinute = glm::clamp( mState.mLightningPerMinute, 0.0f, 60.0f );
        mState.mCloudCoverage = glm::min( mState.mCloudCoverage, 1.0f );
        mState.mFogColor = glm::clamp( mState.mFogColor, 0.0f, 1.0f );
        mGround.mWetness = glm::clamp( mGround.mWetness, 0.0f, 1.0f );
        mGround.mPuddles = glm::clamp( mGround.mPuddles, 0.0f, 1.0f );
        mGround.mSnowDepth = glm::clamp( mGround.mSnowDepth, 0.0f, kMaxSnowDepth );
        mGroundSpeed = glm::max( mGroundSpeed, 0.0f );
        mDryingMinutes = glm::max( mDryingMinutes, 0.1f );
    }

    auto WeatherComponent::HasSameSettings( const WeatherComponent &other ) const -> bool {
        return mIsEverywhere == other.mIsEverywhere && mSize == other.mSize && mBlendDistance == other.mBlendDistance && mPriority == other.mPriority &&
               mState == other.mState && mGround == other.mGround && mChangesGround == other.mChangesGround && mGroundSpeed == other.mGroundSpeed &&
               mDryingMinutes == other.mDryingMinutes;
    }
}// namespace mikoto::scene
