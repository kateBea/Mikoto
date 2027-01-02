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

#ifndef MIKOTO_GRAPHICS_CORE_RENDER_CONTEXT_HH
#define MIKOTO_GRAPHICS_CORE_RENDER_CONTEXT_HH

#include <mutex>

#include <EASTL/array.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>
#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Service.hh>

#include <Rhi/CommandList.hh>
#include <Rhi/CommandQueue.hh>
#include <Rhi/ContextProvider.hh>
#include <Rhi/Fence.hh>
#include <Rhi/GpuDevice.hh>
#include <Rhi/SwapChain.hh>
#include <Rhi/Texture.hh>
#include <Rhi/Types.hh>

#include <FrameGraph/GpuProfiler.hh>

#include <Platform/Window.hh>

namespace mikoto::graphics {

    // How the finished picture gets into the window's image.
    enum struct PresentMethod : core::u8 {
        // Samples the picture: scales, and converts the format.
        eFullQuad,

        // Copies it: no pipeline, but no scaling, and the formats must match.
        eCopy
    };

    // The device to make and how frames reach the window.
    struct RenderContextCreateInfo {
        // Null means we go headless
        platform::IWindow* mWindow{};

        rhi::GraphicsAPI mApi{ rhi::GraphicsAPI::eInvalid };
        rhi::GpuDeviceType mDeviceType{ rhi::GpuDeviceType::eInvalid };
        rhi::ValidationLevel mValidation{ rhi::ValidationLevel::eOff };
        rhi::CrashDiagnosticsLevel mCrashDiagnostics{ rhi::CrashDiagnosticsLevel::eBasic };

        // Avoid fine grained layouts for textures when transitioning between layouts.
        bool mGeneralTextureLayout{};
        
        rhi::GpuFeatureSupportFlags mFeatures{ rhi::GpuFeatureSupportFlagsBits::None };
        
        // Of them, what is used only where the GPU Device has it.
        rhi::GpuFeatureSupportFlags mOptionalFeatures{ rhi::GpuFeatureSupportFlagsBits::None };

        rhi::PresentMode mPresentMode{ rhi::PresentMode::eVSync };
        PresentMethod mPresentMethod{ PresentMethod::eFullQuad };
    };

    /**
     * The device, the window's swap chain and the frames in flight, for every API.
     *
     * Each frame: PrepareFrame, any number of BatchSubmission calls, SubmitFrame, Present.
     * An application that draws with the RHI alone does without it.
     */
    class RenderContext final : public core::ServiceBase {
    public:
        explicit RenderContext( const RenderContextCreateInfo& createInfo );

        auto Initialize() -> void override;
        auto Shutdown() -> void override;

        auto SubmitFrame() -> void;
        auto PrepareFrame() -> void;

        auto Present() -> void;

        // Queues work for SubmitFrame. Safe from any thread.
        auto BatchSubmission( rhi::SubmitInfo&& submitInfo, rhi::QueueType queue ) -> void;

        auto SetPresentMode( rhi::PresentMode mode ) -> void;
        auto SetPresentMethod( PresentMethod method ) -> void;

        // The picture shown from the next SubmitFrame on, in the ShaderResource layout.
        auto SetPresentTarget( rhi::TextureHandle texture ) -> void;

        // Presents to another window too, from the next SubmitFrame on; the main window alone paces the frames.
        auto AddWindow( platform::IWindowSurface& window ) -> void;

        // Before the window closes. Waits for the device.
        auto RemoveWindow( const platform::IWindowSurface& window ) -> void;

        // The picture of a window given to AddWindow.
        auto SetPresentTarget( const platform::IWindowSurface& window, rhi::TextureHandle texture ) -> void;

        MKT_NODISCARD auto GetPresentMode() const -> rhi::PresentMode;
        MKT_NODISCARD auto GetPresentMethod() const -> PresentMethod;

        // GPU time of putting the picture in the window, zero until measured or when unsupported.
        MKT_NODISCARD auto GetPresentMilliseconds() const -> core::f64;

        MKT_NODISCARD auto GetGpuProfiler() -> GpuProfiler&;
        MKT_NODISCARD auto GetGpuProfiler() const -> const GpuProfiler&;

        MKT_NODISCARD auto GetGpuDevice() -> rhi::IGpuDevice*;
        MKT_NODISCARD auto GetGpuDevice() const -> const rhi::IGpuDevice*;

        // Null without a window.
        MKT_NODISCARD auto GetSwapChain() const -> const rhi::ISwapChain*;

        ~RenderContext() override = default;

    private:
        // [Internal constants]
        static constexpr core::u32 kFramesInFlight{ 2 };

        // A resize can race the retry, the frame after tries again.
        static constexpr core::u32 kAcquireAttempts{ 2 };

    private:
        // [Internal types]
        
        // One recorded presentation, reused once its frame is done.
        struct Recording {
            rhi::CommandListHandle mCommands{};

            // The quad's textures and sampler, kept while the picture stays the same.
            rhi::TextureHandle mBoundTarget{};
            rhi::BindingTableHandle mBindings{};
        };

        // A window, and the picture put in it at the end of the frame.
        struct WindowTarget {
            platform::IWindowSurface* mWindow{};
            rhi::SwapChainHandle mSwapChain{};
            eastl::array<Recording, kFramesInFlight> mRecordings{};
            rhi::TextureHandle mPicture{};
            bool mImageReady{ false };
        };

    private:
        // [Internal usage]
        auto CreateRenderResources() -> void;
        auto OpenWindow( WindowTarget& target, platform::IWindowSurface& window, rhi::PresentMode mode ) -> void;

        // Records the window's presentation and adds it to the submission.
        auto SubmitWindow( WindowTarget& target, rhi::SubmitInfo& submission ) -> void;
        auto RecordPresent( WindowTarget& target, Recording& recording ) -> void;
        auto RecordQuad( const WindowTarget& target, Recording& recording, rhi::TextureHandle image ) -> void;
        auto RecordCopy( rhi::ICommandList& commands, rhi::TextureHandle picture, rhi::TextureHandle image ) -> void;

        // What the fence reached with this slot's last frame.
        MKT_NODISCARD auto GetFrameValue() -> core::u64&;
        MKT_NODISCARD auto AcquireImage( WindowTarget& target ) -> bool;
        MKT_NODISCARD static auto CanCopy( const rhi::ITexture& picture, const rhi::ITexture& image ) -> bool;
        MKT_NODISCARD auto CreateShader( rhi::ShaderType stage ) -> rhi::ShaderModuleHandle;
        MKT_NODISCARD auto TakeSubmissions() -> eastl::vector<eastl::pair<rhi::QueueType, rhi::SubmitInfo>>;

    private:
        // What was asked for, until Initialize. The settings that change later have members of their own.
        RenderContextCreateInfo mCreateInfo{};

        // What the API has once. Goes last.
        eastl::unique_ptr<rhi::IContextProvider> mContextProvider{};

        // Every member below belongs to the device. Shutdown releases them before it.
        eastl::unique_ptr<rhi::IGpuDevice> mDevice{};

        WindowTarget mMainWindow{};// without a swap chain when nothing is shown
        eastl::vector<eastl::unique_ptr<WindowTarget>> mWindows{};

        rhi::FenceHandle mFrameFence{};
        eastl::array<core::u64, kFramesInFlight> mFrameValues{};
        core::u64 mSubmitted{};

        // Work collected from the frame graph, ImGui and the application's layers.
        std::mutex mSubmissionsMutex{};
        eastl::vector<eastl::pair<rhi::QueueType, rhi::SubmitInfo>> mSubmissions{};

        PresentMethod mPresentMethod{ PresentMethod::eFullQuad };

        eastl::unique_ptr<GpuProfiler> mGpuProfiler{};
        core::u32 mPresentView{};

        // Full quad.
        rhi::SamplerHandle mSampler{};
        rhi::BindingLayoutHandle mBindingLayout{};
        rhi::PipelineLayoutHandle mPipelineLayout{};
        rhi::ShaderModuleHandle mVertexShader{};
        rhi::ShaderModuleHandle mPixelShader{};
        rhi::PipelineHandle mPipeline{};
    };
}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_CORE_RENDER_CONTEXT_HH
