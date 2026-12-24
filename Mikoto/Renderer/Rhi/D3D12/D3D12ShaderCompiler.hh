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

#ifndef MIKOTO_RENDERER_RHI_D3D12_D3D12_SHADER_COMPILER_HH
#define MIKOTO_RENDERER_RHI_D3D12_D3D12_SHADER_COMPILER_HH

#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Platform.hh>

#include <Renderer/Rhi/Types.hh>

#if defined(MIKOTO_PLATFORM_WINDOWS)

#include <Platform/Windows/Windows.hh>

#include <dxcapi.h>
#include <wrl.h>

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

        auto StripDebug( bool value = true ) -> ShaderCompileDescription&;
        auto WarningsAsErrors( bool value = true ) -> ShaderCompileDescription&;
        auto UseExecutionReordering( bool value = true ) -> ShaderCompileDescription&;
    };

    // https://github.com/microsoft/DirectXShaderCompiler/wiki/Using-dxc.exe-and-dxcompiler.dll
    class ShaderCompiler final {
    public:
        explicit ShaderCompiler();

        DISABLE_COPY_AND_MOVE_FOR( ShaderCompiler );

        /** Safe from any thread: each call has its own DXC objects. */
        MKT_NODISCARD auto Compile( const ShaderCompileDescription& desc ) const -> Microsoft::WRL::ComPtr<IDxcBlob>;

        /** Whether the DXC in use targets Shader Model 6.9. */
        MKT_NODISCARD static auto SupportsShaderModel6_9() -> bool;

    private:
        // [Internal constants]

        // DXC 1.9 is the first release whose Shader Model 6.9 is final ( DXR 1.2 hit objects ).
        static constexpr UINT32 kShaderModel6_9CompilerMajor{ 1 };
        static constexpr UINT32 kShaderModel6_9CompilerMinor{ 9 };

        // Ray-tracing libraries whose source uses hit objects.
        static constexpr const wchar_t *kReorderingLibraryProfile{ L"lib_6_9" };

    private:
        // Shader profiles
        ankerl::unordered_dense::map<rhi::ShaderType, eastl::wstring> mProfiles{};
    };
}// namespace mikoto::renderer::d3d12

#endif

#endif// MIKOTO_RENDERER_RHI_D3D12_D3D12_SHADER_COMPILER_HH
