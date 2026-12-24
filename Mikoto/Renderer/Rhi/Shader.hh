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

#ifndef MIKOTO_RENDERER_RHI_SHADER_HH
#define MIKOTO_RENDERER_RHI_SHADER_HH

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Resource.hh>

#include <Filesystem/File.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/DeviceObject.hh>

namespace mikoto::renderer::rhi {

    /**
     * Creation parameters for a shader module. Backends take native code only: SPIR-V
     * or GLSL for Vulkan and OpenGL, HLSL or DXIL for D3D12, HLSL for D3D11. The
     * renderer's ShaderLibrary produces it from shader sources.
     */
    struct ShaderModuleCreateDescription {
        /** Text languages are UTF-8; the contents need only live until CreateShader returns. */
        const void* mShaderContents{};
        core::usize mShaderContentsSize{};

        ShaderType mType{ ShaderType::eInvalid };
        ShaderLanguage mLanguage{ ShaderLanguage::eInvalid };

        eastl::string mEntryPoint{ "main" };

        /** Shown in diagnostics and debuggers; usually the source path. */
        eastl::string mSourceName{};

        auto SetSourceName( eastl::string_view name ) -> ShaderModuleCreateDescription&;
        auto SetStage( ShaderType stage ) -> ShaderModuleCreateDescription&;
        auto SetLanguage( ShaderLanguage language ) -> ShaderModuleCreateDescription&;
        auto SetEntryPoint( eastl::string_view name ) -> ShaderModuleCreateDescription&;
        auto SetContents( filesystem::FileHandle file ) -> ShaderModuleCreateDescription&;
        auto SetContents( const void* contents, core::usize contentsByteSize ) -> ShaderModuleCreateDescription&;
    };

    struct ShaderInterface;

    /**
     * Backend-independent shader module used by pipeline descriptions.
     */
    class IShaderModule : public DeviceObject {
    public:
        /**
         * Emits a human-readable representation of the shader, when supported.
         */
        virtual auto DumpShaderCode() -> void = 0;

        /**
         * Returns the shader stage represented by this module.
         */
        MKT_NODISCARD virtual auto GetType() const -> ShaderType = 0;

        /** What the shader expects of its pipeline ( Reflection.hh ), read from the compiled code the first
         * time someone asks. On Vulkan and D3D12; the other backends throw. */
        MKT_NODISCARD virtual auto GetInterface() const -> const ShaderInterface& = 0;

        /**
         * Returns module bytes when the implementation retains them.
         */
        MKT_NODISCARD virtual auto GetContents() const -> const void* = 0;

        /**
         * Returns the retained module byte count.
         */
        MKT_NODISCARD virtual auto GetContentsByteSize() const -> core::usize = 0;

        /**
         * Destroys the shader module.
         */
        ~IShaderModule() override = default;
    };

    using ShaderModuleHandle = core::Ref<IShaderModule>;
}

#endif// MIKOTO_RENDERER_RHI_SHADER_HH

