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

#ifndef MIKOTO_SCENE_COMPONENTS_TEXTURE_CAPTURE_HH
#define MIKOTO_SCENE_COMPONENTS_TEXTURE_CAPTURE_HH

#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <MediaPlayer/Video/ScreenPicture.hh>

#include <Renderer/Core/SceneRenderer.hh>

#include <Scene/Components/RenderingComponents.hh>
#include <Scene/Components/ScreenContent.hh>
#include <Scene/SceneCamera.hh>

namespace mikoto::scene {

    class World;

    /**
     * What a TextureRenderComponent shows: its own view of the world, as the picture of a screen.
     * Runtime state, a component of its own on the same entity ( as in AudioRuntime.hh ), made and
     * updated by CaptureSystem while the component has a camera.
     */
    class TextureCapture final {
    public:
        /** Draws the camera's view when it is due. The screen itself shows in it with its last
         * picture, as in front of a real camera. */
        auto Update( World &scene, const TextureRenderComponent &component, const CameraComponent &camera, const core::float4x4 &cameraWorld,
            core::f32 timeStep ) -> void;

        /** The video material, following the component's file once it was updated. */
        MKT_NODISCARD auto GetMaterial() -> ScreenMaterial &;
        MKT_NODISCARD auto GetMaterial() const -> const ScreenMaterial &;

        /** Empty until the first view. */
        MKT_NODISCARD auto GetPicture() const -> const mediaplayer::ScreenPictureHandle &;

        /** Whether its own view is being drawn, so the picture's frame is being written. */
        MKT_NODISCARD auto IsDrawing() const -> bool;

    private:
        SceneCamera mCamera{};
        eastl::unique_ptr<renderer::ISceneRenderer> mRenderer{};

        ScreenMaterial mMaterial{};
        mediaplayer::ScreenPictureHandle mPicture{};
        core::u64 mFrameCount{};

        core::f64 mElapsed{};
        core::u64 mRevision{ ~core::u64{} };// the component's, when it was last drawn
        bool mDrawing{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_TEXTURE_CAPTURE_HH
