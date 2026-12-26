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

#ifndef MIKOTO_RENDERER_PROBE_VOLUMES_PROBE_VOLUME_SCENE_HH
#define MIKOTO_RENDERER_PROBE_VOLUMES_PROBE_VOLUME_SCENE_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/ProbeVolumes/ProbeVolumeBake.hh>

namespace mikoto::scene {
    struct ProbeVolumeComponent;
    class World;
}

namespace mikoto::renderer {

    /** A volume with light, where its actor is now. */
    struct PlacedProbeVolume {
        ProbeVolumeShape mShape{};
        ProbeVolumeTextures mTextures{};
        core::float3 mCenter{};
        core::f32 mCubicMeters{};
    };

    MKT_NODISCARD auto GetProbeVolumeDescription( const scene::ProbeVolumeComponent &volume, const core::float4x4 &transform ) -> ProbeVolumeDescription;

    /** Every baked volume of a world. The smallest first: a room inside of a house goes before the house. */
    MKT_NODISCARD auto GetProbeVolumes( const scene::World &world ) -> eastl::vector<PlacedProbeVolume>;
}

#endif// MIKOTO_RENDERER_PROBE_VOLUMES_PROBE_VOLUME_SCENE_HH
