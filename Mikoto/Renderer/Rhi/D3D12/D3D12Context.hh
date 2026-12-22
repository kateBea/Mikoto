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

#ifndef MIKOTO_RENDERER_RHI_D3D12_D3D12_CONTEXT_HH
#define MIKOTO_RENDERER_RHI_D3D12_D3D12_CONTEXT_HH

#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Service.hh>
#include <Core/Platform.hh>
#include <Core/Singleton.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/CommandQueue.hh>
#include <Renderer/Core/RenderContext.hh>

#if defined(MIKOTO_PLATFORM_WINDOWS)

// D3D12 extension library.
#include <Platform/Windows/Windows.hh>

#include <directx/d3d12.h>
#include <directx/d3dx12.h>
#include <dxcapi.h>
#include <dxgi1_6.h>
#include <dxgidebug.h>
#include <wrl.h>

#include <Renderer/Rhi/D3D12/D3D12SwapChain.hh>
#include <Renderer/Rhi/D3D12/Direct3D12Libraries.hh>

namespace mikoto::renderer::d3d12 {

    struct ShaderCompileDescription {
        eastl::string_view mSource{};
        eastl::string_view mSourceName{};

        // External PDBs keep source debugging available without embedding ILDB in runtime DXIL.
        // Empty for the user's cache, beside the shaders.
        eastl::string_view mDebugSymbolsDirectory{};

        eastl::string_view mEntryPoint{ "main" };
        rhi::ShaderType mShaderType{};

        ankerl::unordered_dense::map<eastl::string, eastl::string> mDefinitions;

        bool mEnableDebug{ false };
        bool mSkipOptimizations{ false };
        bool mOptimizationLevel3{ true };

        bool mStripReflection{ false };
        bool mStripDebug{ false };
        bool mWarningsAsErrors{ false };

        // The source uses DXR 1.2 hit objects: its ray-tracing library targets Shader Model 6.9.
        bool mUsesExecutionReordering{ false };

        auto SetSource( eastl::string_view value ) -> ShaderCompileDescription&;
        auto SetSourceName( eastl::string_view value ) -> ShaderCompileDescription&;
        auto SetDebugSymbolsDirectory( eastl::string_view value ) -> ShaderCompileDescription&;

        auto SetEntryPoint( eastl::string_view value ) -> ShaderCompileDescription&;
        auto SetProfile( rhi::ShaderType value ) -> ShaderCompileDescription&;

        auto AddDefinition( eastl::string_view key, eastl::string_view value )
                -> ShaderCompileDescription&;

        auto EnableDebug( bool value = true ) -> ShaderCompileDescription&;
        auto SkipOptimizations( bool value = true ) -> ShaderCompileDescription&;
        auto OptimizationLevel3( bool value = true ) -> ShaderCompileDescription&;

        auto StripReflection( bool value = true ) -> ShaderCompileDescription&;
        auto StripDebug( bool value = true ) -> ShaderCompileDescription&;
        auto WarningsAsErrors( bool value = true ) -> ShaderCompileDescription&;
        auto UseExecutionReordering( bool value = true ) -> ShaderCompileDescription&;
    };

    // https://github.com/microsoft/DirectXShaderCompiler/wiki/Using-dxc.exe-and-dxcompiler.dll
    class ShaderCompiler final : public core::Singleton<ShaderCompiler>, public core::ServiceBase {
    public:
        explicit ShaderCompiler() = default;

        operator IDxcUtils*() const;
        operator IDxcCompiler3*() const;
        operator IDxcIncludeHandler*() const;

        DISABLE_COPY_AND_MOVE_FOR( ShaderCompiler );

        auto Shutdown() -> void override;
        auto Initialize() -> void override;

        auto Compile(const ShaderCompileDescription& desc) -> Microsoft::WRL::ComPtr<IDxcBlob>;

        /** Whether the DXC in use targets Shader Model 6.9. Usable before the service exists. */
        MKT_NODISCARD static auto SupportsShaderModel6_9() -> bool;

    private:
        // [Internal constants]

        // DXC 1.9 is the first release whose Shader Model 6.9 is final ( DXR 1.2 hit objects ).
        static constexpr UINT32 kShaderModel6_9CompilerMajor{ 1 };
        static constexpr UINT32 kShaderModel6_9CompilerMinor{ 9 };

        // Ray-tracing libraries whose source uses hit objects.
        static constexpr const wchar_t *kReorderingLibraryProfile{ L"lib_6_9" };

    private:
        Microsoft::WRL::ComPtr<IDxcCompiler3> mCompiler{};
        Microsoft::WRL::ComPtr<IDxcUtils> mCompilerUtils{};
        Microsoft::WRL::ComPtr<IDxcIncludeHandler> mCompilerIncHeader{};

        // Shader profiles
        ankerl::unordered_dense::map<rhi::ShaderType, eastl::wstring> mProfiles{};
    };

    // Refs: https://alain.xyz/blog/raw-directx12
    class Context final : public RenderContext {
    public:
        explicit Context(const RenderContextCreateInfo& createInfo);

        auto Init() -> bool override;
        auto Shutdown() -> void override;

        auto SubmitFrame() -> void override;
        auto PrepareFrame() -> void override;

        auto Update() -> void override;

        auto Present() -> void override;
        auto SetRefreshRate( rhi::RefreshRate rate ) -> void override;
        auto SetPresentTarget( rhi::TextureHandle texture ) -> void override;

        auto BatchSubmission( rhi::SubmitInfo&& submitInfo, rhi::QueueType queue ) -> void override;

        // D3D12 Specifics
        MKT_NODISCARD auto GetSwapChain() const -> D3D12SwapChainHandle;
        MKT_NODISCARD auto GetDxGIFactory4() const -> IDXGIFactory4*;
        MKT_NODISCARD auto GetDxGIFactory6() const -> IDXGIFactory6*;
        MKT_NODISCARD auto GetShaderCompiler() const -> ShaderCompiler*;

        MKT_NODISCARD auto GetBackBufferCount() const -> UINT;

        MKT_NODISCARD auto GetDxGIDebug() const -> IDXGIDebug1*;
        MKT_NODISCARD auto GetDebugController() const -> ID3D12Debug6*;

        ~Context() override = default;

    private:
        // [Internal types]
        struct FrameContext {
            rhi::FenceHandle mFence{};
            core::u64 mFenceValue{};

            // Reuse this descriptor only after the frame fence has completed.
            rhi::TextureHandle mBlitTarget{};
            rhi::DescriptorTableIndex mTextureDescriptorIndex{ rhi::kInvalidBindingItemIndex };
        };

        static constexpr UINT kBackBufferCount{ 2 };

        using SubmitInfoMap = ankerl::unordered_dense::map<rhi::IQueue*, rhi::SubmitInfo>;

    private:
        // [Internal usage]
        auto InitializeSwapchain() -> void;
        auto InitSwapchainRender() -> void;
        auto InitSynchronization() -> void;
        auto InitializeShaderCompiler() -> void;

    private:
        rhi::CommandListHandle mCommandList{};
        rhi::TextureHandle mPresentTarget{};

        core::usize mCurrentFrameIndex{};
        eastl::vector<FrameContext> mFrameContexts{};

        D3D12SwapChainHandle mSwapChain{};
        Microsoft::WRL::ComPtr<IDXGIFactory4> mDxgiFactory4{};
        Microsoft::WRL::ComPtr<IDXGIFactory6> mDxgiFactory6{};

        eastl::unique_ptr<ShaderCompiler> mShaderCompiler{};

        rhi::IQueue* mGraphicsQueue{};

        std::mutex mBatchedSubmissionProcessMutex{};
        eastl::vector<eastl::pair<rhi::IQueue*, rhi::SubmitInfo>> mBatchedSubmissions{};

        // Swapchain blit objects

        // Blit pipeline.
        rhi::SamplerHandle mSamplerState{};
        rhi::ShaderModuleHandle mVertexShader{};
        rhi::ShaderModuleHandle mPixelShader{};
        rhi::PipelineHandle mPipeline{};

        rhi::BindingTableHandle mBindingSetHandle{};
        rhi::BindingLayoutHandle mBindlessLayout{};
        rhi::DescriptorTableHandle mDescriptorTable{};
        rhi::BindingLayoutHandle mBindingLayoutHandle{};
        rhi::PipelineLayoutHandle mPipelineLayoutHandle{};

#if !defined(NDEBUG)
        Microsoft::WRL::ComPtr<IDXGIDebug1> mDxGIDebug{};
        Microsoft::WRL::ComPtr<ID3D12Debug6> mDebugController{};
#endif
    };
}

#endif

#endif// MIKOTO_RENDERER_RHI_D3D12_D3D12_CONTEXT_HH

