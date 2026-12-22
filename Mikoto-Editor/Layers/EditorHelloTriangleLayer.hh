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

#ifndef MIKOTO_LAYERS_EDITOR_HELLO_TRIANGLE_LAYER_HH
#define MIKOTO_LAYERS_EDITOR_HELLO_TRIANGLE_LAYER_HH

#include <EASTL/memory.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/string_view.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Engine/Layer.hh>
#include <Core/Types.hh>

#include <Platform/Event.hh>
#include <Platform/Window.hh>

#include <Assets/AssetModel.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/Core/ThumbnailRenderer.hh>

#include <Scene/World.hh>
#include <Scene/Actor.hh>

#include <Theme/Theme.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {

    // The hello world of Graphics programming,
    // features a simple color interpolated triangle
    // No passing resources, everything is handled by the shader
    class EditorHelloTriangleLayer final : public engine::ILayer {
    public:
        explicit EditorHelloTriangleLayer( platform::IWindow *window );

        auto OnCreate() -> void override;
        auto OnDestroy() -> void override;
        auto OnUpdate( float timeStep ) -> void override;
        auto OnRender( float deltaTime ) -> void override;

        auto OnEvent( platform::Event &event ) -> void override;

        MKT_NODISCARD auto GetName() const -> eastl::string_view override;

    private:
        // [Internal usage]
        auto DisplayImGuiWindow() -> void;

    private:
        eastl::string mName{};

        renderer::rhi::IGpuDevice* mDevice{};

        renderer::rhi::TextureHandle mColorImage{};
        renderer::rhi::TextureHandle mDepthImage{};

        renderer::rhi::ShaderModuleHandle mVertexShader{};
        renderer::rhi::ShaderModuleHandle mPixelShader{};

        renderer::rhi::CommandListHandle mCommandList{};

        renderer::rhi::PipelineHandle mPipeline{};

        bool mIsImguiWindowActive{ false };

        platform::IWindow* mWindow{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_LAYERS_EDITOR_HELLO_TRIANGLE_LAYER_HH

