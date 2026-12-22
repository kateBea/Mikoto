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

#ifndef MIKOTO_EDITOR_APPLICATION_STARTER_WORLD_HH
#define MIKOTO_EDITOR_APPLICATION_STARTER_WORLD_HH

#include <EASTL/unique_ptr.h>

#include <Assets/AssetModel.hh>
#include <Material/VolumeMaterial.hh>
#include <Renderer/Core/SceneRenderer.hh>
#include <Scene/SceneCamera.hh>
#include <Scene/World.hh>

namespace mikoto::editor {

    /** The scene a new project starts with, chosen in New Project's template dropdown. */
    enum class StarterTemplate : core::u8 {
        ePlayground,// the checkerboard arena: character, physics cubes, clouds
        eSunlitCube,// one cube on a ground, under the sun and the atmosphere
        eCount,
    };

    inline constexpr core::usize kStarterTemplateCount{ static_cast<core::usize>( StarterTemplate::eCount ) };

    /** The template's localization keys: its name, a description and what it contains ( may be empty ). */
    struct StarterTemplateText {
        core::cstr mName{};
        core::cstr mDescription{};
        core::cstr mContents{};
    };

    MKT_NODISCARD auto GetStarterTemplateText( StarterTemplate type ) -> StarterTemplateText;

    struct StarterWorldResources {
        StarterTemplate mTemplate{ StarterTemplate::ePlayground };
        asset::ModelHandle mCube{};
        /** The cubes' Lua behaviour and the C# project of the character's behaviour. */
        filesystem::Path mCubeController{};
        filesystem::Path mCharacterProject{};
        material::VolumeMaterialHandle mCloudMaterial{};
    };

    /** Loads the starter sky, preserving an existing project-owned material.
     * @param destination Optional project asset path; empty performs a read-only template load.
     * @return Owned cloud material for the new world or its preview.
     */
    MKT_NODISCARD auto GetStarterCloudMaterial( const filesystem::Path &destination = {} ) -> material::VolumeMaterialHandle;

    /** Populates the resources' template. Empty controller paths omit scripts for previews; the sunlit
     * cube needs only the cube. */
    auto PopulateStarterWorld( scene::World &world, const StarterWorldResources &resources ) -> void;

    /** Sets the template's overview pose, clip planes and look ( exposure ) without enabling camera input. */
    auto SetStarterWorldCamera( scene::SceneCamera &camera, StarterTemplate type ) -> void;

    /** Lazy editor-only image of the same world created by New Project. */
    class StarterWorldPreview final {
    public:
        /** Renders the template without creating a project or writing assets.
         * @param device Borrowed device that outlives this preview.
         * @param cube Resident built-in cube prefab.
         * @return Retained GPU image owned by this preview's renderer.
         */
        MKT_NODISCARD auto GetImage( renderer::rhi::IGpuDevice *device, asset::ModelHandle cube, StarterTemplate type ) -> renderer::rhi::TextureHandle;

        ~StarterWorldPreview();

    private:
        scene::WorldHandle mWorld{};
        scene::SceneCamera mCamera{};
        eastl::unique_ptr<renderer::ISceneRenderer> mRenderer{};
    };
}

#endif// MIKOTO_EDITOR_APPLICATION_STARTER_WORLD_HH
