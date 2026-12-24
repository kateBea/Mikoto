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

#ifndef MIKOTO_LAYERS_EDITOR_HELLO_CUBE_LAYER_HH
#define MIKOTO_LAYERS_EDITOR_HELLO_CUBE_LAYER_HH

#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Engine/Layer.hh>
#include <Core/Types.hh>

#include <Platform/Event.hh>
#include <Platform/Window.hh>

#include <Assets/AssetModel.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Core/SceneRenderer.hh>

namespace mikoto::editor {

    /** A test layer that draws a cube with the RHI alone. */
    class EditorHelloCubeLayer final : public engine::ILayer {
    public:
        explicit EditorHelloCubeLayer( platform::IWindow *window );

        auto OnCreate() -> void override;
        auto OnDestroy() -> void override;
        auto OnUpdate( float timeStep ) -> void override;
        auto OnRender( float deltaTime ) -> void override;

        auto OnEvent( platform::Event &event ) -> void override;

        MKT_NODISCARD auto GetName() const -> eastl::string_view override;

    private:
        // [Internal types]
        struct MyData {
            core::float4x4 mModel{};
            core::float4x4 mView{};
            core::float4x4 mProjection{};
        };

    private:
        // [Internal usage]
        auto DisplayImGuiWindow() -> void;

        auto DrawNormalMesh() -> void;
        auto DrawWireframeMesh() -> void;

        auto DebugCompileGlsl() -> void;

    private:
        eastl::string mName{};

        // Cube definition
        eastl::vector<asset::VertexDescription_Std430Alignment> mVertices{
            // Front (+Z)
            { { -0.5f, -0.5f, 0.5f }, 0.0f, { 0.0f, 0.0f, 1.0f }, 0.0f, { 1, 1, 1, 1 }, { 0, 0 } },
            { { 0.5f, -0.5f, 0.5f }, 0.0f, { 0.0f, 0.0f, 1.0f }, 0.0f, { 1, 1, 1, 1 }, { 1, 0 } },
            { { 0.5f, 0.5f, 0.5f }, 0.0f, { 0.0f, 0.0f, 1.0f }, 0.0f, { 1, 1, 1, 1 }, { 1, 1 } },
            { { -0.5f, 0.5f, 0.5f }, 0.0f, { 0.0f, 0.0f, 1.0f }, 0.0f, { 1, 1, 1, 1 }, { 0, 1 } },

            // Back (-Z)
            { { 0.5f, -0.5f, -0.5f }, 0.0f, { 0.0f, 0.0f, -1.0f }, 0.0f, { 1, 1, 1, 1 }, { 0, 0 } },
            { { -0.5f, -0.5f, -0.5f }, 0.0f, { 0.0f, 0.0f, -1.0f }, 0.0f, { 1, 1, 1, 1 }, { 1, 0 } },
            { { -0.5f, 0.5f, -0.5f }, 0.0f, { 0.0f, 0.0f, -1.0f }, 0.0f, { 1, 1, 1, 1 }, { 1, 1 } },
            { { 0.5f, 0.5f, -0.5f }, 0.0f, { 0.0f, 0.0f, -1.0f }, 0.0f, { 1, 1, 1, 1 }, { 0, 1 } },

            // Left (-X)
            { { -0.5f, -0.5f, -0.5f }, 0.0f, { -1.0f, 0.0f, 0.0f }, 0.0f, { 1, 1, 1, 1 }, { 0, 0 } },
            { { -0.5f, -0.5f, 0.5f }, 0.0f, { -1.0f, 0.0f, 0.0f }, 0.0f, { 1, 1, 1, 1 }, { 1, 0 } },
            { { -0.5f, 0.5f, 0.5f }, 0.0f, { -1.0f, 0.0f, 0.0f }, 0.0f, { 1, 1, 1, 1 }, { 1, 1 } },
            { { -0.5f, 0.5f, -0.5f }, 0.0f, { -1.0f, 0.0f, 0.0f }, 0.0f, { 1, 1, 1, 1 }, { 0, 1 } },

            // Right (+X)
            { { 0.5f, -0.5f, 0.5f }, 0.0f, { 1.0f, 0.0f, 0.0f }, 0.0f, { 1, 1, 1, 1 }, { 0, 0 } },
            { { 0.5f, -0.5f, -0.5f }, 0.0f, { 1.0f, 0.0f, 0.0f }, 0.0f, { 1, 1, 1, 1 }, { 1, 0 } },
            { { 0.5f, 0.5f, -0.5f }, 0.0f, { 1.0f, 0.0f, 0.0f }, 0.0f, { 1, 1, 1, 1 }, { 1, 1 } },
            { { 0.5f, 0.5f, 0.5f }, 0.0f, { 1.0f, 0.0f, 0.0f }, 0.0f, { 1, 1, 1, 1 }, { 0, 1 } },

            // Top (+Y)
            { { -0.5f, 0.5f, 0.5f }, 0.0f, { 0.0f, 1.0f, 0.0f }, 0.0f, { 1, 1, 1, 1 }, { 0, 0 } },
            { { 0.5f, 0.5f, 0.5f }, 0.0f, { 0.0f, 1.0f, 0.0f }, 0.0f, { 1, 1, 1, 1 }, { 1, 0 } },
            { { 0.5f, 0.5f, -0.5f }, 0.0f, { 0.0f, 1.0f, 0.0f }, 0.0f, { 1, 1, 1, 1 }, { 1, 1 } },
            { { -0.5f, 0.5f, -0.5f }, 0.0f, { 0.0f, 1.0f, 0.0f }, 0.0f, { 1, 1, 1, 1 }, { 0, 1 } },

            // Bottom (-Y)
            { { -0.5f, -0.5f, -0.5f }, 0.0f, { 0.0f, -1.0f, 0.0f }, 0.0f, { 1, 1, 1, 1 }, { 0, 0 } },
            { { 0.5f, -0.5f, -0.5f }, 0.0f, { 0.0f, -1.0f, 0.0f }, 0.0f, { 1, 1, 1, 1 }, { 1, 0 } },
            { { 0.5f, -0.5f, 0.5f }, 0.0f, { 0.0f, -1.0f, 0.0f }, 0.0f, { 1, 1, 1, 1 }, { 1, 1 } },
            { { -0.5f, -0.5f, 0.5f }, 0.0f, { 0.0f, -1.0f, 0.0f }, 0.0f, { 1, 1, 1, 1 }, { 0, 1 } },
        };

        // Indices
        eastl::vector<core::u32> mIndices{
            0, 1, 2, 2, 3, 0,      // Front
            4, 5, 6, 6, 7, 4,      // Back
            8, 9, 10, 10, 11, 8,   // Left
            12, 13, 14, 14, 15, 12,// Right
            16, 17, 18, 18, 19, 16,// Top
            20, 21, 22, 22, 23, 20 // Bottom
        };

        renderer::rhi::IGpuDevice* mDevice{};

        core::f32 mRotationSpeed{ 1.0f };

        MyData mShaderParameters{};
        eastl::unique_ptr<scene::SceneCamera> mEditorCamera{};
        renderer::rhi::BufferHandle mConstantBuffer{};

        renderer::rhi::BufferHandle mVertexBuffer{};
        renderer::rhi::BufferHandle mIndexBuffer{};

        renderer::rhi::TextureHandle mColorImage{};
        renderer::rhi::TextureHandle mDepthImage{};

        // Texture sampling
        renderer::rhi::TextureHandle mSimpleTexture{};
        renderer::rhi::SamplerHandle mSamplerState{};

        renderer::rhi::InputLayoutHandle mVertexInputLayout{};

        renderer::rhi::ShaderModuleHandle mVertexShader{};
        renderer::rhi::ShaderModuleHandle mPixelShader{};

        renderer::rhi::CommandListHandle mCommandList{};

        renderer::rhi::PipelineHandle mPipeline{};
        renderer::rhi::PipelineHandle mPipelineWireframe{};
        renderer::rhi::BindingTableHandle mBindingTableHandle{};
        renderer::rhi::BindingLayoutHandle mBindingLayoutHandle{};
        renderer::rhi::PipelineLayoutHandle mPipelineLayoutHandle{};

        bool mIsImguiWindowActive{ false };

        platform::IWindow* mWindow{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_LAYERS_EDITOR_HELLO_CUBE_LAYER_HH

