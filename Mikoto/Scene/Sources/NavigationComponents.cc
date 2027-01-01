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

#include <glm/glm.hpp>

#include <Scene/Components/NavigationComponents.hh>

namespace mikoto::scene {

    // A target that moved less than this is the same one, in metres.
    static constexpr core::f64 kSameTarget{ 0.1 };

    auto NavigationSurfaceComponent::Sanitize() -> void {
        mSize = glm::max( mSize, core::float3{ kNavigationMinSize } );
        mRadius = glm::max( mRadius, kNavigationMinRadius );
        mHeight = glm::max( mHeight, kNavigationMinHeight );
        mMostSlope = glm::clamp( mMostSlope, 0.0f, kNavigationMostSlope );
        mMostStep = glm::clamp( mMostStep, 0.0f, mHeight );
        mCellSize = glm::max( mCellSize, 0.0f );
    }

    auto NavigationAgentComponent::MoveTo( const core::double3 &target ) -> void {
        if ( !mTarget || glm::distance( *mTarget, target ) > kSameTarget ) {
            mHasArrived = false;
        }

        mTarget = target;
    }

    auto NavigationAgentComponent::Stop() -> void {
        mTarget.reset();
        mHasArrived = false;
    }

    auto NavigationAgentComponent::Reset() -> void {
        Stop();
        mVelocity = {};
        mRemaining = 0.0f;
        mIsOnSurface = false;
        mIsDriven = false;
    }

    auto NavigationAgentComponent::Sanitize() -> void {
        mSpeed = glm::max( mSpeed, 0.0f );
        mAcceleration = glm::max( mAcceleration, 0.0f );
        mTurnSpeed = glm::max( mTurnSpeed, 0.0f );
        mStoppingDistance = glm::max( mStoppingDistance, 0.0f );
        mRadius = glm::max( mRadius, kNavigationMinRadius );
        mHeight = glm::max( mHeight, kNavigationMinHeight );
    }
}// namespace mikoto::scene
