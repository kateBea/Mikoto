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

#ifndef MIKOTO_RENDERER_CORE_CAMERA_FOCUS_HH
#define MIKOTO_RENDERER_CORE_CAMERA_FOCUS_HH

#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/Camera.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::renderer {

    /**
     * How far in front of a camera the actor it focuses on is, along the view axis, in meters.
     * Nothing without such an actor or joint, or when it is behind the camera.
     */
    MKT_NODISCARD auto GetActorFocusDistance( const scene::World &world, const scene::Camera &camera ) -> eastl::optional<core::f32>;

    /**
     * One view's focus distance ( scene::CameraFocus ): what the camera asks for, reached the way a
     * lens reaches it. The change is even in 1 / distance, so near and far pulls look alike.
     */
    class CameraFocusTracker final {
    public:
        /**
         * Moves on to this frame.
         * @param world Holds the actor in focus; may be null.
         * @param camera The view's camera; null forgets the focus.
         * @param measured What the view shows at the camera's focus point ( FocusMeterModule ), in
         * meters; nothing where that is the sky.
         * @param time Seconds, on any clock that only goes forward.
         */
        auto Update( const scene::World *world, const scene::Camera *camera, eastl::optional<core::f32> measured, core::f64 time ) -> void;

        /** The distance in focus now, in meters. */
        MKT_NODISCARD auto GetDistance() const -> core::f32;

    private:
        // [Internal usage]
        MKT_NODISCARD static auto FindDistance( const scene::World *world, const scene::Camera &camera, eastl::optional<core::f32> measured ) -> eastl::optional<core::f32>;

    private:
        const scene::Camera *mCamera{};
        scene::CameraFocusMode mMode{};

        core::f32 mDistance{ scene::DepthOfFieldSettings{}.mFocusDistance };
        core::f32 mTarget{ scene::DepthOfFieldSettings{}.mFocusDistance };
        core::f32 mWait{}; /**< seconds a new distance has lasted */
        core::f64 mTime{};
        bool mHasTarget{};
    };
}

#endif// MIKOTO_RENDERER_CORE_CAMERA_FOCUS_HH
