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

#include <Core/Platform.hh>

// Games for phones bring every shader along ( graphics::WriteGameShaders ), so nothing here is ever asked to compile.
#if defined( MIKOTO_PLATFORM_ANDROID )

#include <Core/Exception.hh>

#include <Shaders/ShaderCompiler.hh>

namespace mikoto::shaders {

    struct ShaderCompiler::Context {
    };

    ShaderCompiler::ShaderCompiler( const ShaderCompilerDescription &description )
        : mDescription{ description } {
    }

    ShaderCompiler::~ShaderCompiler() = default;

    auto ShaderCompiler::Initialize() -> void {
        mIsInitialized = true;
    }

    auto ShaderCompiler::Shutdown() -> void {
        mIsInitialized = false;
    }

    auto ShaderCompiler::ReleaseIdleContexts() -> void {
    }

    auto ShaderCompiler::GetTargetKey( const ShaderTargetDescription & ) const -> eastl::string {
        return {};
    }

    auto ShaderCompiler::Reflect( const ShaderCompileRequest & ) -> ShaderReflection {
        MKT_THROW_RUNTIME_ERROR( "Phones have no shader compiler." );
    }

    auto ShaderCompiler::Compile( const ShaderCompileRequest & ) -> CompiledShader {
        MKT_THROW_RUNTIME_ERROR( "Phones have no shader compiler." );
    }
}// namespace mikoto::shaders

#endif// defined( MIKOTO_PLATFORM_ANDROID )
