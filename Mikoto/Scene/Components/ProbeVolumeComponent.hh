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

#ifndef MIKOTO_SCENE_COMPONENTS_PROBE_VOLUME_COMPONENT_HH
#define MIKOTO_SCENE_COMPONENTS_PROBE_VOLUME_COMPONENT_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {

    inline constexpr core::f32 kProbeVolumeMinSize{ 0.5f };
    inline constexpr core::f32 kProbeVolumeMinSpacing{ 0.1f };
    inline constexpr core::u32 kProbeVolumeMaxLevels{ 4 };

    /**
     * A box whose bounced light is baked into probes: a closed room is then lit by what reaches it and not by the
     * sky, on every device. What moves is lit by the probes, but doesn't change them.
     *
     * A bake is saved to `<scene>.probes/<actor id>.mktprobes` ( ProbeVolumeSystem ).
     */
    struct ProbeVolumeComponent {
        /** In the actor's local space ( its scale applies ), around its origin. */
        core::float3 mSize{ 20.0f, 6.0f, 20.0f };

        /** Metres between probes next to things. */
        core::f32 mSpacing{ 1.0f };
        /** Farther away probes stand three times as far apart, and again with each level more. */
        core::u32 mLevels{ 3 };

        /** The light fades into what is outside over this distance inside of the edges, in metres. */
        core::f32 mBlendDistance{ 0.5f };

        /** Runtime only: each RequestBake() raises it, and the system bakes when it differs from what it last served. */
        core::u32 mBakeRequests{};

        auto RequestBake() -> void { ++mBakeRequests; }

        auto Sanitize() -> void;

        MKT_NODISCARD auto operator==( const ProbeVolumeComponent & ) const -> bool = default;
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_PROBE_VOLUME_COMPONENT_HH
