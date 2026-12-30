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

#include <Physics/PhysicsVehicleState.hh>

namespace mikoto::physics {
    using namespace mikoto::core;

    auto PhysicsWheelState::GetCompression() const -> f32 {
        const auto travel{ mLongestSuspension - mShortestSuspension };
        return travel > 0.0f ? glm::clamp( ( mLongestSuspension - mSuspensionLength ) / travel, 0.0f, 1.0f ) : 0.0f;
    }

    auto PhysicsWheelState::GetUsedGrip() const -> f32 {
        if ( mDriveGrip <= 0.0f || mSideGrip <= 0.0f ) {
            return 0.0f;
        }

        // Each direction has its own limit, as the solver treats them.
        return glm::clamp( glm::max( glm::abs( mDriveForce ) / mDriveGrip, glm::abs( mSideForce ) / mSideGrip ), 0.0f, 1.0f );
    }

}// namespace mikoto::physics
