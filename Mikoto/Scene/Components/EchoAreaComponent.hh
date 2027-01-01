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

#ifndef MIKOTO_SCENE_COMPONENTS_ECHO_AREA_COMPONENT_HH
#define MIKOTO_SCENE_COMPONENTS_ECHO_AREA_COMPONENT_HH

#include <EASTL/vector.h>

#include <Audio/Echo.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {
    class World;

    /** A place that answers to sounds, such as a cave. Whoever listens in it hears all sounds in space with its echo. */
    struct EchoAreaComponent {
        audio::EchoSettings mEcho{};

        /** From its actor to the sides of the box, in the actor's own space. */
        core::float3 mHalfExtents{ 5.0f };
        /** So far around the box, in meters, its echo fades. */
        core::f32 mFadeDistance{ 2.0f };
        /** The whole world instead of a box. Areas with a box come before it. */
        bool mIsEverywhere{};
    };

    /** The areas somebody at @p position hears, with the smallest first: a room in a hall counts more than the hall. */
    MKT_NODISCARD auto GetEchoPlaces( const World &world, const core::float3 &position ) -> eastl::vector<audio::EchoPlace>;
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_ECHO_AREA_COMPONENT_HH
