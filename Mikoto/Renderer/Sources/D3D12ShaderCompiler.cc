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

#include <filesystem>
#include <fstream>
#include <utility>

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Platform.hh>
#include <Core/Profiler.hh>
#include <Core/Exception.hh>

#include <Logging/Logger.hh>

#include <Filesystem/Path.hh>
#include <Filesystem/CacheDirectories.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

#include <Platform/Windows/Windows.hh>

#include <Renderer/Rhi/D3D12/Direct3D12Helpers.hh>
#include <Renderer/Rhi/D3D12/D3D12ShaderCompiler.hh>

namespace mikoto::renderer::d3d12 {

    using namespace mikoto::core;
    using namespace mikoto::filesystem;
    using namespace mikoto::renderer::rhi;

    static auto GetDebugSymbolsDirectory( const ShaderCompileDescription& desc ) -> filesystem::Path {
        if ( !desc.mDebugSymbolsDirectory.empty() ) {
            return filesystem::Path{ desc.mDebugSymbolsDirectory };
        }

        const auto shaders{ CacheDirectories::GetUserDirectory( CacheDirectories::kShadersFolder ) };
        return filesystem::Path{ shaders.GetPathTyped<std::filesystem::path>() / "D3D12" / "Symbols" };
    }

    auto ShaderCompileDescription::SetSource( eastl::string_view value ) -> ShaderCompileDescription& {
        mSource = value;
        return *this;
    }

    auto ShaderCompileDescription::SetSourceName( eastl::string_view value ) -> ShaderCompileDescription& {
        mSourceName = value;
        return *this;
    }

    auto ShaderCompileDescription::SetDebugSymbolsDirectory( eastl::string_view value ) -> ShaderCompileDescription& {
        mDebugSymbolsDirectory = value;
        return *this;
    }

    auto ShaderCompileDescription::SetEntryPoint( eastl::string_view value ) -> ShaderCompileDescription& {
        mEntryPoint = value;
        return *this;
    }

    auto ShaderCompileDescription::SetProfile( renderer::rhi::ShaderType value ) -> ShaderCompileDescription& {
        mShaderType = value;
        return *this;
    }

    auto ShaderCompileDescription::AddDefinition( eastl::string_view key, eastl::string_view value ) -> ShaderCompileDescription& {
        MKT_BEGIN_PROFILER();
        mDefinitions[eastl::string{ key }] = eastl::string{ value };
        return *this;
    }

    auto ShaderCompileDescription::EnableDebug( bool value ) -> ShaderCompileDescription& {
        mEnableDebug = value;
        return *this;
    }

    auto ShaderCompileDescription::SkipOptimizations( bool value ) -> ShaderCompileDescription& {
        mSkipOptimizations = value;
        return *this;
    }

    auto ShaderCompileDescription::OptimizationLevel3( bool value ) -> ShaderCompileDescription& {
        mOptimizationLevel3 = value;
        return *this;
    }

    auto ShaderCompileDescription::StripDebug( bool value ) -> ShaderCompileDescription& {
        mStripDebug = value;
        return *this;
    }

    auto ShaderCompileDescription::WarningsAsErrors( bool value ) -> ShaderCompileDescription& {
        mWarningsAsErrors = value;
        return *this;
    }

    auto ShaderCompileDescription::UseExecutionReordering( bool value ) -> ShaderCompileDescription& {
        mUsesExecutionReordering = value;
        return *this;
    }

    auto ShaderCompiler::SupportsShaderModel6_9() -> bool {
        Microsoft::WRL::ComPtr<IDxcCompiler3> compiler{};
        Microsoft::WRL::ComPtr<IDxcVersionInfo> version{};
        UINT32 major{};
        UINT32 minor{};

        if ( FAILED( DxcCreateInstance( CLSID_DxcCompiler, IID_PPV_ARGS( &compiler ) ) ) || FAILED( compiler.As( &version ) ) ||
             FAILED( version->GetVersion( &major, &minor ) ) ) {
            return false;
        }

        return major > kShaderModel6_9CompilerMajor ||
               ( major == kShaderModel6_9CompilerMajor && minor >= kShaderModel6_9CompilerMinor );
    }

    ShaderCompiler::ShaderCompiler() {
        // Shader model 6.6 brought the bindless heaps
        mProfiles = {
            { renderer::rhi::ShaderType::eTask, L"as_6_8" },
            { renderer::rhi::ShaderType::eMesh, L"ms_6_8" },
            { renderer::rhi::ShaderType::eVertex, L"vs_6_8" },
            { renderer::rhi::ShaderType::ePixel, L"ps_6_8" },
            { renderer::rhi::ShaderType::eGeometry, L"gs_6_8" },
            { renderer::rhi::ShaderType::eHull, L"hs_6_8" },
            { renderer::rhi::ShaderType::eDomain, L"ds_6_8" },
            { renderer::rhi::ShaderType::eCompute, L"cs_6_8" },
            { renderer::rhi::ShaderType::eRayGeneration, L"lib_6_8" },
            { renderer::rhi::ShaderType::eMiss, L"lib_6_8" },
            { renderer::rhi::ShaderType::eClosestHit, L"lib_6_8" }
        };
    }

    auto ShaderCompiler::Compile( const ShaderCompileDescription& desc ) const -> Microsoft::WRL::ComPtr<IDxcBlob> {
        MKT_BEGIN_PROFILER();

        // DXC objects must be created and used on the compiling thread.
        // https://github.com/microsoft/DirectXShaderCompiler/wiki/Using-dxc.exe-and-dxcompiler.dll#dxcompiler-dll-interface
        Microsoft::WRL::ComPtr<IDxcCompiler3> compiler{};
        Microsoft::WRL::ComPtr<IDxcUtils> utilities{};
        Microsoft::WRL::ComPtr<IDxcIncludeHandler> includeHandler{};

        ThrowIfFailed( DxcCreateInstance( CLSID_DxcCompiler, IID_PPV_ARGS( &compiler ) ) );
        ThrowIfFailed( DxcCreateInstance( CLSID_DxcUtils, IID_PPV_ARGS( &utilities ) ) );
        ThrowIfFailed( utilities->CreateDefaultIncludeHandler( &includeHandler ) );

        DxcBuffer sourceBuffer{};
        sourceBuffer.Ptr = desc.mSource.data();
        sourceBuffer.Size = desc.mSource.size();
        sourceBuffer.Encoding = DXC_CP_UTF8;

        // Owns the UTF-16 strings so the LPCWSTR pointers stored in
        // 'arguments' remain valid for the duration of the Compile() call.
        eastl::vector<eastl::wstring> argsStorage{};

        // Array of pointers passed to IDxcCompiler3::Compile().
        eastl::vector<LPCWSTR> arguments{};

        auto AddArgument = [&]( eastl::wstring arg ) {
            argsStorage.emplace_back( eastl::move( arg ) );
        };

        // Source name (optional) for debug output
        if ( !desc.mSourceName.empty() ) {
            AddArgument( string::ToWide( desc.mSourceName ) );
        }

        // Entry point name
        const bool library{ desc.mShaderType == renderer::rhi::ShaderType::eRayGeneration ||
                            desc.mShaderType == renderer::rhi::ShaderType::eMiss || desc.mShaderType == renderer::rhi::ShaderType::eClosestHit };

        if ( !library ) {
            AddArgument( L"-E" );
            AddArgument( string::ToWide( desc.mEntryPoint ) );
        }

        // Shader profile. Shader Model 6.8 is the baseline; a ray-tracing library that uses
        // hit objects ( shader execution reordering ) needs 6.9.
        AddArgument( L"-T" );

        if ( library && desc.mUsesExecutionReordering ) {
            AddArgument( kReorderingLibraryProfile );
        }
        else {
            AddArgument( mProfiles.at( desc.mShaderType ).c_str() );
        }

        // Macro definitions
        for ( const auto& [key, value]: desc.mDefinitions ) {
            AddArgument( L"-D" );
            AddArgument( string::ToWide( key + "=" + value ) );
        }

        // Save symbols separately: embedded ILDB triggers invalid debug-scope
        // diagnostics during PSO creation on the current D3D12 runtime.
        // https://github.com/microsoft/DirectXShaderCompiler/wiki/Using-dxc.exe-and-dxcompiler.dll#pdbs
        if ( desc.mEnableDebug ) {
            AddArgument( DXC_ARG_DEBUG );
            AddArgument( L"-Fd" );
            AddArgument( string::ToWide( GetDebugSymbolsDirectory( desc ).GetPath() ) + L"\\" );
        }

        if ( desc.mSkipOptimizations ) {
            AddArgument( DXC_ARG_SKIP_OPTIMIZATIONS );
        }

        else if ( desc.mOptimizationLevel3 ) {
            AddArgument( DXC_ARG_OPTIMIZATION_LEVEL3 );
        }

        if ( desc.mStripDebug ) {
            AddArgument( L"-Qstrip_debug" );
        }

        if ( desc.mWarningsAsErrors ) {
            AddArgument( L"-WX" );
        }

        for ( const auto& item: argsStorage ) {
            arguments.emplace_back( item.data() );
        }

        Microsoft::WRL::ComPtr<IDxcResult> result{};
        HRESULT hr{ compiler->Compile(
            &sourceBuffer,
            arguments.data(),
            core::as<UINT>( arguments.size() ),
            includeHandler.Get(),
            IID_PPV_ARGS( &result ) ) };

        ThrowIfFailed( hr );
        ThrowIfFailed( result->GetStatus( &hr ) );

        Microsoft::WRL::ComPtr<IDxcBlobUtf8> errors{};
        result->GetOutput(
            DXC_OUT_ERRORS,
            IID_PPV_ARGS( &errors ),
            nullptr );

        if ( errors && errors->GetStringLength() != 0 ) {
            eastl::string msg{ errors->GetStringPointer() };
            MKT_CORE_LOGGER_ERROR( "DxC compile errors: {}", msg.c_str() );
        }

        Microsoft::WRL::ComPtr<IDxcBlob> shader{};

        if ( SUCCEEDED( hr ) ) {
            result->GetOutput( DXC_OUT_OBJECT, IID_PPV_ARGS( &shader ), nullptr );
        }
        else {
            MKT_CORE_LOGGER_ERROR( "Failed to invoke DXC compiler." );
        }

        ThrowIfFailed( hr );

        if ( !shader ) {
            MKT_THROW_RUNTIME_ERROR( "DXC did not produce shader bytecode." );
        }

        // Use DXC's generated name so PIX can locate the matching PDB from ILDN.
        // Symbol I/O must not discard a successfully compiled shader.
        if ( desc.mEnableDebug ) {
            Microsoft::WRL::ComPtr<IDxcBlob> symbols{};
            Microsoft::WRL::ComPtr<IDxcBlobUtf16> symbolsName{};
            ThrowIfFailed( result->GetOutput( DXC_OUT_PDB, IID_PPV_ARGS( &symbols ), &symbolsName ) );

            if ( symbols && symbolsName ) {
                std::error_code error{};
                const auto symbolsPath{ GetDebugSymbolsDirectory( desc ).GetPathTyped<std::filesystem::path>() / std::filesystem::path{ symbolsName->GetStringPointer() }.filename() };
                
                std::filesystem::create_directories( symbolsPath.parent_path(), error );
                std::ofstream file{ symbolsPath, std::ios::binary | std::ios::trunc };
                file.write( static_cast<const char*>( symbols->GetBufferPointer() ), static_cast<std::streamsize>( symbols->GetBufferSize() ) );
                file.close();

                if ( error || !file ) {
                    MKT_CORE_LOGGER_WARN( "Cannot store shader symbols '{}'.", symbolsPath.string() );
                }
            }
        }

        return shader;
    }
}// namespace mikoto::renderer::d3d12

#endif
