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

#ifndef MIKOTO_SCENE_CAMERA_SHAKE_HH
#define MIKOTO_SCENE_CAMERA_SHAKE_HH

#include <EASTL/array.h>
#include <EASTL/functional.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {

    class Camera;

    /** How a shake layer moves the camera ( Unreal's camera shake patterns ). */
    enum class CameraShakePattern : core::u32 {
        ePerlinNoise, /**< random but smooth: rumbles, explosions, impacts */
        eWave,       /**< a steady sine: a rocking boat, a dreamy drift */
        eKeyframes,  /**< a hand-made motion, keyed in time */
        eCount
    };

    inline constexpr core::u32 kCameraShakeAxes{ 3 };

    /** One axis of a noise or wave layer: how far it swings and how often. */
    struct CameraShakeChannel {
        core::f32 mAmplitude{};
        core::f32 mFrequency{ 10.0f }; /**< per second: Perlin's random points, the wave's cycles */

        auto operator==( const CameraShakeChannel &other ) const -> bool = default;
    };

    /** A key of a Keyframes layer, in the camera's own space. */
    struct CameraShakeKey {
        core::f32 mTime{};       /**< seconds from the start */
        core::float3 mLocation{}; /**< metres along the camera's right, up and back */
        core::float3 mRotation{}; /**< degrees: pitch, yaw, roll */
        core::f32 mFieldOfView{}; /**< degrees added */

        auto operator==( const CameraShakeKey &other ) const -> bool = default;
    };

    /**
     * One layer of a shake. Location moves the camera along its own right, up and back axes in
     * metres; rotation turns it about them in degrees ( pitch, yaw and roll, which tilts the
     * horizon ); field of view widens it in degrees. Perlin noise and Wave use the channels,
     * Keyframes its keys, played in time order and looped when the shake outlasts them.
     */
    struct CameraShakeLayer {
        CameraShakePattern mPattern{ CameraShakePattern::ePerlinNoise };
        eastl::array<CameraShakeChannel, kCameraShakeAxes> mLocation{};
        eastl::array<CameraShakeChannel, kCameraShakeAxes> mRotation{};
        CameraShakeChannel mFieldOfView{};
        eastl::vector<CameraShakeKey> mKeys{};

        auto operator==( const CameraShakeLayer &other ) const -> bool = default;
    };

    /**
     * A camera shake ( Unreal's Camera Shake ): its layers add together ( the Composite pattern ),
     * faded in over BlendIn and out over BlendOut seconds. A shake moves only the view; the camera
     * actor stays where its transform, a spring arm or a script put it.
     */
    struct CameraShake {
        eastl::vector<CameraShakeLayer> mLayers{};
        core::f32 mDuration{ 1.0f }; /**< seconds; 0 shakes until stopped */
        core::f32 mBlendIn{ 0.1f };
        core::f32 mBlendOut{ 0.2f };

        auto operator==( const CameraShake &other ) const -> bool = default;

        /** Keeps times and frequencies non-negative and each layer's keys in time order. */
        auto Sanitize() -> void;
    };

    /** What shakes add to a camera's view, in the camera's own space. */
    struct CameraShakeOffset {
        core::float3 mLocation{}; /**< metres: right, up, back */
        core::float3 mRotation{}; /**< degrees: pitch, yaw, roll */
        core::f32 mFieldOfView{}; /**< degrees */

        auto operator+=( const CameraShakeOffset &other ) -> CameraShakeOffset &;
        MKT_NODISCARD auto operator*( core::f32 scale ) const -> CameraShakeOffset;
        MKT_NODISCARD auto IsZero() const -> bool;
    };

    /** A short jolt: one Perlin layer, mostly rotation. New sources and scripts' CameraShake.Play start from it. */
    MKT_NODISCARD auto MakeDefaultCameraShake() -> CameraShake;

    /** The shake @p time seconds after it started, faded in and out; @p seed picks its noise and wave phases. */
    MKT_NODISCARD auto EvaluateCameraShake( const CameraShake &shake, core::f64 time, core::u32 seed ) -> CameraShakeOffset;

    /** A rigid camera pose moved and turned by @p offset in its own space. */
    MKT_NODISCARD auto ApplyCameraShake( const core::float4x4 &pose, const CameraShakeOffset &offset ) -> core::float4x4;

    /** Gives a game view's @p camera the render pose @p pose shaken by @p offset, and widens a
     * perspective camera's field of view by the offset's. */
    auto ApplyCameraShake( Camera &camera, const core::float4x4 &pose, const CameraShakeOffset &offset ) -> void;

    /**
     * The shakes playing in one world and their sum for its main camera, as Unreal's camera manager
     * keeps them. A shake started from a source carries the source's actor id, so the source can
     * stop it and the world can fade it with the camera's distance.
     */
    class CameraShakePlayer {
    public:
        /** How strongly a source's shakes reach the camera this frame, 0 to 1. */
        using Attenuation = eastl::function<core::f32( core::u64 source )>;

        /** Starts @p shake at the next update, scaled by @p scale; @p source is 0 for shakes of no source. */
        auto Play( const CameraShake &shake, core::f32 scale, core::u64 source = 0 ) -> void;

        /** Fades @p source's shakes out over their blend out, or ends them now. */
        auto Stop( core::u64 source, bool immediately ) -> void;
        auto StopAll( bool immediately ) -> void;

        /** Advances to @p now ( gameplay seconds ), drops finished shakes and sums the rest. */
        auto Update( core::f64 now, const Attenuation &attenuation ) -> void;

        auto Clear() -> void;

        MKT_NODISCARD auto GetCount() const -> core::usize;
        MKT_NODISCARD auto IsPlaying( core::u64 source ) const -> bool;

        MKT_NODISCARD auto GetOffset() const -> const CameraShakeOffset &;

    private:
        // [Internal types]
        struct Instance {
            CameraShake mShake{};
            core::f32 mScale{ 1.0f };

            core::u64 mSource{};
            core::u32 mSeed{};

            core::f64 mStart{ -1.0 };      // set at the first update after Play
            core::f64 mStopAt{ -1.0 };     // when a fading stop ends it; negative while not stopping
            bool mStopRequested{};
        };

    private:
        eastl::vector<Instance> mInstances{};
        CameraShakeOffset mOffset{};
        core::u32 mNextSeed{ 1 };
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_CAMERA_SHAKE_HH
