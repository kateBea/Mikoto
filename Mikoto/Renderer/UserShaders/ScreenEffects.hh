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

#ifndef MIKOTO_RENDERER_USER_SHADERS_SCREEN_EFFECTS_HH
#define MIKOTO_RENDERER_USER_SHADERS_SCREEN_EFFECTS_HH

#include <EASTL/hash_map.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Assets/AssetTexture.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Material/PostProcessMaterial.hh>

#include <Renderer/UserShaders/UserShader.hh>
#include <Renderer/UserShaders/UserShaderResources.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::renderer {

    /** One effect of one material, with the values the material has for it. */
    struct ScreenEffect {
        UserShaderHandle mShader{};
        const shaders::ShaderParameterLayout *mLayout{}; /**< of the version that runs */
        UserShaderParameters mValues{};
        const material::PostProcessMaterial *mMaterial{};
        core::f32 mWeight{ 1.0f };
    };

    /** What to tell the person whose values don't fit the effect ( UserCallMemory::Pack ). */
    MKT_NODISCARD auto DescribeEffectProblem( const ScreenEffect &effect, const eastl::string &problem ) -> eastl::string;

    /** Finds the project's screen effects that a view shows. */
    class ScreenEffects final {
    public:
        /** Said once, however often it comes back. */
        auto ReportOnce( const eastl::string &message ) -> void;

        /** Those of a stage: the scene's materials first, then those of the volumes the camera is in, as the engine's own adjustments. */
        MKT_NODISCARD auto Collect( const scene::World *world, const scene::Camera *camera, material::PostProcessStage stage ) -> eastl::vector<ScreenEffect>;

        /** Whether a world has any, seen or not. */
        MKT_NODISCARD static auto HasAny( const scene::World &world ) -> bool;

    private:
        // [Internal usage]
        auto Add( const material::PostProcessMaterial &material, core::f32 weight, eastl::vector<ScreenEffect> &effects ) -> void;
        MKT_NODISCARD auto LoadTexture( const filesystem::Path &path ) -> rhi::TextureHandle;

    private:
        eastl::vector<eastl::string> mReported{};
        eastl::hash_map<eastl::string, asset::AssetHandle<asset::Texture>> mTextures{};// by file
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_USER_SHADERS_SCREEN_EFFECTS_HH
