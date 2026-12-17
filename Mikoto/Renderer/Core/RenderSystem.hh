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

#ifndef MIKOTO_RENDERER_CORE_RENDER_SYSTEM_HH
#define MIKOTO_RENDERER_CORE_RENDER_SYSTEM_HH

#include <atomic>
#include <chrono>

#include <EASTL/vector.h>
#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Service.hh>

#include <Platform/Window.hh>

#include <Renderer/MediaPlayer/Video.hh>
#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Core/RenderContext.hh>
#include <Renderer/Core/ShaderLibrary.hh>

#include <ImGui/ImGuiService.hh>

namespace mikoto::ui {
    class RmlUiService;
}// namespace mikoto::ui

namespace mikoto::renderer {

    class PhysicsDebugRendererSimple;

    struct RenderSystemCreateInfo {
        platform::IWindow* mWindow{ nullptr };
        renderer::rhi::RefreshRate mRefreshRate{ renderer::rhi::RefreshRate::eSync };
        renderer::rhi::GraphicsAPI mApi{ renderer::rhi::GraphicsAPI::eVulkan };

        bool mEnableImGui{ false };
    };

    class RenderSystem final : public core::ISubsystem, public core::Singleton<RenderSystem> {
    public:
        explicit RenderSystem(const RenderSystemCreateInfo& options);

        auto Initialize() -> void override;
        auto Shutdown() -> void override;
        auto Update(float ts) -> void override;

        // The render system allows for command batching, clients can batch commands alongside a fence
        // to signal on completion to one of main device queues to minimize API calls to queue
        // submission for tasks that do not need to be executed in parallel during the frame.
        // Commands are all submitted after a call to SubmitFrame()
        auto BatchSubmission( rhi::SubmitInfo&& submitInfo, rhi::QueueType queue ) -> void;

        auto PrepareFrame() -> void;
        auto SubmitFrame() -> void;
        auto PresentFrame() -> void;

        // Must be called once per frame for now
        auto SetPresentTarget( renderer::rhi::TextureHandle texture ) -> void;

        /** CPU preparation/update/recording time between PrepareFrame and PresentFrame.
         *  Excludes the context's frame-slot/acquire wait and presentation pacing.
         *  Includes application updates between these calls; available to runtimes too.
         */
        MKT_NODISCARD auto GetCpuFrameMilliseconds() const -> core::f64;

        MKT_NODISCARD auto GetContext() -> RenderContext*;
        MKT_NODISCARD auto GetContext() const -> const RenderContext*;

        MKT_NODISCARD auto GetGpuDevice() -> renderer::rhi::IGpuDevice*;
        MKT_NODISCARD auto GetGpuDevice() const -> const renderer::rhi::IGpuDevice*;

        MKT_NODISCARD auto IsApiActive( renderer::rhi::GraphicsAPI api ) const -> bool;
        MKT_NODISCARD auto GetActiveGraphicsApi() const -> renderer::rhi::GraphicsAPI;

        /** Shader modules for this device; frame graphs and contexts load through it. */
        MKT_NODISCARD auto GetShaderLibrary() -> ShaderLibrary*;

        /** Changes when shaders must be built again ( compiled materials changed ); renderers
         * rebuild their graphs when they see a new value.
         */
        MKT_NODISCARD auto GetShaderRevision() const -> core::u64 { return mShaderRevision.load(); }

        /** Counts PrepareFrame calls: per-world work runs once per value ( WorldRenderGraph ). */
        MKT_NODISCARD auto GetFrameIndex() const -> core::u64 { return mFrameIndex; }

        /** Lays out and records game UI documents ( RmlUi ) for this frame. Call after the world
         * updated and before views render; later calls in the same frame return at once, and a
         * view's UI pass calls it too, for frames nobody did.
         */
        auto UpdateInterfaces() -> void;

        /** Game UI documents ( RmlUi ); null before Initialize. */
        MKT_NODISCARD auto GetUiService() -> ui::RmlUiService*;

        /** Line and triangle sink for physics debug drawing; null without Jolt's debug renderer. */
        MKT_NODISCARD auto GetPhysicsDebugRenderer() -> PhysicsDebugRendererSimple*;


        MKT_NODISCARD auto AcquireVideoBitstream( const core::Ref<asset::VideoClip> &clip, rhi::IVideoDecoder *decoder ) -> core::Ref<VideoBitstream>;

        ~RenderSystem() override;
    private:
        // [Internal usage]
        auto InitContext() -> void;
        auto UpdateCompiledMaterials() -> void;
        auto InitGuiService() -> void;

    private:
        platform::IWindow* mWindow{ nullptr };
        renderer::rhi::GraphicsAPI mApi{ renderer::rhi::GraphicsAPI::eVulkan };
        renderer::rhi::RefreshRate mRefreshRate{ renderer::rhi::RefreshRate::eSync };

        eastl::unique_ptr<RenderContext> mContext{};
        eastl::unique_ptr<imgui::ImGuiService> mImguiService{};
        eastl::unique_ptr<ui::RmlUiService> mUiService{};
        ankerl::unordered_dense::map<const asset::VideoClip*, core::Ref<VideoBitstream>> mVideoBitstreams{};

        // Created before the context, whose presentation shaders compile through it.
        eastl::unique_ptr<ShaderLibrary> mShaderLibrary{};

        // Compiled materials: the shapes last written, and when they last changed.
        std::atomic<core::u64> mShaderRevision{};
        core::u64 mFrameIndex{};
        core::u64 mCompiledShapesWritten{};
        core::u64 mCompiledShapesSeen{};
        std::chrono::steady_clock::time_point mCompiledShapesChanged{};

        eastl::unique_ptr<PhysicsDebugRendererSimple> mPhysicsDebugRenderer{};


        core::f64 mCpuFrameMilliseconds{};
        core::f64 mCpuPrepareMilliseconds{};
        std::chrono::steady_clock::time_point mCpuFrameStart{};

        bool mCpuFrameActive{ false };
        bool mEnableImGui{ false };
    };

}

#endif// MIKOTO_RENDERER_CORE_RENDER_SYSTEM_HH

