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
// Turns shader sources into native modules for the active device. The library
// picks the compiler target the device accepts (SPIR-V for Vulkan and OpenGL,
// HLSL for D3D11 and D3D12), compiles through the application's ShaderCompiler,
// keeps one module per (file, stage, entry point, macros) in memory, and persists
// Vulkan SPIR-V and D3D12 DXIL in one disk cache validated by content hashes.
// Backends only ever receive native code.
// =================================================

#ifndef MIKOTO_RENDERER_CORE_SHADER_LIBRARY_HH
#define MIKOTO_RENDERER_CORE_SHADER_LIBRARY_HH

#include <condition_variable>
#include <future>
#include <mutex>

#include <ankerl/unordered_dense.h>

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Renderer/Rhi/Shader.hh>
#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/GpuDevice.hh>

#include <Shaders/ShaderCompiler.hh>

namespace mikoto::renderer {

    /** The macro that names a project's file to a shader of the engine, which is then compiled as the project's own are. */
    inline constexpr eastl::string_view kUserFileMacro{ "MKT_USER_EFFECT_FILE" };

    /** Generated code for one entry point, in a language the shader backend accepts. */
    struct NativeShaderCode {
        eastl::vector<core::ubyte> mCode{};

        rhi::ShaderLanguage mLanguage{ rhi::ShaderLanguage::eInvalid };
        rhi::ShaderType mStage{ rhi::ShaderType::eInvalid };
        
        eastl::string mEntryPoint{}; /**< as the generated code calls it: SPIR-V and GLSL always say "main" */
        eastl::string mSourceName{};
    };

    /** A stage of a shader, as it is asked for ( ShaderLibrary::LoadShader ). */
    struct ShaderStageRequest {
        eastl::string mUri{};
        rhi::ShaderType mStage{ rhi::ShaderType::eInvalid };
        eastl::string mEntryPoint{ "main" };
        eastl::vector<shaders::ShaderMacro> mMacros{};
    };

    // Settings of the shader library.
    struct ShaderLibraryDescription {
        rhi::GraphicsAPI mApi{ rhi::GraphicsAPI::eVulkan };

        // Non owning compiler ptr, without one, only modules already in the disk cache can load.
        // Shader compiler is Slang shader compiler coming from its own module which is what shader library works with for now.
        shaders::ShaderCompiler *mCompiler{};

        // Base directory of relative shader paths.
        filesystem::Path mRootPath{ "Resources/Shaders/slang" };

        bool mCacheShaders{ true };

        // Where compiled shaders are kept; empty for the user's cache, one folder per API.
        filesystem::Path mCachePath{};
    };

    /** The engine's shaders: compiled from Slang when first asked for, then kept on disk. Safe to use from several threads. */
    class ShaderLibrary final : public core::INonCopyable, public core::INonMoveable {
    public:
        explicit ShaderLibrary( const ShaderLibraryDescription &description );

        /** The device modules are created on. Compile() works before one is set. */
        auto SetDevice( rhi::IGpuDevice *device ) -> void;

        /** Forgets loaded modules so the next request reloads them (the disk cache still
         * decides whether that recompiles). Modules in use stay alive through their handles.
         */
        auto Clear() -> void;

        /**
         * Drops what was compiled from a file outside the shader folder, so that the next request reads it again:
         * a project's shader that was saved. Pipelines keep the modules they were made with.
         */
        auto Forget( const filesystem::Path &path ) -> void;

        /** Where a project's shaders find what they include by its path in the project. */
        auto SetProjectPath( const filesystem::Path &path ) -> void;

        /** Whether ray generation is compiled with shader execution reordering: requested in the
         *  configuration together with ray-tracing pipelines, and supported by the device. */
        MKT_NODISCARD auto UsesExecutionReordering() const -> bool;

        /** Whether ray generation traces its visibility rays inline ( RayQuery ): the device has ray
         *  queries enabled beside ray-tracing pipelines. */
        MKT_NODISCARD auto UsesInlineRayQueries() const -> bool;

        /** Whether shaders that trace rays learn which cluster of a bottom level they hit: the device builds
         *  those from clusters ( GpuFeatureSupportFlagsBits::ClusterStructures ). */
        MKT_NODISCARD auto UsesClusterStructures() const -> bool;

        /** Compiles one entry point to native code without caching it. For code needed
         * before the device exists, e.g. a context's presentation shaders.
         */
        MKT_NODISCARD auto Compile( eastl::string_view uri, rhi::ShaderType stage, eastl::string_view entryPoint = "main",
            eastl::span<const shaders::ShaderMacro> macros = {} ) -> NativeShaderCode;

        /** Returns the module for a file, stage, entry point and macros, compiling it on first use.
         * Each set of macros is a variant of its own ( e.g. the path tracer specialized for a scene ),
         * added after the device's own. Concurrent requests for one variant share a single compilation.
         */
        MKT_NODISCARD auto LoadShader( eastl::string_view uri, rhi::ShaderType stage, eastl::string_view entryPoint = "main",
            eastl::span<const shaders::ShaderMacro> macros = {} ) -> rhi::ShaderModuleHandle;

        /** Returns an already loaded module, or an empty handle. Never compiles. */
        MKT_NODISCARD auto GetShader( eastl::string_view uri, rhi::ShaderType stage, eastl::string_view entryPoint = "main",
            eastl::span<const shaders::ShaderMacro> macros = {} ) -> rhi::ShaderModuleHandle;

        /** What a project's shader declares, read from its file every time. Throws with the compiler's diagnostics. */
        MKT_NODISCARD auto Reflect( const filesystem::Path &path ) -> shaders::ShaderReflection;

        /** Base directory of relative shader paths. */
        MKT_NODISCARD auto GetRootPath() const -> const filesystem::Path & { return mRootPath; }

        /** The file of a shader: below the shader folder, unless @p uri is absolute. Then it is a project's. */
        MKT_NODISCARD auto Resolve( eastl::string_view uri ) const -> filesystem::Path;

        /**
         * Gives a game the modules in the user's cache that fit its shaders, so that it doesn't compile them when it is
         * first started. They belong to the engine and to the open project ( CacheDirectories::SetProject ).
         * @param folder The game's, with its Resources. Lines of text may end differently there, as on another system.
         * @return How many there are.
         */
        static auto CopyFinished( rhi::GraphicsAPI api, const std::filesystem::path &folder ) -> core::u32;

        // Phones have no compiler, so their games bring every shader along. A library without a compiler looks for these;
        // what they were made from isn't looked at, because nothing there could make them again.

        /** Compiles a stage into the folder of a game. Throws with the compiler's diagnostics. */
        auto WriteSealed( const ShaderStageRequest &request, const std::filesystem::path &folder ) -> void;

        /** The same for what a project's shader declares. */
        auto WriteSealed( const filesystem::Path &path, const shaders::ShaderReflection &reflection, const std::filesystem::path &folder ) -> void;

        ~ShaderLibrary();

    private:
        // [Internal types]
        struct Variant {
            filesystem::Path mPath{};
            rhi::ShaderType mStage{ rhi::ShaderType::eInvalid };
            eastl::string mEntryPoint{};
            eastl::vector<shaders::ShaderMacro> mMacros{};
            std::shared_future<rhi::ShaderModuleHandle> mResult{};

            MKT_NODISCARD auto Matches( const filesystem::Path &path, rhi::ShaderType stage, eastl::string_view entryPoint, eastl::span<const shaders::ShaderMacro> macros ) const -> bool;
        };

    private:
        // [Internal usage]

        // How a file is compiled. A project's files change while the editor runs, and include each other by project path.
        MKT_NODISCARD auto MakeRequest( const filesystem::Path &path, rhi::ShaderType stage, eastl::string_view entryPoint,
            eastl::span<const shaders::ShaderMacro> macros ) -> shaders::ShaderCompileRequest;

        // Names a stage in the cache: with all that it is compiled with, or without a compiler only what was asked for.
        MKT_NODISCARD auto GetIdentity( const filesystem::Path &path, rhi::ShaderType stage, eastl::string_view entryPoint,
            eastl::span<const shaders::ShaderMacro> macros, bool isSealed ) -> std::string;

        MKT_NODISCARD auto FindVariant( const filesystem::Path &path, rhi::ShaderType stage, eastl::string_view entryPoint,
            eastl::span<const shaders::ShaderMacro> macros ) -> Variant *;

        MKT_NODISCARD auto CreateModule( const filesystem::Path &path, rhi::ShaderType stage, eastl::string_view entryPoint,
            eastl::span<const shaders::ShaderMacro> macros ) -> rhi::ShaderModuleHandle;

        MKT_NODISCARD auto CompileNative( const filesystem::Path &path, rhi::ShaderType stage, eastl::string_view entryPoint,
            eastl::span<const shaders::ShaderMacro> macros, eastl::vector<eastl::string> *dependencies ) -> NativeShaderCode;

    private:
        rhi::GraphicsAPI mApi{ rhi::GraphicsAPI::eVulkan };
        shaders::ShaderCompiler *mCompiler{};
        rhi::IGpuDevice *mDevice{};

        filesystem::Path mRootPath{};
        filesystem::Path mCachePath{};
        filesystem::Path mProjectPath{};
        bool mCacheShaders{};

        eastl::vector<Variant> mVariants{};
        std::mutex mMutex{};
        std::condition_variable mCompilationsFinished{};
        core::usize mPendingCompilations{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_SHADER_LIBRARY_HH
