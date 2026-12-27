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

#ifndef MIKOTO_RENDERER_RHI_D3D12_D3D12_DENOISER_HH
#define MIKOTO_RENDERER_RHI_D3D12_D3D12_DENOISER_HH

#include <Core/Core.hh>
#include <Core/Platform.hh>

#include <Renderer/Rhi/Denoiser.hh>
#include <Renderer/Rhi/Dlss.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

#include <directx/d3d12.h>
#include <dxgi1_6.h>
#include <wrl.h>

namespace mikoto::renderer::d3d12 {

    /** Starts the context, or says why there is none. */
    auto StartDlss( rhi::DlssContext &context, IDXGIAdapter *adapter, ID3D12Device *device ) -> void;

    /** DLSS on Direct3D 12. Everything else reports that it isn't ready. */
    class Denoiser final : public rhi::DenoiserBase {
    public:
        explicit Denoiser( const rhi::DenoiserDescription &description );

        /** Hands what makes the feature to the graphics queue, ahead of the list being recorded. */
        MKT_NODISCARD auto SubmitCreation( ID3D12CommandQueue *queue ) -> bool;

        /** Inputs are shader resources and the output is an unordered access view by now. */
        MKT_NODISCARD auto RecordEvaluation( ID3D12GraphicsCommandList *commands, const rhi::DenoiserDispatch &dispatch ) -> rhi::DenoiserResult;

        ~Denoiser() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        rhi::DlssFeature mDlss{};

        Microsoft::WRL::ComPtr<ID3D12CommandAllocator> mCreationMemory{};
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> mCreationCommands{};
        bool mIsCreationPending{};
    };
}

#endif

#endif// MIKOTO_RENDERER_RHI_D3D12_D3D12_DENOISER_HH
