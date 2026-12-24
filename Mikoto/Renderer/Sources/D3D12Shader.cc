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

#include <EASTL/array.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Platform.hh>
#include <Core/Profiler.hh>
#include <Core/Exception.hh>

#include <Logging/Assert.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/Shader.hh>
#include <Renderer/Rhi/GpuDevice.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

// D3D12 extension library.
#include <Platform/Windows/Windows.hh>

#include <d3dcompiler.h>
#include <directx/d3d12.h>
#include <dxcapi.h>
#include <dxgi1_6.h>
#include <dxgidebug.h>
#include <wrl.h>

#include <Renderer/Rhi/D3D12/D3D12Shader.hh>
#include <Renderer/Rhi/D3D12/D3D12Device.hh>
#include <Renderer/Rhi/D3D12/D3D12Reflection.hh>
#include <Renderer/Rhi/D3D12/Direct3D12Helpers.hh>
#include <Renderer/Rhi/D3D12/Direct3D12Libraries.hh>

namespace mikoto::renderer::d3d12 {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    Shader::Shader( const rhi::ShaderModuleCreateDescription& desc )
        : mEntryPoint{ desc.mEntryPoint }, mStage{ desc.mType }, mLanguage{ desc.mLanguage }, mSourceName{ desc.mSourceName } {
        MKT_BEGIN_PROFILER();
        if ( mLanguage == ShaderLanguage::eDXIL ) {
            Microsoft::WRL::ComPtr<IDxcUtils> utils{};
            ThrowIfFailed( DxcCreateInstance( CLSID_DxcUtils, IID_PPV_ARGS( &utils ) ) );
            Microsoft::WRL::ComPtr<IDxcBlobEncoding> blob{};
            ThrowIfFailed( utils->CreateBlob( desc.mShaderContents,
                static_cast<UINT32>( desc.mShaderContentsSize ), DXC_CP_ACP, &blob ) );
            mBytecode = blob;
        } else if ( desc.mShaderContents && desc.mShaderContentsSize ) {
            mSource.assign( static_cast<const char*>( desc.mShaderContents ), desc.mShaderContentsSize );
        }
    }

    auto Shader::DumpShaderCode() -> void {
        MKT_BEGIN_PROFILER();
#if !defined( NDEBUG )
        MKT_COLOR_PRINT_FORMATTED_FLUSH( MKT_FMT_COLOR_AQUA, "{}", mShaderCode );
#endif
    }

    auto Shader::GetNativeHandle( rhi::ObjectType object ) -> rhi::Object {
        MKT_BEGIN_PROFILER();
        return renderer::rhi::IShaderModule::GetNativeHandle( object );
    }

    auto Shader::GetNativeHandle( rhi::ObjectType object ) const -> rhi::Object {
        MKT_BEGIN_PROFILER();
        return renderer::rhi::IShaderModule::GetNativeHandle( object );
    }

    auto Shader::GetContents() const -> const void* {
        MKT_BEGIN_PROFILER();
        return mBytecode->GetBufferPointer();
    }

    auto Shader::GetContentsByteSize() const -> core::usize {
        MKT_BEGIN_PROFILER();
        return mBytecode->GetBufferSize();
    }

    auto Shader::GetInterface() const -> const rhi::ShaderInterface& {
        MKT_BEGIN_PROFILER();
        std::call_once( mReflected, [this] {
            mInterface = ReflectDxil( { static_cast<const core::u8*>( GetContents() ), GetContentsByteSize() }, mSourceName );
        } );
        return mInterface;
    }

    Shader::~Shader() {
        MKT_BEGIN_PROFILER();

        if ( mIsAllocated ) {
            Destroy();
        }
    }

    auto Shader::Destroy() -> void {
        MKT_BEGIN_PROFILER();
        mIsAllocated = false;
    }

    auto Shader::Initialize() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        switch ( mLanguage ) {
            case renderer::rhi::ShaderLanguage::eHLSL:
                PrepareForHlsl();
                break;
            case renderer::rhi::ShaderLanguage::eDXIL:
                PrepareForDxIL();
                break;
            default:
                MKT_THROW_INVALID_ARGUMENT( "Unsupported shader language for D3D12 Shader." );
        }

        if ( !mIsAllocated ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "D3D12 shader '{}' failed to initialize (entry point '{}').", mSourceName, mEntryPoint ).c_str() );
        }
    }

    auto Shader::PrepareForDxIL() -> void {
        MKT_BEGIN_PROFILER();

        // Cached DXIL is ready for pipeline creation and never enters DXC.
        // https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_shader_bytecode
        mIsAllocated = mBytecode && mBytecode->GetBufferSize() != 0;
    }

    auto Shader::PrepareForHlsl() -> void {
        MKT_BEGIN_PROFILER();

        // The same rule as ShaderLibrary::UsesExecutionReordering, which generated this HLSL:
        // with reordering on, ray-tracing stages are written for Shader Model 6.9.
        const auto reordering{ rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines | rhi::GpuFeatureSupportFlagsBits::ShaderExecutionReordering };
        const bool usesReordering{ mDevice && mDevice->IsFeatureRequested( reordering ) && mDevice->IsFeatureSupported( reordering ) };

        auto description{ ShaderCompileDescription{}
            .SetSource( mSource )
            .SetSourceName( mSourceName )
            .SetEntryPoint( mEntryPoint )
            .SetProfile( mStage )
            .UseExecutionReordering( usesReordering )
#if !defined( NDEBUG )
            .EnableDebug()
#endif
            .WarningsAsErrors() };
        mBytecode = core::checked_cast<Device*>( mDevice )->GetShaderCompiler().Compile( description );

#if !defined( NDEBUG )
        mShaderCode = mSource;
#endif

        mIsAllocated = true;
    }

    auto Shader::GetType() const -> rhi::ShaderType {
        return mStage;
    }

    auto Shader::GetSourceName() const -> eastl::string_view {
        return mSourceName;
    }
}
#endif
