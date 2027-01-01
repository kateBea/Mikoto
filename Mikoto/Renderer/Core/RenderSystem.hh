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

#include <MediaPlayer/Video/VideoBitstream.hh>
#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Core/FrameDebugger.hh>
#include <Renderer/Core/FrameGraphSnapshot.hh>
#include <Renderer/Core/MemoryShares.hh>
#include <Renderer/Core/RenderContext.hh>
#include <Renderer/Core/ShaderLibrary.hh>
#include <Renderer/UserShaders/UserShader.hh>

namespace mikoto::renderer {

    class PhysicsDebugRendererSimple;

    /** Settings of the render system. */
    struct RenderSystemCreateInfo {
        platform::IWindow* mWindow{ nullptr };
        renderer::rhi::PresentMode mPresentMode{ renderer::rhi::PresentMode::eVSync };
        renderer::rhi::GraphicsAPI mApi{ renderer::rhi::GraphicsAPI::eVulkan };

        /** What every frame graph of the program has, whoever makes it. */
        FrameGraphFlags mFrameGraphFlags{ FrameGraphFlagsBits::None };
    };

    /** Owns the graphics device and what every renderer shares: shaders, uploads and presenting the frame. */
    class RenderSystem final : public core::SubsystemBase, public core::Singleton<RenderSystem> {
    public:
        explicit RenderSystem(const RenderSystemCreateInfo& options);

        auto Shutdown() -> void override;
        auto Initialize() -> void override;
        auto Update(float ts) -> void override;

        /**
         * The render system allows for command batching, clients can batch commands alongside a fence
         * to signal on completion to one of main device queues to minimize API calls to queue
         * submission for tasks that do not need to be executed in parallel during the frame.
         * Commands are all submitted after a call to SubmitFrame()
         */
        auto BatchSubmission( rhi::SubmitInfo&& submitInfo, rhi::QueueType queue ) -> void;

        auto SubmitFrame() -> void;
        auto PrepareFrame() -> void;

        /** Shows the finished frame in the window. */
        auto PresentFrame() -> void;

        /** Must be called once per frame for now */
        auto SetPresentTarget( renderer::rhi::TextureHandle texture ) -> void;

        /** CPU preparation/update/recording time between PrepareFrame and PresentFrame.
         *  Excludes the context's frame-slot/acquire wait and presentation pacing.
         *  Includes application updates between these calls; available to runtimes too.
         */
        MKT_NODISCARD auto GetCpuFrameMilliseconds() const -> core::f64;

        /** Null before Initialize and after Shutdown. */
        MKT_NODISCARD auto GetContext() -> RenderContext*;
        MKT_NODISCARD auto GetContext() const -> const RenderContext*;

        MKT_NODISCARD auto GetGpuDevice() -> renderer::rhi::IGpuDevice*;
        MKT_NODISCARD auto GetGpuDevice() const -> const renderer::rhi::IGpuDevice*;

        /** How much of the graphics memory those may take who fill whatever they get. */
        MKT_NODISCARD auto GetMemoryShares() -> MemoryShares&;

        /** The frame graphs of every renderer, for whoever shows them. */
        MKT_NODISCARD auto GetFrameGraphs() -> FrameGraphList&;

        /** What every frame graph has besides what its owner asks for. */
        MKT_NODISCARD auto GetFrameGraphFlags() const -> FrameGraphFlags;

        /** RenderDoc, PIX or Nsight, when one of them watches this program. */
        MKT_NODISCARD auto GetFrameDebugger() -> FrameDebugger&;

        MKT_NODISCARD auto GetActiveGraphicsApi() const -> renderer::rhi::GraphicsAPI;
        MKT_NODISCARD auto IsApiActive( renderer::rhi::GraphicsAPI api ) const -> bool;

        /** Shader modules for this device; frame graphs load through it. */
        MKT_NODISCARD auto GetShaderLibrary() -> ShaderLibrary*;

        /** The project's own shaders; nullptr on a server. On Direct3D 11 and OpenGL they only draw ( HasUserTables ). */
        MKT_NODISCARD auto GetUserShaders() -> UserShaderLibrary *;

        /** Changes when shaders must be built again ( compiled materials changed ); renderers
         * rebuild their graphs when they see a new value.
         */
        MKT_NODISCARD auto GetShaderRevision() const -> core::u64 { return mShaderRevision.load(); }

        /** Counts PrepareFrame calls: per-world work runs once per value ( WorldRenderGraph ). */
        MKT_NODISCARD auto GetFrameIndex() const -> core::u64 { return mFrameIndex; }

        /** The scene a crash report names: the one drawn last. */
        auto SetReportedScene( eastl::string_view name ) -> void;

        /** Line and triangle sink for physics debug drawing; null without Jolt's debug renderer. */
        MKT_NODISCARD auto GetPhysicsDebugRenderer() -> PhysicsDebugRendererSimple*;

        /** Shares one compressed video stream per clip between the scene's video players. */
        MKT_NODISCARD auto GetVideoBitstreams() -> mediaplayer::VideoBitstreamCache &;

        ~RenderSystem() override;

    private:
        // [Internal types]

        /** What the device is asked for, and which of it the GPU Device may lack. */
        struct RequestedFeatures {
            rhi::GpuFeatureSupportFlags mFlags{ rhi::GpuFeatureSupportFlagsBits::None };
            rhi::GpuFeatureSupportFlags mOptional{ rhi::GpuFeatureSupportFlagsBits::None };
        };

    private:
        // [Internal usage]
        auto InitContext() -> void;

        // What the devices once read from the settings themselves.
        MKT_NODISCARD auto ReadPresentMethod() const -> PresentMethod;
        MKT_NODISCARD auto ReadDeviceType() const -> rhi::GpuDeviceType;
        MKT_NODISCARD auto ReadCrashDiagnostics() const -> rhi::CrashDiagnosticsLevel;
        MKT_NODISCARD auto ReadValidationLevel() const -> rhi::ValidationLevel;
        MKT_NODISCARD auto ReadRequestedFeatures() const -> RequestedFeatures;

        auto UpdateCompiledMaterials() -> void;
        auto UpdateMemoryShares() -> void;

    private:
        platform::IWindow* mWindow{ nullptr };
        renderer::rhi::GraphicsAPI mApi{ renderer::rhi::GraphicsAPI::eVulkan };
        renderer::rhi::PresentMode mPresentMode{ renderer::rhi::PresentMode::eVSync };

        eastl::unique_ptr<FrameDebugger> mFrameDebugger{}; /**< Before the device, and until the program ends. */
        eastl::unique_ptr<RenderContext> mContext{};
        MemoryShares mMemoryShares{};
        FrameGraphList mFrameGraphs{};
        FrameGraphFlags mFrameGraphFlags{};
        mediaplayer::VideoBitstreamCache mVideoBitstreams{};

        eastl::unique_ptr<ShaderLibrary> mShaderLibrary{};
        UserShaderLibrary mUserShaders{};

        // Compiled materials: the shapes last written, and when they last changed.
        std::atomic<core::u64> mShaderRevision{};
        core::u64 mFrameIndex{};
        eastl::string mReportedScene{};
        core::u64 mCompiledShapesWritten{};
        core::u64 mCompiledShapesSeen{};
        std::chrono::steady_clock::time_point mCompiledShapesChanged{};

        eastl::unique_ptr<PhysicsDebugRendererSimple> mPhysicsDebugRenderer{};

        core::f64 mCpuFrameMilliseconds{};
        core::f64 mCpuPrepareMilliseconds{};
        std::chrono::steady_clock::time_point mCpuFrameStart{};

        bool mCpuFrameActive{ false };
    };

}

#endif// MIKOTO_RENDERER_CORE_RENDER_SYSTEM_HH

