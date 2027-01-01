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

#include <Shaders/ShaderCompiler.hh>

namespace mikoto::shaders {

    // The shader root, so shaders in feature folders ( particles/ ) include "base/..." as the
    // root's own do, and the vendored RTXDI headers; both relative to the working directory.
    // RTXDI's headers include each other as "Rtxdi/..." from the vendored folder under the
    // shader root ( ShaderLibraryDescription::mRootPath ).
    static constexpr core::cstr kShaderRootDirectory{ "Resources/Shaders/slang" };
    static constexpr core::cstr kRtxdiShaderIncludeDirectory{ "Resources/Shaders/slang/vendor/rtxdi" };

    auto MakeEngineCompilerDescription() -> ShaderCompilerDescription {
        return {
            .mSearchPaths = {
                eastl::string{ std::filesystem::absolute( kShaderRootDirectory ).generic_string().c_str() },
                eastl::string{ std::filesystem::absolute( kRtxdiShaderIncludeDirectory ).generic_string().c_str() },
#if MIKOTO_ENABLE_NRD
                MIKOTO_NRD_SHADER_INCLUDE_DIR,
#endif
            },
#if MIKOTO_ENABLE_NRD
            .mMacros = { { "MKT_NRD_AVAILABLE" } },
#endif
        };
    }
}// namespace mikoto::shaders
