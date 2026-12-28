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

#ifndef MIKOTO_ANIMATION_HEAD_BINDING_HH
#define MIKOTO_ANIMATION_HEAD_BINDING_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Animation/Skeleton.hh>
#include <Animation/SkinningPalette.hh>

namespace mikoto::animation {

    /** Which joint of a skin moves the head, and how the head stands in the mesh before any joint moves. */
    struct HeadBinding {
        core::i32 mJoint{ kInvalidJointID }; /**< in the skin's list; -1 without a head */
        core::float3 mForward{ 0.0f, 0.0f, 1.0f };
        core::float3 mUp{ 0.0f, 1.0f, 0.0f };
    };

    /** Goes by the joints' names and by where hips, legs and head are. Without them the head looks along +Z. */
    MKT_NODISCARD auto FindHead( const MeshSkinBinding &skin, const Skeleton &skeleton ) -> HeadBinding;
}// namespace mikoto::animation

#endif// MIKOTO_ANIMATION_HEAD_BINDING_HH
