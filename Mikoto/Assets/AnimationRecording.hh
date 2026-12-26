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

#ifndef MIKOTO_ASSETS_ANIMATION_RECORDING_HH
#define MIKOTO_ASSETS_ANIMATION_RECORDING_HH

#include <EASTL/span.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Assets/AssetAnimation.hh>
#include <Assets/AssetModel.hh>
#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::asset {

    /** The poses of one armature over time, written down to become a clip of its own. */
    class AnimationRecording final {
    public:
        explicit AnimationRecording( ModelHandle model, core::u32 rig = 0 );

        /** Takes a pose: each joint in the model's space. One too soon after the last is left out. */
        auto Add( core::f32 seconds, eastl::span<const core::float4x4> joints ) -> void;

        /** The clip, with only the keys it needs. Throws when it can't be built, such as from fewer than two poses. */
        MKT_NODISCARD auto Build( eastl::string_view name ) const -> core::Ref<Animation>;

        MKT_NODISCARD auto GetPoseCount() const -> core::usize;

    private:
        /** A joint relative to its parent. */
        struct Joint {
            core::float3 mPosition{};
            core::quat mRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
            core::float3 mScale{ 1.0f };
        };

    private:
        ModelHandle mModel{};
        core::u32 mRig{};
        eastl::vector<core::f32> mTimes{};
        /** All joints of the first pose, then those of the next. */
        eastl::vector<Joint> mJoints{};
    };

}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_ANIMATION_RECORDING_HH
