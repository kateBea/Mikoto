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


#include <EASTL/tuple.h>

#include <glm/glm.hpp>

#include <Assets/Fracture.hh>

#include <Scene/Components/DestructibleComponent.hh>

namespace mikoto::scene {

    using namespace core;

    static constexpr f32 kLeastDensity{ 1.0f };
    static constexpr f32 kLeastStrength{ 1.0f };

    auto DestructibleComponent::Sanitize() -> void {
        mDensity = glm::max( mDensity, kLeastDensity );
        mStrength = glm::max( mStrength, kLeastStrength );
        mInnerStrength = glm::max( mInnerStrength, 1.0f );
        mHitSpeed = glm::max( mHitSpeed, 0.0f );
        mHitRadius = glm::max( mHitRadius, 0.0f );
        mFriction = glm::max( mFriction, 0.0f );
        mRestitution = glm::clamp( mRestitution, 0.0f, 1.0f );
        mDebris.mLifetime = glm::max( mDebris.mLifetime, 0.0f );
        mDebris.mSmallestBody = glm::max( mDebris.mSmallestBody, 0.0f );
        mEffectSeconds = glm::max( mEffectSeconds, 0.0f );
    }

    auto DestructibleComponent::Repair() -> void {
        const auto revision{ mState.mRevision };
        mState = {};
        mState.mRevision = revision + 1;
    }

    auto DestructibleComponent::GetFracture() const -> const eastl::shared_ptr<const asset::Fracture> & {
        if ( mLoadedPath != mFracture ) {
            mLoadedPath = mFracture;
            mLoaded = mFracture.IsEmpty() ? nullptr : asset::Fracture::Load( mFracture );
        }

        return mLoaded;
    }

    auto DestructibleComponent::ReloadFracture() -> void {
        mLoadedPath = {};
        mLoaded = {};
    }

    auto DestructibleComponent::HasSameSettings( const DestructibleComponent &other ) const -> bool {
        const auto getSettings{ []( const DestructibleComponent &component ) {
            return eastl::tie( component.mFracture, component.mInsideMaterial, component.mIncludesChildren, component.mDensity, component.mStrength,
                component.mInnerStrength, component.mHitSpeed, component.mHitRadius, component.mUsesStress, component.mAnchors, component.mFriction,
                component.mRestitution, component.mDebris, component.mBreakEffect, component.mHitEffect, component.mEffectSeconds, component.mState );
        } };

        return getSettings( *this ) == getSettings( other );
    }
}// namespace mikoto::scene
