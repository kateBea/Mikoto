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

#ifndef MIKOTO_RENDERER_RHI_VULKAN_VULKAN_SHADER_HH
#define MIKOTO_RENDERER_RHI_VULKAN_VULKAN_SHADER_HH

#include <mutex>

#include <EASTL/string.h>

#include <volk.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/Reflection.hh>
#include <Renderer/Rhi/Shader.hh>

namespace mikoto::renderer::vulkan {

    /** A Vulkan shader module from SPIR-V, or from GLSL compiled to SPIR-V with shaderc. */
    class Shader final : public rhi::IShaderModule {
    public:
        explicit Shader( const renderer::rhi::ShaderModuleCreateDescription& desc );

        auto DumpShaderCode() -> void override;

        MKT_NODISCARD auto GetType() const -> rhi::ShaderType override;

        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType object ) -> renderer::rhi::Object override;
        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType object ) const -> renderer::rhi::Object override;

        MKT_NODISCARD auto GetPipelineInfo() const -> const VkPipelineShaderStageCreateInfo&;
        MKT_NODISCARD auto GetSourceName() const -> const eastl::string&;

        MKT_NODISCARD auto GetInterface() const -> const rhi::ShaderInterface& override;
        MKT_NODISCARD auto GetContents() const -> const void* override;
        MKT_NODISCARD auto GetContentsByteSize() const -> core::usize override;

        ~Shader() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

        auto CheckStage() -> void;
        auto CompileGlsl() -> void;
        auto CreateModule() -> void;

    private:
        eastl::string mEntryPoint{};
        eastl::string mSourceName{};
        rhi::ShaderType mStage{ rhi::ShaderType::eInvalid };
        rhi::ShaderLanguage mLanguage{ rhi::ShaderLanguage::eInvalid };

        eastl::string mGlslSource{};
        eastl::vector<core::u32> mSpirv{};

        VkShaderModule mModule{};
        VkPipelineShaderStageCreateInfo mStageCreateInfo{};

        // Read when first asked for.
        mutable std::once_flag mReflected{};
        mutable rhi::ShaderInterface mInterface{};

#if !defined( NDEBUG )
        eastl::string mShaderCode{};
#endif
    };
}

#endif// MIKOTO_RENDERER_RHI_VULKAN_VULKAN_SHADER_HH

