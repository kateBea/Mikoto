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

#ifndef MIKOTO_MEDIAPLAYER_VIDEO_VIDEO_WORLD_SYSTEM_HH
#define MIKOTO_MEDIAPLAYER_VIDEO_VIDEO_WORLD_SYSTEM_HH

#include <Core/Core.hh>

#include <Scene/WorldSystem.hh>

namespace mikoto::mediaplayer {

    /** Advances video players. Idle players show silent posters that inspector controls can
     * step; leaving a state silences them, so only the visible world plays audio.
     */
    class VideoWorldSystem final : public scene::WorldSystem {
    public:
        MKT_NODISCARD auto GetPhase() const -> scene::WorldPhase override;

        auto Update( scene::WorldFrame &frame ) -> void override;
        auto OnStateChanged( scene::World &world, scene::WorldState previous, scene::WorldState next ) -> void override;

        /** Registers the system for every world created from now on ( with the scene systems ). */
        static auto Register() -> void;
        static auto Unregister() -> void;
    };
}// namespace mikoto::mediaplayer

#endif// MIKOTO_MEDIAPLAYER_VIDEO_VIDEO_WORLD_SYSTEM_HH
