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

// =================================================
// Slang front end, owned by the application. It knows nothing about devices:
// a request names a source file, an entry point and a target description, and
// the result is generated code (SPIR-V words, HLSL or GLSL text) plus the source
// files it read. The renderer's ShaderLibrary turns that into native modules.
// https://docs.shader-slang.org/en/latest/compilation-api.html
// =================================================

#ifndef MIKOTO_SHADERS_SHADER_COMPILER_HH
#define MIKOTO_SHADERS_SHADER_COMPILER_HH

#include <condition_variable>
#include <mutex>

#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Service.hh>
#include <Core/Singleton.hh>
#include <Core/Types.hh>

#include <Shaders/ShaderReflection.hh>

namespace mikoto::shaders {

    /** Code the compiler generates. */
    enum class ShaderTarget : core::u8 {
        eSPIRV,
        eHLSL,
        eGLSL,
    };

    /** How much the compiler optimizes. */
    enum class ShaderOptimization : core::u8 {
        eNone,
        eDefault,
        eMaximal,
    };

    /** How much debuggers will know. */
    enum class ShaderDebugInfo : core::u8 {
        eNone,
        eMinimal,/**< Source lines only. */
        eStandard,
        eMaximal,
    };

    /** A preprocessor definition. */
    struct ShaderMacro {
        eastl::string mName{};
        eastl::string mValue{ "1" };

        MKT_NODISCARD auto operator==( const ShaderMacro & ) const -> bool = default;
    };

    /** Everything that shapes generated code apart from the source itself. */
    struct ShaderTargetDescription {
        ShaderTarget mTarget{ ShaderTarget::eSPIRV };

        /** Slang profile name, e.g. "spirv_1_6" or "sm_6_8". */
        eastl::string mProfile{};

        eastl::vector<ShaderMacro> mMacros{};

        /** Folders for this target's includes, after the compiler's own ( a project's root ). */
        eastl::vector<eastl::string> mSearchPaths{};

        ShaderOptimization mOptimization{ ShaderOptimization::eMaximal };
        ShaderDebugInfo mDebugInfo{ ShaderDebugInfo::eStandard };

        /** Disables floating-point reassociation, e.g. for vertex positions shared by
         * depth, shadow and colour passes.
         */
        bool mPreciseFloatingPoint{};

        /** SPIR-V straight from Slang instead of through GLSL. */
        bool mEmitSpirvDirectly{};
    };

    /** Which entry point of which file to compile, and for what. */
    struct ShaderCompileRequest {
        /** Source file; module imports resolve relative to it and to the search paths. */
        eastl::string mSourcePath{};
        eastl::string mEntryPoint{ "main" };
        ShaderTargetDescription mTarget{};
    };

    /** The compiled code and the files it came from. */
    struct CompiledShader {
        eastl::vector<core::ubyte> mCode{};
        ShaderTarget mTarget{ ShaderTarget::eSPIRV };
        eastl::string mEntryPoint{};

        /** Absolute paths of every source file the compilation read, the main file first. */
        eastl::vector<eastl::string> mDependencies{};
    };

    /** Settings of the compiler. */
    struct ShaderCompilerDescription {
        /** Extra directories searched by `import` and `#include`. */
        eastl::vector<eastl::string> mSearchPaths{};

        /** Macros added to every target. */
        eastl::vector<ShaderMacro> mMacros{};

        /** Compiler contexts kept at most; 0 picks the hardware concurrency. Each context
         * holds a separate Slang global session, so this bounds compiler memory.
         */
        core::usize mMaxContexts{};
    };

    /** For the engine's own shaders: where they find one another, from the working directory. */
    MKT_NODISCARD auto MakeEngineCompilerDescription() -> ShaderCompilerDescription;

    /** Thread-safe: concurrent requests borrow separate compiler contexts, because Slang
     * object graphs are not reentrant.
     * https://docs.shader-slang.org/en/latest/external/slang/docs/user-guide/08-compiling.html#multithreading
     */
    class ShaderCompiler final : public core::ServiceBase, public core::Singleton<ShaderCompiler> {
    public:
        explicit ShaderCompiler( const ShaderCompilerDescription &description );

        auto Shutdown() -> void override;
        auto Initialize() -> void override;

        /** Destroys the compiler contexts that have been idle for a while; they are recreated on demand. */
        auto ReleaseIdleContexts() -> void;

        /** Compiles one entry point. Throws with the compiler's diagnostics on failure. */
        MKT_NODISCARD auto Compile( const ShaderCompileRequest &request ) -> CompiledShader;

        /**
         * Reads what a file declares, without generating code; the request's entry point doesn't count. Offsets are
         * those of the engine's C layout on every API. Throws with the compiler's diagnostics, also for a parameter
         * whose type scripts cannot set.
         */
        MKT_NODISCARD auto Reflect( const ShaderCompileRequest &request ) -> ShaderReflection;

        /** Names the compiler build and all that a target compiles with. Code caches include it so a
         * compiler update or a changed option invalidates them. Starts no compiler.
         */
        MKT_NODISCARD auto GetTargetKey( const ShaderTargetDescription &target ) const -> eastl::string;

        ~ShaderCompiler() override;

    private:
        // [Internal types]
        struct Context;

        // Returns the context to the pool when the borrowing call finishes.
        class Lease;

    private:
        // [Internal usage]
        auto Release( Context &context ) -> void;

        MKT_NODISCARD auto Acquire() -> Lease;

    private:
        ShaderCompilerDescription mDescription{};

        eastl::vector<eastl::unique_ptr<Context>> mContexts{};
        core::usize mMaxContexts{ 1 };

        std::mutex mMutex{};
        std::condition_variable mAvailable{};
        bool mStopping{ true };
    };
}// namespace mikoto::shaders

#endif// MIKOTO_SHADERS_SHADER_COMPILER_HH
