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

#ifndef MIKOTO_APPLICATION_MATERIAL_WORLD_PREVIEW_HH
#define MIKOTO_APPLICATION_MATERIAL_WORLD_PREVIEW_HH

#include <Assets/AssetFont.hh>
#include <Material/Material.hh>
#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/Core/ThumbnailRenderer.hh>
#include <Scene/World.hh>
#include <Scene/SceneCamera.hh>

namespace mikoto::editor {
    /** Lazy editor-owned view using the actual terrain, text and volume render paths. */
    class MaterialWorldPreview final {
    public:
        explicit MaterialWorldPreview( renderer::rhi::IGpuDevice* device );

        /** Renders the selected material in a small isolated world.
         * @return The current GPU image, or an empty reference while its font loads.
         */
        MKT_NODISCARD auto Render( material::MaterialHandle material,
            const renderer::ThumbnailPreviewSettings& settings, core::f32 timeStep,
            core::u32 width, core::u32 height ) -> renderer::rhi::TextureHandle;

        ~MaterialWorldPreview();

    private:
        // A small world of its own, drawn by its own renderer.
        eastl::unique_ptr<scene::World> mWorld{};
        eastl::unique_ptr<renderer::ISceneRenderer> mRenderer{};
        scene::SceneCamera mCamera{};

        material::MaterialHandle mMaterial{};
        asset::AssetHandle<asset::Font> mFont{};

        // Actors of the preview scene.
        entt::entity mSubject{ entt::null };
        entt::entity mLight{ entt::null };
    };
}

#endif// MIKOTO_APPLICATION_MATERIAL_WORLD_PREVIEW_HH
