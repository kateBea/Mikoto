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

#ifndef MIKOTO_RENDERER_RHI_D3D11_D3D11_PIPELINE_HH
#define MIKOTO_RENDERER_RHI_D3D11_D3D11_PIPELINE_HH

#include <Core/Core.hh>
#include <Core/Platform.hh>
#include <Core/Types.hh>
#include <Renderer/Rhi/Pipeline.hh>
#include <Renderer/Rhi/Utility.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

#include <Platform/Windows/Windows.hh>

#include <d3d11.h>
#include <d3dcommon.h>
#include <dxgi1_3.h>
#include <wrl.h>

#include <Renderer/Rhi/D3D11/Direct3D11Libraries.hh>

namespace mikoto::renderer::d3d11 {

    class GraphicsPipeline final : public rhi::GraphicsPipeline {
    public:
        explicit GraphicsPipeline( const rhi::GraphicsPipelineDescription& desc );

        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType ) -> rhi::Object override;
        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) const -> rhi::Object override;

        ~GraphicsPipeline() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        Microsoft::WRL::ComPtr<ID3D11BlendState> mBlendState{};
        Microsoft::WRL::ComPtr<ID3D11RasterizerState> mRasterizerState{};
        Microsoft::WRL::ComPtr<ID3D11DepthStencilState> mDepthStencilStace{};
    };

    class ComputePipeline final : public rhi::ComputePipeline {
    public:
        explicit ComputePipeline( const rhi::ComputePipelineDescription& desc );

        ~ComputePipeline() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;
    };
}

#endif

#endif// MIKOTO_RENDERER_RHI_D3D11_D3D11_PIPELINE_HH

