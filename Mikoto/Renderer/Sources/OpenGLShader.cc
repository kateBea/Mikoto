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

#include <array>
#include <string>
#include <climits>
#include <cstring>

#include <EASTL/utility.h>
#include <EASTL/algorithm.h>

#include <glm/glm.hpp>

#include <spirv_glsl.hpp>

#include <Core/Exception.hh>

#include <Renderer/Rhi/OpenGL/OpenGLShader.hh>
#include <Renderer/Rhi/OpenGL/OpenGLHelpers.hh>

namespace mikoto::renderer::opengl {

    auto Shader::GetType() const -> rhi::ShaderType {
        return mStage;
    }

    auto Shader::DumpShaderCode() -> void {
    }

    auto Shader::Name() const -> GLuint {
        return mName;
    }

    auto Shader::GetCombinedSamplers() const -> const eastl::vector<CombinedSamplerBinding> & {
        return mCombinedSamplers;
    }

    // The line that declares a uniform; nothing is written in its type if there is none.
    struct UniformDeclaration {
        core::usize mBegin{};
        core::usize mLength{};
        std::string mType{};
    };

    static auto FindDeclaration( const std::string &source, const eastl::string &name ) -> UniformDeclaration {
        const auto found{ source.find( std::string{ " " } + name.c_str() + ";" ) };

        if ( found == std::string::npos ) {
            return {};
        }

        const auto begin{ source.rfind( '\n', found ) + 1 };
        return { begin, source.find( '\n', found ) + 1 - begin, source.substr( begin, found - begin ) };
    }

    // A texture that a shader both reads and samples counts twice, and phones have 16 in a stage. Reading ignores the
    // sampler, so it can share the sampled one.
    static auto ShareSampledTextures( std::string &source, eastl::vector<CombinedSamplerBinding> &bindings ) -> void {
        const auto isShared{ [&source, &bindings]( const CombinedSamplerBinding &binding ) -> bool {
            if ( !binding.mDummySampler ) {
                return false;
            }

            const auto sampled{ eastl::find_if( bindings.begin(), bindings.end(), [&binding]( const CombinedSamplerBinding &other ) -> bool {
                return !other.mDummySampler && other.mTextureSet == binding.mTextureSet && other.mTextureSlot == binding.mTextureSlot;
            } ) };

            if ( sampled == bindings.end() ) {
                return false;
            }

            const auto own{ FindDeclaration( source, binding.mName ) };

            // Comparing samplers are of another type.
            if ( own.mType.empty() || own.mType != FindDeclaration( source, sampled->mName ).mType ) {
                return false;
            }

            source.erase( own.mBegin, own.mLength );

            for ( auto place{ source.find( binding.mName.c_str() ) }; place != std::string::npos; place = source.find( binding.mName.c_str(), place ) ) {
                source.replace( place, binding.mName.size(), sampled->mName.c_str() );
            }

            return true;
        } };

        // Every binding is looked at while all of them are still there.
        eastl::vector<CombinedSamplerBinding> left{};

        for ( const auto &binding: bindings ) {
            if ( !isShared( binding ) ) {
                left.push_back( binding );
            }
        }

        bindings = eastl::move( left );
    }

    Shader::Shader( const renderer::rhi::ShaderModuleCreateDescription &desc, eastl::shared_ptr<DeviceState> state )
        : mEntryPoint{ desc.mEntryPoint }, mStage{ desc.mType }, mLanguage{ desc.mLanguage }, mState{ eastl::move( state ) }, mByteSize{ desc.mShaderContentsSize }, mSourceName{ desc.mSourceName } {

        if ( !desc.mShaderContents || !mByteSize || mByteSize > INT_MAX ) {
            MKT_THROW_INVALID_ARGUMENT( "Empty or oversized OpenGL shader." );
        }

        mCode.resize( ( mByteSize + 3 ) / 4 );
        std::memcpy( mCode.data(), desc.mShaderContents, mByteSize );
    }

    Shader::~Shader() {
        Destroy();
    }

    auto Shader::GetInterface() const -> const rhi::ShaderInterface &{
        MKT_THROW_RUNTIME_ERROR( "Shader reflection is available on Vulkan and D3D12." );
    }

    auto Shader::GetContents() const -> const void * {
        return mCode.data();
    }

    auto Shader::GetContentsByteSize() const -> core::usize {
        return mByteSize;
    }

    auto Shader::Initialize() -> void {
        // Generated code arrives as OpenGL-targeted SPIR-V; GLSL is compiled as is.
        if ( mLanguage == renderer::rhi::ShaderLanguage::eSPIRV ) {
            CrossCompileSpirv();
        }

        if ( mLanguage != renderer::rhi::ShaderLanguage::eGLSL ) {
            Unsupported( "shader languages other than GLSL 460 and OpenGL-targeted SPIR-V" );
        }

        if ( mEntryPoint != "main" ) {
            Unsupported( "GLSL entry points other than main" );
        }

        mState->Perform( [shader = core::Ref<Shader>{ this }]() mutable {
            shader->Compile();
        } );
        mIsAllocated = true;
    }

    auto Shader::Compile() -> void {
        mName = glCreateShader( opengl::GetShaderModuleStage( mStage ) );

        const auto source{ static_cast<const GLchar *>( GetContents() ) };
        const GLint size{ static_cast<GLint>( mByteSize ) };
        glShaderSource( mName, 1, &source, &size );
        glCompileShader( mName );

        GLint compiled{};
        glGetShaderiv( mName, GL_COMPILE_STATUS, &compiled );

        if ( !compiled ) {
            GLint length{};
            glGetShaderiv( mName, GL_INFO_LOG_LENGTH, &length );
            eastl::string log( glm::max( length, 1 ), '\0' );
            glGetShaderInfoLog( mName, static_cast<GLsizei>( log.size() ), nullptr, log.data() );
            MKT_THROW_RUNTIME_ERROR( "OpenGL shader compilation failed for '" + mSourceName + "': " + log );
        }

        CheckError( "shader creation" );
    }

    auto Shader::CrossCompileSpirv() -> void {
        if ( mByteSize % sizeof( core::u32 ) != 0 || mCode.empty() ) {
            MKT_THROW_INVALID_ARGUMENT( "Invalid SPIR-V for an OpenGL shader." );
        }

        spirv_cross::CompilerGLSL compiler{ mCode.data(), mCode.size() };
        auto options{ compiler.get_common_options() };
        options.version = mState->mIsEs ? 320 : 460;
        options.es = mState->mIsEs;
        options.vulkan_semantics = false;
        options.emit_push_constant_as_uniform_buffer = true;
        options.vertex.support_nonzero_base_instance = false;

        // What glClipControl does on a desktop: the first row at the top, and depth from 0 to 1.
        options.vertex.flip_vert_y = mState->mIsEs;
        options.vertex.fixup_clipspace = mState->mIsEs;

        // Blocks are shared by both stages, so their numbers need the same precision.
        options.fragment.default_float_precision = spirv_cross::CompilerGLSL::Options::Highp;
        options.fragment.default_int_precision = spirv_cross::CompilerGLSL::Options::Highp;
        compiler.set_common_options( options );
        const auto resources{ compiler.get_shader_resources() };

        for ( const auto &resource: resources.push_constant_buffers ) {
            compiler.set_decoration( resource.id, spv::DecorationBinding, PipelineLayout::GetPushConstantBinding() );
            compiler.unset_decoration( resource.id, spv::DecorationDescriptorSet );
        }

        // A combined sampler array cannot represent arbitrary independent
        // texture/sampler array indexing. Keep that unsupported explicitly.

        for ( const auto &list: { resources.separate_images, resources.separate_samplers } ) {

            for ( const auto &resource: list ) {

                if ( !compiler.get_type( resource.type_id ).array.empty() ) {
                    Unsupported( "separate texture/sampler arrays in Slang shaders" );
                }
            }
        }

        const auto dummySampler{ compiler.build_dummy_sampler_for_combined_images() };
        compiler.build_combined_image_samplers();

        for ( const auto &pair: compiler.get_combined_image_samplers() ) {
            CombinedSamplerBinding binding{};
            binding.mTextureSlot = compiler.get_decoration( pair.image_id, spv::DecorationBinding );
            binding.mTextureSet = compiler.get_decoration( pair.image_id, spv::DecorationDescriptorSet );
            binding.mDummySampler = pair.sampler_id == dummySampler;

            if ( !binding.mDummySampler ) {
                binding.mSamplerSlot = compiler.get_decoration( pair.sampler_id, spv::DecorationBinding );
                binding.mSamplerSet = compiler.get_decoration( pair.sampler_id, spv::DecorationDescriptorSet );
            }

            // Stable names let identical pairs share a uniform across stages.
            const std::string name{ "mkt_combined_t" + std::to_string( binding.mTextureSet ) + "_" +
                                    std::to_string( binding.mTextureSlot ) + "_s" +
                                    ( binding.mDummySampler ? "dummy" : std::to_string( binding.mSamplerSet ) + "_" + std::to_string( binding.mSamplerSlot ) ) };
            binding.mName = name.c_str();
            compiler.set_name( pair.combined_id, name );
            // The linked pipeline assigns a free texture unit to each pair.
            compiler.unset_decoration( pair.combined_id, spv::DecorationBinding );
            compiler.unset_decoration( pair.combined_id, spv::DecorationDescriptorSet );
            mCombinedSamplers.push_back( eastl::move( binding ) );
        }

        auto glsl{ compiler.compile() };
        ShareSampledTextures( glsl, mCombinedSamplers );
        mByteSize = glsl.size();
        mCode.resize( ( mByteSize + 3 ) / 4 );
        std::memcpy( mCode.data(), glsl.data(), mByteSize );
        mLanguage = renderer::rhi::ShaderLanguage::eGLSL;
        mEntryPoint = "main";
    }

    auto Shader::Destroy() -> void {
        if ( mName ) {
            const auto name{ eastl::exchange( mName, 0 ) };
            mState->Retire( [name] {
                glDeleteShader( name );
            } );
        }

        mIsAllocated = false;
    }
}// namespace mikoto::renderer::opengl
