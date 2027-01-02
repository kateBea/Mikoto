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

#include <Graphics/Core/SceneRenderer.hh>
#include <Graphics/Modules/Surfaces/UserShaderWorld.hh>

#include <Rhi/GpuDevice.hh>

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
     * What a shader can show, now that it is compiled. What @p settings and @p effect name stays, as long as the shader
     * still has it.
     * @returns False when it has nothing to show.
     */
    MKT_NODISCARD auto ChooseShaderPreview( const shaders::ShaderReflection &reflection, ShaderPreviewSettings &settings, eastl::string &effect ) -> bool;

    /**
     * Runs a project's shader the way a game does, in a small world of its own. Buffers and textures that a script would
     * give the shader are made here, empty; where none of them is a texture, a compute shader has nothing to show. The
     * first image it reads that nobody has chosen is what it wrote the frame before, so that simulations run.
     */
    class ShaderPreview final {
    public:
        /** The size and the shape of its picture, whatever size is asked for. */
        static constexpr core::uint2 kSize{ 1280, 720 };

        /** @param flags SceneRendererFlagsBits::EnableCaptures for SavePicture. */
        ShaderPreview( rhi::IGpuDevice *device, EditorState &state, graphics::SceneRendererFlags flags = graphics::SceneRendererFlagsBits::None );

        /** The scene seen through the material's effect. */
        MKT_NODISCARD auto RenderMaterial( const material::MaterialHandle &material, const ShaderPreviewSettings &settings, core::f32 timeStep, core::uint2 size )
            -> rhi::TextureHandle;

        /** The shader with @p values for its parameters. What keeps it from showing anything is in GetProblem. */
        MKT_NODISCARD auto RenderShader( const graphics::UserShaderHandle &shader, const material::ScreenEffectSettings &values, const ShaderPreviewSettings &settings,
            core::f32 timeStep, core::uint2 size ) -> rhi::TextureHandle;

        /** Starts over: buffers and textures are empty again. */
        auto Restart() -> void;

        /** Writes the next picture to a PNG file, a few frames later. False while an earlier one is on its way. */
        MKT_NODISCARD auto SavePicture( const filesystem::Path &file, core::u32 maxHeight ) -> bool;

        /** While its renderer isn't ready yet. */
        MKT_NODISCARD auto IsPreparing() const -> bool { return mRenderer->IsPreparing(); }

        /** Seconds since it started. */
        MKT_NODISCARD auto GetTime() const -> core::f64 { return mTime; }

        MKT_NODISCARD auto GetProblem() const -> const eastl::string & { return mProblem; }

        ~ShaderPreview();

    private:
        // [Internal types]

        // What a script would give the shader, by parameter.
        struct Resource {
            eastl::string mName{};
            eastl::shared_ptr<graphics::UserBuffer> mBuffer{};
            eastl::shared_ptr<graphics::UserTexture> mTexture{};

            /** What it wrote the frame before, for a shader that reads it. */
            eastl::shared_ptr<graphics::UserTexture> mLast{};
        };

    private:
        // [Internal usage]
        auto CreateWorld( EditorState &state ) -> void;
        auto CreateResources( const shaders::ShaderParameterLayout &layout ) -> void;
        auto SetValues( const material::ScreenEffectSettings &values, const shaders::ShaderParameterLayout &layout ) -> void;

        auto Draw( const graphics::UserShaderHandle &shader, const ShaderPreviewSettings &settings ) -> void;
        auto Dispatch( const graphics::UserShaderHandle &shader, const ShaderPreviewSettings &settings, core::f32 timeStep ) -> void;

        // The pass that shows the texture of a compute shader.
        auto ShowPicture( const eastl::shared_ptr<graphics::UserTexture> &picture ) -> void;
        auto HidePicture() -> void;

        MKT_NODISCARD auto Render( const ShaderPreviewSettings &settings, core::f32 timeStep, core::uint2 size ) -> rhi::TextureHandle;

    private:
        eastl::unique_ptr<scene::World> mWorld{};
        eastl::unique_ptr<graphics::ISceneRenderer> mRenderer{};
        scene::SceneCamera mCamera{};
        core::f64 mTime{};

        entt::entity mEffect{ entt::null };
        core::Ref<material::PostProcessMaterial> mPlain{};
        core::Ref<material::PostProcessMaterial> mShown{};

        // Of the shader that is shown.
        graphics::UserShaderHandle mShader{};
        core::u32 mRevision{};
        graphics::UserShaderParameters mParameters{};
        eastl::vector<Resource> mResources{};
        eastl::string mFreeImage{}; /**< the first image that nobody has chosen */
        eastl::shared_ptr<graphics::UserMesh> mMesh{};
        eastl::shared_ptr<graphics::UserPass> mPicturePass{};
        eastl::string mProblem{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_SHADER_PREVIEW_HH
