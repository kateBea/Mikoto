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

#ifndef MIKOTO_RENDERER_PROBE_VOLUMES_PROBE_VOLUME_WORLD_HH
#define MIKOTO_RENDERER_PROBE_VOLUMES_PROBE_VOLUME_WORLD_HH

#include <EASTL/deque.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/WorldRenderExtension.hh>
#include <Renderer/ProbeVolumes/ProbeVolumeBake.hh>

namespace mikoto::renderer {
    class WorldRenderState;

    /** Where a volume's light comes from. */
    enum class ProbeVolumeState : core::u8 {
        eMissing,  /**< never baked: the sky lights what is in it */
        eOutOfDate, /**< baked for another place or size, and not used */
        eBaking,
        eSaved,
    };

    /** What a bake needs to know. */
    struct ProbeVolumeBakeRequest {
        core::u64 mVolume{}; /**< the actor's ID */
        ProbeVolumeDescription mDescription{};
        ProbeVolumeFile mFile{};
        ProbeLayout mLayout{};
    };

    /** A bake under way ( RayTracingModule traces it ). */
    struct ProbeVolumeBake {
        ProbeVolumeBakeRequest mRequest{};
        eastl::vector<core::float4> mPositions{}; /**< in the world */
        core::u32 mNextProbe{};
        core::u32 mRays{}; /**< each probe before mNextProbe has sent more than this */
        const void *mTracer{}; /**< the one view that traces it */

        /** From 0 to 1. */
        MKT_NODISCARD auto GetProgress() const -> core::f32;
        MKT_NODISCARD auto IsTraced() const -> bool;
    };

    /** Rays each probe sends out, and how many of them in one frame. */
    inline constexpr core::u32 kProbeRays{ 512 };
    inline constexpr core::u32 kProbeRaysPerFrame{ 8 };

    /**
     * A world's baked light: the textures of its volumes, shared by every view, and the bakes that make them.
     * Used on the main thread only. One bake runs at a time; the view that traces it hands over what it found,
     * and a worker writes the file.
     */
    class ProbeVolumeWorld final : public IWorldRenderExtension {
    public:
        static constexpr char kExtensionKey{};

        /** A baked volume, ready for shading. */
        struct Volume {
            BakedProbeVolume mBaked{}; /**< without its texels */
            ProbeVolumeTextures mTextures{};
            asset::UploadPoint mUpload{};
        };

        explicit ProbeVolumeWorld( WorldRenderState &state );

        /** @return False without a file, or when it was baked with other settings. */
        auto Load( core::u64 volume, const ProbeVolumeFile &file ) -> bool;

        /** Queues a bake. */
        auto Bake( ProbeVolumeBakeRequest request ) -> void;
        /** What every probe of the bake under way found. */
        auto FinishBake( eastl::span<const ProbeBakeSum> sums ) -> void;

        auto SetState( core::u64 volume, ProbeVolumeState state ) -> void;

        /** Forgets volumes that are not among these. */
        auto Retain( eastl::span<const core::u64> volumes ) -> void;

        /** The bake under way, or null. */
        MKT_NODISCARD auto GetBake() -> ProbeVolumeBake *;
        MKT_NODISCARD auto GetState( core::u64 volume ) const -> ProbeVolumeState;
        /** Null while a volume has no light, or its textures are still on their way: fog reads them on the compute queue. */
        MKT_NODISCARD auto Find( core::u64 volume ) const -> const Volume *;

        ~ProbeVolumeWorld() override = default;

    private:
        auto Publish( core::u64 volume, BakedProbeVolume baked ) -> void;

    private:
        ankerl::unordered_dense::map<core::u64, Volume> mVolumes{};
        ankerl::unordered_dense::map<core::u64, ProbeVolumeState> mStates{};
        eastl::deque<ProbeVolumeBake> mBakes{};

        /** Workers ask it whether this is still there. */
        eastl::shared_ptr<bool> mAlive{ eastl::make_shared<bool>( true ) };
    };
}

#endif// MIKOTO_RENDERER_PROBE_VOLUMES_PROBE_VOLUME_WORLD_HH
