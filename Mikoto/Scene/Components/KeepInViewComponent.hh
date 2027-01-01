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

#ifndef MIKOTO_SCENE_COMPONENTS_KEEP_IN_VIEW_COMPONENT_HH
#define MIKOTO_SCENE_COMPONENTS_KEEP_IN_VIEW_COMPONENT_HH

#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {

    /**
     * Keeps its actor in view: meshes and sprites between it and the camera fade while the game runs, such as trees
     * and roofs. What the actor itself stands in, such as a room that is one mesh, stays.
     */
    struct KeepInViewComponent {
        /** Where to look at the actor, in meters above its origin. */
        core::f32 mHeight{ 1.0f };
        /** So much room around the way to the camera stays free, in meters. */
        core::f32 mRadius{ 0.4f };
        /** How much is left of a thing that has faded, from 0 to 1. */
        core::f32 mRemaining{ 0.25f };
        /** How long it takes to fade, and to come back. */
        core::f32 mFadeSeconds{ 0.3f };
        /** Only things in this layer fade; empty for all. */
        eastl::optional<core::u32> mLayer{};
    };

    /** A mesh or sprite that has faded for the camera. Runtime state, set by the KeepInViewSystem; it keeps its shadow. */
    struct FadedComponent {
        /** 0 is all there, 1 is gone. */
        core::f32 mAmount{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_KEEP_IN_VIEW_COMPONENT_HH
