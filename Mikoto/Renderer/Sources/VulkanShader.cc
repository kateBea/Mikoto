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

#include <cstring>
#include <fstream>
#include <filesystem>

#include <shaderc/shaderc.hpp>

#include <spirv_glsl.hpp>

#if defined( MKT_USE_PACKAGED_SPIRV_REFLECT )
#include <spirv-reflect/spirv_reflect.h>
#else
#include <spirv_reflect.h>
#endif

#include <volk.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Platform.hh>
#include <Core/Profiler.hh>
#include <Core/Exception.hh>

#include <Logging/Assert.hh>
#include <Logging/Logger.hh>

#include <Renderer/Rhi/Vulkan/VulkanDevice.hh>
#include <Renderer/Rhi/Vulkan/VulkanShader.hh>
#include <Renderer/Rhi/Vulkan/VulkanHelpers.hh>
#include <Renderer/Rhi/Vulkan/VulkanReflection.hh>

namespace mikoto::renderer::vulkan {

    using namespace mikoto::core;
    using namespace mikoto::memory;
    using namespace mikoto::renderer::rhi;

    MKT_NODISCARD static auto GetShaderCShaderKind( renderer::rhi::ShaderType stage, shaderc_shader_kind& kind ) -> bool {
        MKT_BEGIN_PROFILER();

        switch ( stage ) {
            case renderer::rhi::ShaderType::eVertex:
                kind = shaderc_vertex_shader;
                return true;
            case renderer::rhi::ShaderType::ePixel:
                kind = shaderc_fragment_shader;
                return true;
            case renderer::rhi::ShaderType::eCompute:
                kind = shaderc_compute_shader;
                return true;
            case renderer::rhi::ShaderType::eGeometry:
                kind = shaderc_geometry_shader;
                return true;
            case renderer::rhi::ShaderType::eHull:
                kind = shaderc_tess_control_shader;
                return true;
            case renderer::rhi::ShaderType::eDomain:
                kind = shaderc_tess_evaluation_shader;
                return true;
            case renderer::rhi::ShaderType::eRayGeneration:
                kind = shaderc_raygen_shader;
                return true;
            case renderer::rhi::ShaderType::eIntersection:
                kind = shaderc_intersection_shader;
                return true;
            case renderer::rhi::ShaderType::eAnyHit:
                kind = shaderc_anyhit_shader;
                return true;
            case renderer::rhi::ShaderType::eClosestHit:
                kind = shaderc_closesthit_shader;
                return true;
            case renderer::rhi::ShaderType::eMiss:
                kind = shaderc_miss_shader;
                return true;
            case renderer::rhi::ShaderType::eTask:
                kind = shaderc_task_shader;
                return true;
            case renderer::rhi::ShaderType::eMesh:
                kind = shaderc_mesh_shader;
                return true;
            case renderer::rhi::ShaderType::eInvalid:
            case renderer::rhi::ShaderType::eCount:
                return false;
        }

        return false;
    }

    MKT_NODISCARD static auto GetGlslFromSpirv( const core::u32* ptr, core::usize wordCount, core::cstr shaderPath ) -> eastl::string {
        MKT_BEGIN_PROFILER();

        try {
            // SPIRV-Cross parses in its constructor and counts u32 words, not
            // bytes. Keep parsing inside the handler too: this optional debug
            // representation must not abort startup if decompilation fails.
            spirv_cross::CompilerGLSL glslCompiler( ptr, wordCount );

            spirv_cross::CompilerGLSL::Options options{};
            options.version = 450;
            options.es = false;
            options.vulkan_semantics = true;
            glslCompiler.set_common_options( options );

            return glslCompiler.compile().c_str();
        } catch ( const spirv_cross::CompilerError& e ) {
            MKT_CORE_LOGGER_ERROR( "Cannot decompile Vulkan shader '{}' ({} SPIR-V words): {}", shaderPath, wordCount, e.what() );
        }

        return {};
    }

    Shader::Shader( const renderer::rhi::ShaderModuleCreateDescription& desc )
        : mEntryPoint{ desc.mEntryPoint }, mSourceName{ desc.mSourceName.empty() ? "<memory>" : desc.mSourceName }, mStage{ desc.mType }, mLanguage{ desc.mLanguage } {
        MKT_BEGIN_PROFILER();

        // Copied: the caller's contents only live until CreateShader returns.
        const auto* bytes{ static_cast<const char*>( desc.mShaderContents ) };

        switch ( mLanguage ) {
            case renderer::rhi::ShaderLanguage::eGLSL:
                mGlslSource.assign( bytes, bytes + desc.mShaderContentsSize );
                break;
            case renderer::rhi::ShaderLanguage::eSPIRV:
                if ( desc.mShaderContentsSize % sizeof( core::u32 ) != 0 ) {
                    MKT_THROW_INVALID_ARGUMENT( string::Format( "SPIR-V for '{}' is not a whole number of words.", mSourceName ) );
                }

                mSpirv.resize( desc.mShaderContentsSize / sizeof( core::u32 ) );
                std::memcpy( mSpirv.data(), bytes, desc.mShaderContentsSize );
                break;
            default:
                MKT_THROW_INVALID_ARGUMENT( string::Format( "Vulkan shaders take SPIR-V or GLSL ('{}').", mSourceName ) );
        }
    }

    auto Shader::DumpShaderCode() -> void {
        MKT_BEGIN_PROFILER();
#if !defined( NDEBUG )
        MKT_COLOR_PRINT_FORMATTED_FLUSH( MKT_FMT_COLOR_AQUA, "{}", mShaderCode );
#endif
    }

    auto Shader::GetNativeHandle( renderer::rhi::ObjectType object ) -> renderer::rhi::Object {
        return object == renderer::rhi::ObjectType::Vk_Shader ? renderer::rhi::Object{ mModule } : renderer::rhi::Object{ nullptr };
    }

    auto Shader::GetNativeHandle( renderer::rhi::ObjectType object ) const -> renderer::rhi::Object {
        return object == renderer::rhi::ObjectType::Vk_Shader ? renderer::rhi::Object{ mModule } : renderer::rhi::Object{ nullptr };
    }

    auto Shader::GetPipelineInfo() const -> const VkPipelineShaderStageCreateInfo& {
        if ( !mIsAllocated || mModule == VK_NULL_HANDLE ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot use Vulkan shader '{}' in a pipeline: its initialization did not succeed.", mSourceName ).c_str() );
        }

        return mStageCreateInfo;
    }

    auto Shader::GetSourceName() const -> const eastl::string& {
        return mSourceName;
    }

    auto Shader::GetInterface() const -> const rhi::ShaderInterface& {
        MKT_BEGIN_PROFILER();
        std::call_once( mReflected, [this] {
            mInterface = ReflectSpirv( mSpirv, mEntryPoint, mSourceName );
        } );
        return mInterface;
    }

    auto Shader::GetContents() const -> const void* {
        return mSpirv.empty() ? nullptr : mSpirv.data();
    }

    auto Shader::GetContentsByteSize() const -> core::usize {
        return MKT_VECTOR_SIZE_BYTES( mSpirv );
    }

    auto Shader::Initialize() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( mLanguage == renderer::rhi::ShaderLanguage::eGLSL ) {
            CompileGlsl();
        }

        CheckStage();
        CreateModule();

        mIsAllocated = mModule != VK_NULL_HANDLE;

        if ( !mIsAllocated ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Vulkan shader '{}' failed to initialize (entry point '{}').", mSourceName, mEntryPoint ).c_str() );
        }
    }

    auto Shader::CompileGlsl() -> void {
        MKT_BEGIN_PROFILER();

        shaderc_shader_kind shaderKind{};

        if ( mGlslSource.empty() || !GetShaderCShaderKind( mStage, shaderKind ) ) {
            MKT_THROW_INVALID_ARGUMENT( string::Format( "Cannot compile GLSL shader '{}': empty source or unsupported stage.", mSourceName ) );
        }

        shaderc::Compiler compiler{};
        shaderc::CompileOptions options{};
        options.SetSourceLanguage( shaderc_source_language_glsl );
        options.SetTargetEnvironment( shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3 );
        options.SetTargetSpirv( shaderc_spirv_version_1_6 );

        // Without it, optimizing drops the names reflection looks things up by.
        options.SetGenerateDebugInfo();

#if MIKOTO_DEBUG
        options.SetOptimizationLevel( shaderc_optimization_level_zero );
#else
        options.SetOptimizationLevel( shaderc_optimization_level_performance );
#endif

        const auto result{ compiler.CompileGlslToSpv( mGlslSource.data(), mGlslSource.size(), shaderKind, mSourceName.c_str(), mEntryPoint.c_str(), options ) };

        if ( result.GetCompilationStatus() != shaderc_compilation_status_success || result.cbegin() == result.cend() ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "GLSL compilation failed for '{}':\n{}", mSourceName, result.GetErrorMessage() ) );
        }

        mSpirv.assign( result.cbegin(), result.cend() );

#if !defined( NDEBUG )
        mShaderCode = mGlslSource;
#endif

        mGlslSource.clear();
        mGlslSource.shrink_to_fit();
    }

    auto Shader::CheckStage() -> void {
#if MIKOTO_DEBUG
        // Trust the module over the caller: reflect its stage and correct a mismatch.
        SpvReflectShaderModule module{};

        if ( spvReflectCreateShaderModule( MKT_VECTOR_SIZE_BYTES( mSpirv ), mSpirv.data(), &module ) == SPV_REFLECT_RESULT_SUCCESS ) {
            const auto* entry{ spvReflectGetEntryPoint( &module, mEntryPoint.c_str() ) };
            const auto stage{ core::as<VkShaderStageFlagBits>( entry ? entry->shader_stage : module.shader_stage ) };

            if ( GetShaderModuleStage( mStage ) != stage ) {
                mStage = GetShaderModuleStage( stage );
                MKT_CORE_LOGGER_WARN( "Specified wrong stage for shader {}. Changed to right type.", mSourceName.c_str() );
            }

            spvReflectDestroyShaderModule( &module );
        }
#endif
    }

    auto Shader::CreateModule() -> void {
        MKT_BEGIN_PROFILER();

        VkShaderModuleCreateInfo moduleCreateInfo{ initializers::ShaderModuleCreateInfo() };
        moduleCreateInfo.codeSize = MKT_VECTOR_SIZE_BYTES( mSpirv );
        moduleCreateInfo.pCode = mSpirv.data();

        MKT_VK_CHECK( vkCreateShaderModule(
            core::checked_cast<Device*>( mDevice )->GetDevice(),
            MKT_ADDRESSOF( moduleCreateInfo ),
            nullptr,
            MKT_ADDRESSOF( mModule ) ) );

        mStageCreateInfo = initializers::PipelineShaderStageCreateInfo();
        mStageCreateInfo.stage = GetShaderModuleStage( mStage );
        mStageCreateInfo.module = mModule;
        mStageCreateInfo.pName = mEntryPoint.c_str();

#if !defined( NDEBUG )
        if ( mShaderCode.empty() ) {
            mShaderCode = GetGlslFromSpirv( mSpirv.data(), mSpirv.size(), mSourceName.c_str() );
        }
#endif
    }

    auto Shader::Destroy() -> void {
        MKT_BEGIN_PROFILER();
        vkDestroyShaderModule( core::checked_cast<Device*>( mDevice )->GetDevice(), mModule, nullptr );
        mIsAllocated = false;
    }

    Shader::~Shader() {
        MKT_BEGIN_PROFILER();

        if ( mIsAllocated ) {
            Destroy();
        }
    }

    auto Shader::GetType() const -> rhi::ShaderType {
        return mStage;
    }
}