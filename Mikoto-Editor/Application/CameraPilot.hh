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

#ifndef MIKOTO_EDITOR_APPLICATION_CAMERA_PILOT_HH
#define MIKOTO_EDITOR_APPLICATION_CAMERA_PILOT_HH

#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Scene/Camera.hh>

namespace mikoto::scene {
    class Actor;
    class World;
}// namespace mikoto::scene

namespace mikoto::editor {

    struct EditorState;

    /** Shows the viewport through a camera of the scene. Flying around moves that camera, and whatever else
     * moves it, such as a sequence, moves the view. Stopping brings back the view from before. */
    class CameraPilot final {
    public:
        auto Start( EditorState &state, const scene::Actor &camera ) -> void;
        auto Stop( EditorState &state ) -> void;

        /** Once a frame, after the viewport's camera has moved. */
        auto Update( EditorState &state ) -> void;

        /** The camera it looks through; 0 for none. */
        MKT_NODISCARD auto GetCamera() const -> core::u64;

    private:
        // [Internal types]
        /** A place in the world, not relative to its moving origin. */
        struct View {
            core::double3 mPosition{};
            core::float3 mDirection{ 0.0f, 0.0f, -1.0f };
        };

        struct Lens {
            core::f32 mFieldOfView{};
            core::f32 mNear{};
            core::f32 mFar{};
            core::f32 mHeight{};
            scene::ProjectionType mProjection{};
        };

    private:
        // [Internal usage]
        auto Forget() -> void;
        auto Move( EditorState &state, const scene::Actor &camera, const View &view ) -> void;
        auto FinishFlight( EditorState &state ) -> void;

        MKT_NODISCARD static auto GetView( const EditorState &state ) -> View;
        MKT_NODISCARD static auto GetView( const scene::World &world, const scene::Actor &camera ) -> View;
        MKT_NODISCARD static auto GetLens( const scene::Camera &camera ) -> Lens;
        MKT_NODISCARD static auto Differs( const View &left, const View &right ) -> bool;

        static auto SetView( EditorState &state, const View &view ) -> void;
        static auto SetLens( EditorState &state, const Lens &lens ) -> void;

    private:
        core::u64 mCamera{};
        const scene::World *mWorld{};
        /** What the viewport was given last: another view there means that someone flew. */
        View mShown{};

        View mViewBefore{};
        Lens mLensBefore{};

        /** Where the camera was before the flight that is under way, relative to its parent. */
        eastl::optional<core::float4x4> mFlightStart{};
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_CAMERA_PILOT_HH
