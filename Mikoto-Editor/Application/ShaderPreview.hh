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


#ifndef MIKOTO_APPLICATION_SHADER_PREVIEW_HH
#define MIKOTO_APPLICATION_SHADER_PREVIEW_HH

#include <entt/entt.hpp>

#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Material/PostProcessMaterial.hh>
#include <Material/ScreenEffect.hh>

#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/UserShaders/UserShader.hh>
#include <Renderer/UserShaders/UserShaderResources.hh>
#include <Renderer/UserShaders/UserShaderWorld.hh>

#include <Scene/SceneCamera.hh>
#include <Scene/World.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What of a shader the preview shows. */
    enum class ShaderPreviewKind : core::u8 {
        eEffect,  /**< a screen effect over a small scene */
        eDraw,    /**< what its vertex and pixel shader draw, in that scene */
        eCompute, /**< the texture its compute shader writes */
    };

    /** How the preview runs a shader. */
    struct ShaderPreviewSettings {
        ShaderPreviewKind mKind{ ShaderPreviewKind::eEffect };

        /** The compute shader's function. */
        eastl::string mEntryPoint{};

        // What is drawn: a sphere, or as many corners as a script would ask for.
        bool mDrawsMesh{};
        core::i32 mVertices{ 3 };
        core::i32 mInstances{ 1 };

        // The camera around the scene.
        core::f32 mYaw{ 35.0f };
        core::f32 mPitch{ 18.0f };
        core::f32 mDistance{ 6.0f };
    };

    /**
     * Runs a project's shader the way a game does, in a small world of its own. Buffers and textures that a script would
     * give the shader are made here, empty; where none of them is a texture, a compute shader has nothing to show.
     */
    class ShaderPreview final {
    public:
        ShaderPreview( renderer::rhi::IGpuDevice *device, EditorState &state );

        /** The scene seen through the material's effect. */
        MKT_NODISCARD auto RenderMaterial( const material::MaterialHandle &material, const ShaderPreviewSettings &settings, core::f32 timeStep, core::uint2 size )
            -> renderer::rhi::TextureHandle;

        /** The shader with @p values for its parameters. What keeps it from showing anything is in GetProblem. */
        MKT_NODISCARD auto RenderShader( const renderer::UserShaderHandle &shader, const material::ScreenEffectSettings &values, const ShaderPreviewSettings &settings,
            core::f32 timeStep, core::uint2 size ) -> renderer::rhi::TextureHandle;

        /** Starts over: buffers and textures are empty again. */
        auto Restart() -> void;

        MKT_NODISCARD auto GetProblem() const -> const eastl::string & { return mProblem; }

        ~ShaderPreview();

    private:
        // [Internal types]

        // What a script would give the shader, by parameter.
        struct Resource {
            eastl::string mName{};
            eastl::shared_ptr<renderer::UserBuffer> mBuffer{};
            eastl::shared_ptr<renderer::UserTexture> mTexture{};
        };

    private:
        // [Internal usage]
        auto CreateWorld( EditorState &state ) -> void;
        auto CreateResources( const shaders::ShaderParameterLayout &layout ) -> void;
        auto SetValues( const material::ScreenEffectSettings &values, const shaders::ShaderParameterLayout &layout ) -> void;

        auto Draw( const renderer::UserShaderHandle &shader, const ShaderPreviewSettings &settings ) -> void;
        auto Dispatch( const renderer::UserShaderHandle &shader, const ShaderPreviewSettings &settings ) -> void;

        // The pass that shows the texture of a compute shader.
        auto ShowPicture( const eastl::shared_ptr<renderer::UserTexture> &picture ) -> void;
        auto HidePicture() -> void;

        MKT_NODISCARD auto Render( const ShaderPreviewSettings &settings, core::f32 timeStep, core::uint2 size ) -> renderer::rhi::TextureHandle;

    private:
        eastl::unique_ptr<scene::World> mWorld{};
        eastl::unique_ptr<renderer::ISceneRenderer> mRenderer{};
        scene::SceneCamera mCamera{};
        core::f64 mTime{};

        entt::entity mEffect{ entt::null };
        core::Ref<material::PostProcessMaterial> mPlain{};
        core::Ref<material::PostProcessMaterial> mShown{};

        // Of the shader that is shown.
        renderer::UserShaderHandle mShader{};
        core::u32 mRevision{};
        renderer::UserShaderParameters mParameters{};
        eastl::vector<Resource> mResources{};
        eastl::shared_ptr<renderer::UserMesh> mMesh{};
        eastl::shared_ptr<renderer::UserPass> mPicturePass{};
        eastl::string mProblem{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_SHADER_PREVIEW_HH
