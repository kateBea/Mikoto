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

#ifndef MIKOTO_SCENE_COMPONENTS_REFLECTION_PROBE_COMPONENT_HH
#define MIKOTO_SCENE_COMPONENTS_REFLECTION_PROBE_COMPONENT_HH

// Reflection probes: a cubemap of the scene captured from a point, prefiltered by roughness, that
// glossy surfaces inside its influence volume reflect instead of the sky ( renderer/ReflectionProbeWorld,
// shaders/base/ReflectionProbe_Helpers ). The reflected ray is projected onto the probe's proxy shape
// ( box or sphere ) for parallax, after Lagarde and Zanuttini, "Local Image-based Lighting With
// Parallax-corrected Cubemaps" ( SIGGRAPH 2012 ). The proxy and the influence volume are separate,
// as in Unity HDRP: the proxy follows the room's walls, the influence says which pixels use it.

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {

    /** The volume whose reflections a probe gives. */
    enum class ReflectionProbeShape : core::u32 {
        eBox,
        eSphere,
        eCount,
    };

    /** Whether a probe is captured in the editor or while the game runs. */
    enum class ReflectionProbeMode : core::u32 {
        eBaked,   /**< baked to a file beside the scene; captured when its scene opens without one */
        eRealtime, /**< captured at runtime, when its refresh mode says */
        eCount,
    };

    /** When a realtime probe captures again. */
    enum class ReflectionProbeRefresh : core::u32 {
        eOnLoad,    /**< once, when the scene starts */
        eEveryFrame, /**< continuously, spread over frames as its time slicing says */
        eViaScript, /**< when ReflectionProbe.Capture() asks */
        eCount,
    };

    /** How a Realtime probe spreads one capture over frames ( after Unity's ReflectionProbeTimeSlicingMode ). */
    enum class ReflectionProbeTimeSlicing : core::u32 {
        eIndividualFaces, /**< a face per frame; the cube updates once all six are in ( the cheapest ) */
        eRefilterEachFace, /**< a face per frame; the cube is refiltered and updated after every face */
        eNoTimeSlicing,   /**< all six faces and the filter in one frame ( six scene renders ) */
        eCount,
    };

    /** The size of a probe's faces. */
    enum class ReflectionProbeResolution : core::u32 {
        e128,
        e256,
        e512,
        eCount,
    };

    /** The cube face size of @p resolution, in pixels. */
    MKT_NODISCARD auto GetReflectionProbeFaceSize( ReflectionProbeResolution resolution ) -> core::u32;

    inline constexpr core::f32 kReflectionProbeMinSize{ 0.01f };

    /** Captures its surroundings for the reflections of what is near it. */
    struct ReflectionProbeComponent {
        ReflectionProbeShape mShape{ ReflectionProbeShape::eBox };

        /** Sizes in the actor's local space ( its scale applies ). A box uses the extents, a sphere the radius. */
        core::float3 mProxySize{ 10.0f, 4.0f, 10.0f };
        core::f32 mProxyRadius{ 5.0f };
        core::float3 mInfluenceSize{ 10.0f, 4.0f, 10.0f };
        core::f32 mInfluenceRadius{ 5.0f };

        /** The influence fades out over this distance inside its edges, in metres. */
        core::f32 mBlendDistance{ 1.0f };

        /** Where the cube is captured, from the actor's origin in its local space. */
        core::float3 mCaptureOffset{};
        core::f32 mNearPlane{ 0.05f };
        core::f32 mFarPlane{ 1000.0f };
        ReflectionProbeResolution mResolution{ ReflectionProbeResolution::e256 };

        core::f32 mIntensity{ 1.0f };

        /** The part of the sky's light that reaches the influence volume, where nothing measures it: a room lets in little. */
        core::f32 mSkyVisibility{ 1.0f };

        /** Higher priority wins where probes overlap; equal priorities favour the smaller volume. */
        core::i32 mPriority{};

        /** Off, the cube is treated as infinitely far like the sky ( large outdoor probes ). */
        bool mBoxProjection{ true };

        ReflectionProbeMode mMode{ ReflectionProbeMode::eBaked };
        ReflectionProbeRefresh mRefresh{ ReflectionProbeRefresh::eOnLoad };
        ReflectionProbeTimeSlicing mTimeSlicing{ ReflectionProbeTimeSlicing::eIndividualFaces };

        /**
         * Runtime only: each Capture() call bumps it; the capture system recaptures when it differs
         * from the count it last served.
         */
        core::u32 mCaptureRequests{};

        /** Runtime only, the same for bakes: a capture that is also saved to the probe's file. */
        core::u32 mBakeRequests{};

        /** Asks for a capture, whatever the mode ( scripts, the editor's Capture button ). */
        auto RequestCapture() -> void { ++mCaptureRequests; }

        /** Asks for a capture that is saved beside the scene ( baked probes ). */
        auto RequestBake() -> void { ++mBakeRequests; }

        /** Clamps sizes, planes and enums to valid values. */
        auto Sanitize() -> void;

        MKT_NODISCARD auto operator==( const ReflectionProbeComponent & ) const -> bool = default;
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_REFLECTION_PROBE_COMPONENT_HH
