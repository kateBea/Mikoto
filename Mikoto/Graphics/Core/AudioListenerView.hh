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

#ifndef MIKOTO_GRAPHICS_CORE_AUDIO_LISTENER_VIEW_HH
#define MIKOTO_GRAPHICS_CORE_AUDIO_LISTENER_VIEW_HH

#include <EASTL/fixed_vector.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::graphics {

    /** What an arrow of a listener stands for. */
    enum class AudioListenerArrowType : core::u8 {
        eForward,
        eUp,
        eRight,
        eVelocity,
        eCount
    };

    /** A direction of a listener, from where it stands. */
    struct AudioListenerArrow {
        AudioListenerArrowType mType{ AudioListenerArrowType::eForward };
        core::float3 mVector{};
        core::float4 mColor{};
    };

    /** A sound a listener hears from a place in the world. */
    struct HeardSound {
        core::u32 mActorID{};
        core::float3 mPosition{};
        /** After the distance to the listener, with 0 as loud as the clip. */
        core::f32 mDecibels{};
        /** Brighter when louder. */
        core::float4 mColor{};
    };

    /** What a view shows of a listener: the overlay draws the lines, and names are left to the application. */
    struct AudioListenerView {
        core::float3 mPosition{};
        /** In meters per second. */
        core::f32 mSpeed{};

        eastl::fixed_vector<AudioListenerArrow, static_cast<core::usize>( AudioListenerArrowType::eCount ), false> mArrows{};
        eastl::vector<HeardSound> mSounds{};
    };

    /** The active listeners of a world: all of them, or only the selected actor's. */
    MKT_NODISCARD auto GetAudioListenerViews( const scene::World &world, bool showAll, core::u64 selectedActor ) -> eastl::vector<AudioListenerView>;
}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_CORE_AUDIO_LISTENER_VIEW_HH
