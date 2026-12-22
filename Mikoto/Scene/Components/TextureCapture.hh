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

#include <Material/SurfaceMaterial.hh>

#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/Rhi/Texture.hh>

#include <Scene/Components/RenderingComponents.hh>
#include <Scene/SceneCamera.hh>

namespace mikoto::scene {

    class World;

    /**
     * What a TextureRenderComponent shows: its own view of the world and the material that carries it.
     * Runtime state, a component of its own on the same entity ( as in AudioRuntime.hh ), made and
     * updated by CaptureSystem while the component has a camera.
     */
    class TextureCapture final {
    public:
        /** Prepares the stable rendering material before any capture extracts the world.
         * @param source Authored material to clone; the asset itself remains unchanged. */
        auto PrepareMaterial( const TextureRenderComponent &component, const material::MaterialHandle &source ) -> void;

        /** Draws the camera's view when it is due. */
        auto Update( World &scene, const TextureRenderComponent &component, const CameraComponent &camera, const core::float4x4 &cameraWorld,
            const material::MaterialHandle &source, core::f32 timeStep ) -> void;

        /** The canonical capture material, independent of the current view; empty without one. */
        MKT_NODISCARD auto GetMaterial() const -> material::MaterialHandle;

        /** The material visible in the view being rendered; empty in the capture's own view, which
         * shows the authored one. */
        MKT_NODISCARD auto GetViewMaterial() const -> material::MaterialHandle;

        /** Changes with every picture. */
        MKT_NODISCARD auto GetTextureRevision() const -> core::u64;

    private:
        SceneCamera mCamera{};
        eastl::unique_ptr<renderer::ISceneRenderer> mRenderer{};
        renderer::rhi::TextureHandle mTexture{};
        core::u64 mTextureRevision{};

        // The authored material, and the clone that shows the picture.
        material::MaterialHandle mSource{};
        core::u64 mSourceRevision{};
        material::SurfaceMaterialHandle mMaterial{};
        TextureRenderOutput mOutput{ TextureRenderOutput::eBaseColor };

        core::f64 mElapsed{};
        core::u64 mRevision{};// the component's, when it was last drawn
        bool mDirty{ true };
        bool mCapturing{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_TEXTURE_CAPTURE_HH
