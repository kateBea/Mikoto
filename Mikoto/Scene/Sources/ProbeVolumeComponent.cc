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

#include <Scene/Components/ProbeVolumeComponent.hh>

namespace mikoto::scene {

    auto ProbeVolumeComponent::Sanitize() -> void {
        mSize = glm::max( mSize, core::float3{ kProbeVolumeMinSize } );
        mSpacing = glm::max( mSpacing, kProbeVolumeMinSpacing );
        mLevels = glm::clamp( mLevels, 1u, kProbeVolumeMaxLevels );
        mBlendDistance = glm::max( mBlendDistance, 0.0f );
    }
}// namespace mikoto::scene
