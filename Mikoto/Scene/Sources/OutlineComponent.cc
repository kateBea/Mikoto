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

#include <glm/common.hpp>

#include <Scene/Components/OutlineComponent.hh>

namespace mikoto::scene {

    auto OutlineComponent::Sanitize() -> void {
        mColor = glm::clamp( mColor, core::float4{ 0.0f }, core::float4{ 1.0f } );
        mWidth = glm::clamp( mWidth, kMinWidth, kMaxWidth );
        mFade = glm::clamp( mFade, 0.0f, 1.0f );
        mBehindObjects = glm::clamp( mBehindObjects, 0.0f, 1.0f );
    }
}// namespace mikoto::scene
