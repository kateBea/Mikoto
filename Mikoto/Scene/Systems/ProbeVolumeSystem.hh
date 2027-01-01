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

#ifndef MIKOTO_SCENE_SYSTEMS_PROBE_VOLUME_SYSTEM_HH
#define MIKOTO_SCENE_SYSTEMS_PROBE_VOLUME_SYSTEM_HH

#include <EASTL/string.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Graphics/Modules/Lighting/ProbeVolumes.hh>

#include <Scene/WorldSystem.hh>

namespace mikoto::scene {

    /**
     * Reads the baked light of the world's probe volumes, and bakes them when asked. A bake is good for one place,
     * size and spacing: volumes that changed since are lit by the sky until they are baked again.
     */
    class ProbeVolumeSystem final : public WorldSystem {
    public:
        auto Detach( World &world ) -> void override;
        auto Update( WorldFrame &frame ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> WorldPhase override;

        /** Whether this device can bake. */
        MKT_NODISCARD static auto CanBake() -> bool;

    private:
        struct VolumeState {
            eastl::string mStamp{}; // what was last looked for on disk
            core::u32 mBakeRequests{};
        };

        /** Where things are, for the bake: probes stand closer there. */
        static auto Bake( World &world, core::u64 volume, const graphics::ProbeVolumeDescription &description, graphics::ProbeVolumeFile file ) -> void;

    private:
        ankerl::unordered_dense::map<core::u64, VolumeState> mVolumes{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_SYSTEMS_PROBE_VOLUME_SYSTEM_HH
