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

#ifndef MIKOTO_SCENE_SYSTEMS_REFLECTION_PROBE_SYSTEM_HH
#define MIKOTO_SCENE_SYSTEMS_REFLECTION_PROBE_SYSTEM_HH

#include <EASTL/array.h>
#include <EASTL/deque.h>
#include <EASTL/optional.h>


#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/ReflectionProbes/ReflectionProbeWorld.hh>

#include <Scene/Components/ReflectionProbeComponent.hh>
#include <Scene/SceneCamera.hh>
#include <Scene/WorldSystem.hh>

namespace mikoto::renderer {
    class ISceneRenderer;
}

namespace mikoto::scene {

    /**
     * Captures the world's reflection probes with the full scene renderer and hands each face to the
     * world's ReflectionProbeWorld. Probes wait in a queue and one is captured at a time: a face per
     * update, or all six in one update for probes without time slicing ( ReflectionProbeTimeSlicing ).
     * The world's capture views ( WorldRenderState::GetReflectionCaptureViews ) are one per face size
     * and face slot: a view records once per frame, so the six faces of one update take six. Each
     * face is copied into its slot's target, which the world graph reads.
     *
     * When a probe is captured ( ReflectionProbeMode, ReflectionProbeRefresh ):
     *  - every probe, the first time this world sees it, and after Capture() requests;
     *  - except baked probes with a file made for their settings, which are read from it;
     *  - while editing, after its capture point, planes or resolution change;
     *  - Every frame probes, again as soon as their capture finishes.
     *
     * A bake is a capture whose cube is saved to `<scene>.probes/<actor id>.ktx2`, stamped with the
     * settings it was made with ( renderer::ReflectionProbeBakeFile ).
     */
    class ReflectionProbeSystem final : public WorldSystem {
    public:
        ReflectionProbeSystem();

        auto Detach( World &world ) -> void override;
        auto Update( WorldFrame &frame ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> WorldPhase override;

        ~ReflectionProbeSystem() override;

    private:
        // [Internal types]

        // What a capture depends on; a change while editing recaptures.
        struct CaptureKey {
            core::float3 mPosition{};
            core::f32 mNearPlane{};
            core::f32 mFarPlane{};
            ReflectionProbeResolution mResolution{};

            MKT_NODISCARD auto operator==( const CaptureKey & ) const -> bool = default;
        };

        struct ProbeState {
            eastl::optional<CaptureKey> mCaptured{};// what the last queued capture used
            core::u32 mRequests{};                  // ReflectionProbeComponent::mCaptureRequests served
            core::u32 mBakeRequests{};
            bool mBake{};                           // save the next capture
            eastl::optional<CaptureKey> mChecked{}; // its file was looked for with these settings
            bool mQueued{};
        };

        // How a probe is captured, from its mode ( Unity's model ): a baked probe holds the scene as
        // built, so only actors marked Static, a face per update; a realtime one everything, sliced
        // as its time slicing says.
        struct CaptureSettings {
            ReflectionProbeTimeSlicing mTimeSlicing{};
            bool mStaticOnly{};
        };

        struct CaptureJob {
            core::u64 mProbe{};
            core::u32 mFace{};
            CaptureKey mKey{};
            CaptureSettings mSettings{};
            eastl::optional<renderer::ReflectionProbeBakeFile> mBake{};
        };

    private:
        // [Internal usage]
        auto Queue( core::u64 probe ) -> void;
        auto CaptureFace( World &world, const CaptureJob &job, core::u32 slot ) -> bool;

        /** Reads a baked probe's file. False when the probe has to be captured. */
        auto LoadBake( World &world, core::u64 probe, const CaptureKey &key ) -> bool;

        MKT_NODISCARD static auto GetBakeFile( const World &world, core::u64 probe, const CaptureKey &key ) -> renderer::ReflectionProbeBakeFile;

        // The world's capture view for a face size and slot, if it hasn't rendered this frame yet.
        MKT_NODISCARD auto GetRenderer( World &world, ReflectionProbeResolution resolution, core::u32 slot ) -> renderer::ISceneRenderer *;

    private:
        eastl::deque<core::u64> mQueue{};
        eastl::optional<CaptureJob> mJob{};
        ankerl::unordered_dense::map<core::u64, ProbeState> mProbes{};

        // Each slot's face camera; its view borrows it until its next capture.
        // Default-initialized: SceneCamera's default constructor is explicit, which `{}` can't call.
        eastl::array<SceneCamera, renderer::kReflectionProbeFaceCount> mCameras;
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_SYSTEMS_REFLECTION_PROBE_SYSTEM_HH
