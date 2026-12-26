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


#ifndef MIKOTO_SCENE_SYSTEMS_SMOKE_SYSTEM_HH
#define MIKOTO_SCENE_SYSTEMS_SMOKE_SYSTEM_HH

#include <Core/Core.hh>

#include <Scene/WorldSystem.hh>

namespace mikoto::scene {

    /** Lets the clips of smoke run and its bursts run out. What smoke does is up to the graphics card ( SmokeWorld ). */
    class SmokeSystem final : public WorldSystem {
    public:
        auto Update( WorldFrame &frame ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> WorldPhase override;
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_SYSTEMS_SMOKE_SYSTEM_HH
