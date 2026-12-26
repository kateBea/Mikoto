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

#include <Scene/Components/SmokeComponent.hh>

namespace mikoto::scene {

    using namespace core;

    static constexpr f32 kMaxSize{ 1'000.0f };
    static constexpr f32 kMaxAnisotropy{ 0.9f };

    static auto SanitizeSource( SmokeSource &source ) -> void {
        source.mRadius = glm::max( source.mRadius, kMinSmokeVoxelSize );
        source.mDensity = glm::clamp( source.mDensity, 0.0f, 1.0f );
        source.mHeat = glm::clamp( source.mHeat, 0.0f, 1.0f );
        source.mUnevenness = glm::clamp( source.mUnevenness, 0.0f, 1.0f );
    }

    auto SmokeComponent::Burst( const SmokeSource &source, const f32 seconds ) -> void {
        mBursts.push_back( { .mSource = source, .mSeconds = glm::max( seconds, 0.0f ) } );
        SanitizeSource( mBursts.back().mSource );
    }

    auto SmokeComponent::Restart() -> void {
        mBursts.clear();
        mClipTime = 0.0;
        ++mRestarts;
    }

    auto SmokeComponent::Sanitize() -> void {
        mSize = glm::clamp( mSize, float3{ kMinSmokeVoxelSize * 8.0f }, float3{ kMaxSize } );
        mVoxelSize = glm::clamp( mVoxelSize, kMinSmokeVoxelSize, kMaxSize );
        mLook.mColor = glm::clamp( mLook.mColor, float3{ 0.0f }, float3{ 1.0f } );
        mLook.mDensity = glm::max( mLook.mDensity, 0.0f );
        mLook.mAnisotropy = glm::clamp( mLook.mAnisotropy, -kMaxAnisotropy, kMaxAnisotropy );
        mLook.mFire = glm::max( mLook.mFire, 0.0f );
        mMotion.mSwirl = glm::max( mMotion.mSwirl, 0.0f );
        mMotion.mTurbulence = glm::max( mMotion.mTurbulence, 0.0f );
        mMotion.mWind = glm::max( mMotion.mWind, 0.0f );
        mMotion.mCooling = glm::max( mMotion.mCooling, 0.0f );
        mMotion.mFading = glm::max( mMotion.mFading, 0.0f );
        mMotion.mIterations = glm::clamp( mMotion.mIterations, 1u, kMaxSmokeIterations );
        mSpeed = glm::max( mSpeed, 0.0f );
        mSources.resize( eastl::min( mSources.size(), kMaxSmokeSources ) );
        eastl::for_each( mSources.begin(), mSources.end(), &SanitizeSource );
    }

    auto SmokeComponent::HasSameSettings( const SmokeComponent &other ) const -> bool {
        return mMode == other.mMode && mLook == other.mLook && mSize == other.mSize && mVoxelSize == other.mVoxelSize && mMotion == other.mMotion &&
               mSources == other.mSources && mClip.GetPathTyped<eastl::string_view>() == other.mClip.GetPathTyped<eastl::string_view>() &&
               mSpeed == other.mSpeed && mIsLooping == other.mIsLooping;
    }
}// namespace mikoto::scene
