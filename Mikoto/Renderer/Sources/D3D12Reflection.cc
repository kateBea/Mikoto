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

#include <bit>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/sort.h>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Renderer/Rhi/D3D12/D3D12Reflection.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

#include <Platform/Windows/Windows.hh>

#include <directx/d3d12shader.h>
#include <dxcapi.h>
#include <wrl.h>

#include <Renderer/Rhi/D3D12/Direct3D12Helpers.hh>

namespace mikoto::renderer::d3d12 {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    using Microsoft::WRL::ComPtr;

    static auto GetResourceType( const D3D12_SHADER_INPUT_BIND_DESC& binding, const eastl::string& sourceName ) -> ResourceType {
        const auto isBuffer{ binding.Dimension == D3D_SRV_DIMENSION_BUFFER };

        switch ( binding.Type ) {
            case D3D_SIT_CBUFFER:
                return ResourceType::eConstantBuffer;
            case D3D_SIT_TEXTURE:
                return isBuffer ? ResourceType::eTypedBuffer_SRV : ResourceType::eTexture_SRV;
            case D3D_SIT_UAV_RWTYPED:
                return isBuffer ? ResourceType::eTypedBuffer_UAV : ResourceType::eTexture_UAV;
            case D3D_SIT_SAMPLER:
                return ResourceType::eSampler;
            case D3D_SIT_STRUCTURED:
                return ResourceType::eStructuredBuffer_SRV;
            case D3D_SIT_UAV_RWSTRUCTURED:
                return ResourceType::eStructuredBuffer_UAV;
            case D3D_SIT_BYTEADDRESS:
                return ResourceType::eRawBuffer_SRV;
            case D3D_SIT_UAV_RWBYTEADDRESS:
                return ResourceType::eRawBuffer_UAV;
            case D3D_SIT_RTACCELERATIONSTRUCTURE:
                return ResourceType::eRayTracingAccelStruct;
            default:
                MKT_THROW_RUNTIME_ERROR( string::Format( "'{}' in '{}' is a kind of resource the RHI doesn't have.", binding.Name, sourceName ) );
        }
    }

    // By how many components the shader reads.
    static constexpr usize kMaxComponents{ 4 };
    using ComponentFormats = eastl::array<Format, kMaxComponents>;

    static auto GetVertexFormat( const D3D12_SIGNATURE_PARAMETER_DESC& input ) -> Format {
        const auto count{ static_cast<usize>( std::popcount( input.Mask ) ) };
        const auto pick{ [count]( const ComponentFormats& formats ) {
            return count == 0 ? Format::eUnknown : formats[count - 1];
        } };

        switch ( input.ComponentType ) {
            case D3D_REGISTER_COMPONENT_FLOAT32:
                return pick( { Format::eR32_FLOAT, Format::eRG32_FLOAT, Format::eRGB32_FLOAT, Format::eRGBA32_FLOAT } );
            case D3D_REGISTER_COMPONENT_SINT32:
                return pick( { Format::eR32_SINT, Format::eRG32_SINT, Format::eRGB32_SINT, Format::eRGBA32_SINT } );
            case D3D_REGISTER_COMPONENT_UINT32:
                return pick( { Format::eR32_UINT, Format::eRG32_UINT, Format::eRGB32_UINT, Format::eRGBA32_UINT } );
            case D3D_REGISTER_COMPONENT_FLOAT16:
                return pick( { Format::eR16_FLOAT, Format::eRG16_FLOAT, Format::eUnknown, Format::eRGBA16_FLOAT } );
            case D3D_REGISTER_COMPONENT_SINT16:
                return pick( { Format::eR16_SINT, Format::eRG16_SINT, Format::eUnknown, Format::eRGBA16_SINT } );
            case D3D_REGISTER_COMPONENT_UINT16:
                return pick( { Format::eR16_UINT, Format::eRG16_UINT, Format::eUnknown, Format::eRGBA16_UINT } );
            default:
                return Format::eUnknown;
        }
    }

    static auto ReadConstantBuffer( ID3D12ShaderReflection& reflection, ShaderBinding& binding ) -> void {
        auto* buffer{ reflection.GetConstantBufferByName( binding.mName.c_str() ) };
        D3D12_SHADER_BUFFER_DESC description{};
        ThrowIfFailed( buffer->GetDesc( &description ) );
        binding.mSize = description.Size;

        for ( UINT index{}; index < description.Variables; ++index ) {
            D3D12_SHADER_VARIABLE_DESC variable{};
            ThrowIfFailed( buffer->GetVariableByIndex( index )->GetDesc( &variable ) );
            binding.mFields.push_back( { .mName = variable.Name, .mOffset = variable.StartOffset, .mSize = variable.Size } );
        }
    }

    static auto ReadBindings( ID3D12ShaderReflection& reflection, const UINT count, const eastl::string& sourceName, ShaderInterface& result ) -> void {
        for ( UINT index{}; index < count; ++index ) {
            D3D12_SHADER_INPUT_BIND_DESC source{};
            ThrowIfFailed( reflection.GetResourceBindingDesc( index, &source ) );

            ShaderBinding binding{
                .mName = source.Name,
                .mType = GetResourceType( source, sourceName ),
                .mSet = source.Space,
                .mBinding = source.BindPoint,
                .mCount = source.BindCount == UINT_MAX ? 0 : source.BindCount,
            };

            if ( binding.mType == ResourceType::eConstantBuffer ) {
                ReadConstantBuffer( reflection, binding );
            }

            result.mBindings.push_back( eastl::move( binding ) );
        }
    }

    static auto ReadVertexInputs( ID3D12ShaderReflection& reflection, const UINT count, ShaderInterface& result ) -> void {
        for ( UINT index{}; index < count; ++index ) {
            D3D12_SIGNATURE_PARAMETER_DESC input{};
            ThrowIfFailed( reflection.GetInputParameterDesc( index, &input ) );

            // Such as SV_VertexID, which the pipeline makes.
            if ( input.SystemValueType != D3D_NAME_UNDEFINED ) {
                continue;
            }

            result.mVertexInputs.push_back( {
                .mName = input.SemanticName,
                .mSemanticIndex = input.SemanticIndex,
                .mLocation = input.Register,
                .mFormat = GetVertexFormat( input ),
            } );
        }

        eastl::sort( result.mVertexInputs.begin(), result.mVertexInputs.end(), []( const ShaderVertexInput& left, const ShaderVertexInput& right ) {
            return left.mLocation < right.mLocation;
        } );
    }

    auto ReflectDxil( const eastl::span<const u8> code, const eastl::string& sourceName ) -> ShaderInterface {
        ComPtr<IDxcUtils> utilities{};
        ThrowIfFailed( DxcCreateInstance( CLSID_DxcUtils, IID_PPV_ARGS( &utilities ) ) );

        const DxcBuffer buffer{ .Ptr = code.data(), .Size = code.size(), .Encoding = DXC_CP_ACP };
        ComPtr<ID3D12ShaderReflection> reflection{};

        if ( FAILED( utilities->CreateReflection( &buffer, IID_PPV_ARGS( &reflection ) ) ) ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "'{}' can't be reflected: it was compiled without the data for it ( -Qstrip_reflect ), or it is a ray-tracing library, whose layouts are made by hand.", sourceName ) );
        }

        D3D12_SHADER_DESC description{};
        ThrowIfFailed( reflection->GetDesc( &description ) );

        ShaderInterface result{};
        reflection->GetThreadGroupSize( &result.mThreadGroupSize.x, &result.mThreadGroupSize.y, &result.mThreadGroupSize.z );
        ReadBindings( *reflection.Get(), description.BoundResources, sourceName, result );

        if ( D3D12_SHVER_GET_TYPE( description.Version ) == D3D12_SHVER_VERTEX_SHADER ) {
            ReadVertexInputs( *reflection.Get(), description.InputParameters, result );
        }

        return result;
    }
}// namespace mikoto::renderer::d3d12

#endif
