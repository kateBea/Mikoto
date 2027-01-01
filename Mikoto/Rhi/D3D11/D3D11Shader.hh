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

#ifndef MIKOTO_RHI_D3_D11_D3_D11_SHADER_HH
#define MIKOTO_RHI_D3_D11_D3_D11_SHADER_HH

#include <EASTL/variant.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Rhi/Shader.hh>
#include <Rhi/Types.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

#include <Platform/Windows/Windows.hh>

#include <d3d11.h>
#include <wrl.h>

#include <Rhi/D3D11/Direct3D11Helpers.hh>

namespace mikoto::rhi::d3d11 {

    class Shader final : public rhi::IShaderModule {
    public:
        explicit Shader( const rhi::ShaderModuleCreateDescription& desc );

        auto GetType() const -> rhi::ShaderType override;
        auto GetInterface() const -> const rhi::ShaderInterface& override;
        auto GetContents() const -> const void* override;
        auto GetContentsByteSize() const -> core::usize override;

        auto DumpShaderCode() -> void override;

        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType ) -> rhi::Object override;
        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) const -> rhi::Object override;

        MKT_NODISCARD auto GetByteCode() -> ID3DBlob*;
        MKT_NODISCARD auto GetByteCode() const -> ID3DBlob*;

        ~Shader() override;

    protected:
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        eastl::string mEntryPoint{};
        rhi::ShaderType mStage{ rhi::ShaderType::eInvalid };
        rhi::ShaderLanguage mLanguage{ rhi::ShaderLanguage::eInvalid };

        eastl::variant<
            Microsoft::WRL::ComPtr<ID3D11VertexShader>,
            Microsoft::WRL::ComPtr<ID3D11PixelShader>,
            Microsoft::WRL::ComPtr<ID3D11HullShader>,
            Microsoft::WRL::ComPtr<ID3D11DomainShader>,
            Microsoft::WRL::ComPtr<ID3D11GeometryShader>,
            Microsoft::WRL::ComPtr<ID3D11ComputeShader>> mShader{};

        eastl::string mTarget{};
        Microsoft::WRL::ComPtr<ID3DBlob> mBytecode{};

        eastl::string mSource{};
        eastl::string mSourceName{};

#if !defined(NDEBUG)
        eastl::string mShaderCode{};
#endif
    };
}// namespace mikoto::rhi::d3d11

#endif

#endif// MIKOTO_RHI_D3_D11_D3_D11_SHADER_HH

