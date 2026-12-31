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

#include <chrono>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

#include <EASTL/algorithm.h>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/Types.hh>
#include <Core/WorkStatus.hh>
#include <Core/YamlParser.hh>

#include <Memory/HeapAllocator.hh>

#include <Filesystem/CacheDirectories.hh>

#include <Logging/Logger.hh>

#include <Renderer/Core/ShaderLibrary.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Shader.hh>

#include <Shaders/ShaderCompiler.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    // Cache metadata layout version; bump it when the identity or file layout changes.
    static constexpr i32 kCacheVersion{ 3 };
    static constexpr eastl::string_view kCacheExtension{ ".mktshader" };

    // FNV-1a, 64-bit: local cache identity only, never a security decision.
    // https://www.ietf.org/archive/id/draft-eastlake-fnv-25.html
    static constexpr u64 kHashOffsetBasis{ 14695981039346656037ull };
    static constexpr u64 kHashPrime{ 1099511628211ull };

    // The first word of every SPIR-V module.
    // https://registry.khronos.org/SPIR-V/specs/unified1/SPIRV.html#Magic
    static constexpr u32 kSpirvMagic{ 0x07230203u };

    static auto IsRayTracingStage( ShaderType stage ) -> bool {
        switch ( stage ) {
            case ShaderType::eRayGeneration:
            case ShaderType::eIntersection:
            case ShaderType::eAnyHit:
            case ShaderType::eClosestHit:
            case ShaderType::eMiss:
                return true;
            default:
                return false;
        }
    }

    // The compiler target each backend accepts. Vulkan takes SPIR-V straight from
    // Slang; OpenGL takes SPIR-V that its backend cross-compiles to GLSL (keeping
    // combined samplers); D3D11 and D3D12 take HLSL that their backends compile.
    // reorder: the device runs shader execution reordering, which ray generation then uses.
    // rayQueries: the device has inline ray queries, which ray generation's visibility rays use.
    // clusters: rays may hit clusters, whose identity shaders have to ask for.
    // macros: the variant's own, after the backend's.
    static auto GetCompileTarget( GraphicsAPI api, ShaderType stage, bool reorder, bool rayQueries, bool clusters,
        eastl::span<const shaders::ShaderMacro> macros ) -> shaders::ShaderTargetDescription {
        shaders::ShaderTargetDescription target{};

#if defined( NDEBUG )
        target.mDebugInfo = shaders::ShaderDebugInfo::eStandard;
#else
        target.mDebugInfo = shaders::ShaderDebugInfo::eMaximal;
        target.mMacros.push_back( { "MKT_DEBUG" } );
#endif

        switch ( api ) {
            case GraphicsAPI::eVulkan:
                target.mTarget = shaders::ShaderTarget::eSPIRV;
                target.mProfile = "spirv_1_6";
                target.mEmitSpirvDirectly = true;
                target.mMacros.push_back( { "MKT_SUPPORT_VULKAN" } );

                // Same vertex positions in depth, shadow and colour passes.
                // https://github.com/shader-slang/slang/issues/12198
                target.mPreciseFloatingPoint = stage == ShaderType::eVertex;

                // The maximal level looks for equal expressions across a whole program, after every call was
                // copied into its caller: minutes and gigabytes for the large shaders, and drivers optimize
                // again anyway. Variables for debuggers cost as much, for each copied instruction.
                target.mOptimization = shaders::ShaderOptimization::eMaximal;

#if defined( NDEBUG )
                target.mDebugInfo = shaders::ShaderDebugInfo::eMinimal;
#endif

                if ( IsRayTracingStage( stage ) ) {
                    target.mDebugInfo = shaders::ShaderDebugInfo::eNone;
                }

                // Only ray generation may reorder its threads ( PathTracing_Surface's TraceSurfaceRay ).
                if ( reorder && stage == ShaderType::eRayGeneration ) {
                    target.mMacros.push_back( { "MKT_SHADER_EXECUTION_REORDERING" } );
                }
                if ( rayQueries && stage == ShaderType::eRayGeneration ) {
                    target.mMacros.push_back( { "MKT_INLINE_RAY_QUERIES" } );
                }
                if ( clusters && ( IsRayTracingStage( stage ) || stage == ShaderType::eCompute ) ) {
                    target.mMacros.push_back( { "MKT_CLUSTER_RAYS" } );
                }
                break;
            case GraphicsAPI::eOpenGL:
                target.mTarget = shaders::ShaderTarget::eSPIRV;
                target.mProfile = "spirv_1_5";
                target.mMacros = { { "MKT_SUPPORT_OPENGL" } };
                break;
            case GraphicsAPI::eD3D11:
                target.mTarget = shaders::ShaderTarget::eHLSL;
                target.mProfile = "sm_5_0";
                target.mMacros.push_back( { "MKT_SUPPORT_D3D11" } );
                break;
            case GraphicsAPI::eD3D12:
                target.mTarget = shaders::ShaderTarget::eHLSL;

                // Shader Model 6.8 is the baseline. With reordering on, ray-tracing stages are
                // written for 6.9, whose hit objects ( DXR 1.2 ) ray generation uses; D3D12's
                // shader module then compiles them as a 6.9 library.
                target.mProfile = reorder && IsRayTracingStage( stage ) ? "sm_6_9" : "sm_6_8";
                target.mMacros.push_back( { "MKT_SUPPORT_D3D12" } );

                if ( reorder && stage == ShaderType::eRayGeneration ) {
                    target.mMacros.push_back( { "MKT_SHADER_EXECUTION_REORDERING" } );
                }

                // DXR 1.1's inline RayQuery, part of every ray-tracing tier from 1.1.
                if ( rayQueries && stage == ShaderType::eRayGeneration ) {
                    target.mMacros.push_back( { "MKT_INLINE_RAY_QUERIES" } );
                }
                break;
            default:
                MKT_THROW_INVALID_ARGUMENT( "No shader target for this graphics API." );
        }

        target.mMacros.insert( target.mMacros.end(), macros.begin(), macros.end() );
        return target;
    }

    static auto GetLanguage( shaders::ShaderTarget target ) -> ShaderLanguage {
        switch ( target ) {
            case shaders::ShaderTarget::eSPIRV:
                return ShaderLanguage::eSPIRV;
            case shaders::ShaderTarget::eHLSL:
                return ShaderLanguage::eHLSL;
            case shaders::ShaderTarget::eGLSL:
                return ShaderLanguage::eGLSL;
        }

        return ShaderLanguage::eInvalid;
    }

    // What an entry point is called in the generated code: Slang names the one of a SPIR-V or GLSL module "main",
    // whatever it is called in the source, and HLSL keeps its name. Vulkan refuses a pipeline that asks for another.
    static auto GetNativeEntryPoint( const ShaderLanguage language, const eastl::string_view entryPoint ) -> eastl::string_view {
        return language == ShaderLanguage::eSPIRV || language == ShaderLanguage::eGLSL ? eastl::string_view{ "main" } : entryPoint;
    }

    // The language a backend's finished module holds, when it can be stored and
    // handed back later: Vulkan keeps SPIR-V, D3D12 keeps the DXIL its DXC produced.
    static auto GetCachedLanguage( GraphicsAPI api ) -> ShaderLanguage {
        switch ( api ) {
            case GraphicsAPI::eVulkan:
                return ShaderLanguage::eSPIRV;
            case GraphicsAPI::eD3D12:
                return ShaderLanguage::eDXIL;
            default:
                return ShaderLanguage::eInvalid;
        }
    }

    // The user's shader cache of an API whose finished modules can be stored.
    static auto GetDefaultCachePath( GraphicsAPI api ) -> filesystem::Path {
        const auto shaders{ filesystem::CacheDirectories::GetUserDirectory( filesystem::CacheDirectories::kShadersFolder ) };
        return filesystem::Path{ shaders.GetPathTyped<std::filesystem::path>() / ( api == GraphicsAPI::eD3D12 ? "D3D12" : "Vulkan" ) };
    }

    static auto Hash( const void *data, usize size ) -> std::string {
        u64 hash{ kHashOffsetBasis };
        const auto *bytes{ static_cast<const ubyte *>( data ) };

        for ( usize i{}; i < size; ++i ) {
            hash = ( hash ^ bytes[i] ) * kHashPrime;
        }

        return string::Format( "{:016x}", hash ).c_str();
    }

    static auto ReadFile( const std::filesystem::path &path ) -> std::string {
        std::ifstream file{ path, std::ios::binary };

        if ( !file ) {
            return {};
        }

        return std::string{ std::istreambuf_iterator<char>{ file }, {} };
    }

    static auto HashFile( const std::filesystem::path &path ) -> std::string {
        const auto bytes{ ReadFile( path ) };
        return Hash( bytes.data(), bytes.size() );
    }

    // Returns cached code when the identity matches, every dependency still hashes
    // the same and the code itself is intact; anything else is an ordinary miss.
    static auto LoadCache( const std::filesystem::path &metadataPath, const std::string &identity, ShaderLanguage language ) -> eastl::vector<ubyte> {
        try {
            const auto node{ core::YamlParser::ParseFile( metadataPath.string() ) };

            if ( node["Version"].as<i32>() != kCacheVersion || node["Identity"].as<std::string>() != identity || !node["Dependencies"].IsSequence() ) {
                return {};
            }

            for ( const auto &dependency: node["Dependencies"] ) {
                const auto path{ filesystem::CacheDirectories::Resolve( dependency["Path"].as<std::string>().c_str() ) };

                if ( HashFile( path.GetPathTyped<std::filesystem::path>() ) != dependency["Hash"].as<std::string>() ) {
                    return {};
                }
            }

            const auto codePath{ std::filesystem::path{ metadataPath }.replace_extension( node["CodeFile"].as<std::string>() ) };
            const auto code{ ReadFile( codePath ) };

            if ( code.empty() || Hash( code.data(), code.size() ) != node["CodeHash"].as<std::string>() ) {
                return {};
            }

            if ( language == ShaderLanguage::eSPIRV && ( code.size() < sizeof( u32 ) || *reinterpret_cast<const u32 *>( code.data() ) != kSpirvMagic ) ) {
                return {};
            }

            filesystem::CacheDirectories::Touch( filesystem::Path{ metadataPath } );
            filesystem::CacheDirectories::Touch( filesystem::Path{ codePath } );

            eastl::vector<ubyte> result( code.size() );
            std::memcpy( result.data(), code.data(), code.size() );

            return result;
        } catch ( const std::exception & ) {
            return {};
        }
    }

    // Writes the code first and the metadata last, each through a temporary file, so
    // a reader never sees metadata pointing at incomplete code.
    static auto PublishCache( const std::filesystem::path &metadataPath, const std::string &identity, ShaderLanguage language,
        const eastl::vector<eastl::string> &dependencies, const void *code, usize codeSize ) -> void {
        const std::string codeExtension{ language == ShaderLanguage::eSPIRV ? ".spv" : ".dxil" };
        const auto suffix{ ".tmp-" + std::to_string( std::chrono::steady_clock::now().time_since_epoch().count() ) };

        const auto publish{ [&]( const std::filesystem::path &path, const void *data, usize size ) {
            const std::filesystem::path temporary{ path.string() + suffix };
            std::error_code error{};

            {
                std::ofstream file{ temporary, std::ios::binary | std::ios::trunc };
                file.write( static_cast<const char *>( data ), static_cast<std::streamsize>( size ) );

                if ( !file ) {
                    std::filesystem::remove( temporary, error );
                    return;
                }
            }

            std::filesystem::remove( path, error );
            std::filesystem::rename( temporary, path, error );

            if ( error ) {
                std::filesystem::remove( temporary, error );
            }
        } };

        yaml::Node metadata{};
        metadata["Version"] = kCacheVersion;
        metadata["Identity"] = identity;
        metadata["CodeFile"] = codeExtension;
        metadata["CodeHash"] = Hash( code, codeSize );

        for ( const auto &dependency: dependencies ) {
            yaml::Node entry{};
            // Keys instead of absolute paths, so builds in other folders share the cache.
            entry["Path"] = filesystem::CacheDirectories::GetKey( filesystem::Path{ dependency } ).c_str();
            entry["Hash"] = HashFile( dependency.c_str() );
            metadata["Dependencies"].push_back( entry );
        }

        std::filesystem::create_directories( metadataPath.parent_path() );
        publish( std::filesystem::path{ metadataPath }.replace_extension( codeExtension ), code, codeSize );

        const auto text{ core::YamlParser::Write( metadata ) };
        publish( metadataPath, text.data(), text.size() );
    }

    ShaderLibrary::ShaderLibrary( const ShaderLibraryDescription &description )
        : mApi{ description.mApi },
          mCompiler{ description.mCompiler },
          mRootPath{ description.mRootPath },
          mCachePath{ description.mCachePath.IsEmpty() ? GetDefaultCachePath( description.mApi ) : description.mCachePath },
          mCacheShaders{ description.mCacheShaders && GetCachedLanguage( description.mApi ) != ShaderLanguage::eInvalid } {
    }

    ShaderLibrary::~ShaderLibrary() {
        std::unique_lock lock{ mMutex };

        mCompilationsFinished.wait( lock, [this] {
            return mPendingCompilations == 0;
        } );

        mVariants.clear();
    }

    auto ShaderLibrary::UsesExecutionReordering() const -> bool {
        // The device enables reordering only when it was requested together with ray-tracing
        // pipelines and both are supported; support alone leaves the extension off.
        const auto isEnabled{ [this]( GpuFeatureSupportFlags feature ) {
            return mDevice->IsFeatureRequested( feature ) && mDevice->IsFeatureSupported( feature );
        } };

        return mDevice && isEnabled( GpuFeatureSupportFlagsBits::RayTracingPipelines ) &&
               isEnabled( GpuFeatureSupportFlagsBits::ShaderExecutionReordering );
    }

    auto ShaderLibrary::UsesInlineRayQueries() const -> bool {
        const auto isEnabled{ [this]( GpuFeatureSupportFlags feature ) {
            return mDevice->IsFeatureRequested( feature ) && mDevice->IsFeatureSupported( feature );
        } };

        return mDevice && isEnabled( GpuFeatureSupportFlagsBits::RayTracingPipelines ) && isEnabled( GpuFeatureSupportFlagsBits::RayQueries );
    }

    auto ShaderLibrary::UsesClusterStructures() const -> bool {
        return mDevice && mDevice->GetRayTracingLimits().mClusterTriangles != 0;
    }

    auto ShaderLibrary::SetDevice( IGpuDevice *device ) -> void {
        const std::lock_guard lock{ mMutex };
        mDevice = device;
    }

    auto ShaderLibrary::Resolve( eastl::string_view uri ) const -> filesystem::Path {
        if ( const filesystem::Path path{ uri }; path.IsAbsolutePath() ) {
            return path;
        }

        return filesystem::PathBuilder{}.SetPath( mRootPath ).SetPath( eastl::string{ uri } ).Build();
    }

    auto ShaderLibrary::Variant::Matches( const filesystem::Path &path, ShaderType stage, eastl::string_view entryPoint,
        eastl::span<const shaders::ShaderMacro> macros ) const -> bool {
        return mStage == stage && mEntryPoint == entryPoint && mPath == path && mMacros.size() == macros.size() &&
               eastl::equal( mMacros.begin(), mMacros.end(), macros.begin() );
    }

    auto ShaderLibrary::FindVariant( const filesystem::Path &path, ShaderType stage, eastl::string_view entryPoint,
        eastl::span<const shaders::ShaderMacro> macros ) -> Variant * {
        const auto found{ eastl::find_if( mVariants.begin(), mVariants.end(), [&]( const Variant &variant ) {
            return variant.Matches( path, stage, entryPoint, macros );
        } ) };

        return found != mVariants.end() ? found : nullptr;
    }

    auto ShaderLibrary::SetProjectPath( const filesystem::Path &path ) -> void {
        const std::lock_guard lock{ mMutex };
        mProjectPath = path;
    }

    auto ShaderLibrary::Forget( const filesystem::Path &path ) -> void {
        const std::lock_guard lock{ mMutex };
        const auto file{ path.GetAbsolute() };

        eastl::erase_if( mVariants, [&]( const Variant &variant ) {
            return variant.mPath == path || eastl::any_of( variant.mMacros.begin(), variant.mMacros.end(), [&]( const shaders::ShaderMacro &macro ) {
                return macro.mName == kUserFileMacro && macro.mValue.find( file ) != eastl::string::npos;
            } );
        } );
    }

    auto ShaderLibrary::MakeRequest( const filesystem::Path &path, ShaderType stage, eastl::string_view entryPoint,
        eastl::span<const shaders::ShaderMacro> macros ) -> shaders::ShaderCompileRequest {
        shaders::ShaderCompileRequest request{
            .mSourcePath{ path.GetAbsolute() },
            .mEntryPoint = eastl::string{ entryPoint },
            .mTarget = GetCompileTarget( mApi, stage, UsesExecutionReordering(), UsesInlineRayQueries(), UsesClusterStructures(), macros ),
        };

        const auto isUserFile{ [&]( const shaders::ShaderMacro &macro ) {
            return macro.mName == kUserFileMacro;
        } };

        if ( !path.IsAbsolutePath() && eastl::none_of( macros.begin(), macros.end(), isUserFile ) ) {
            return request;
        }

        if ( const std::lock_guard lock{ mMutex }; !mProjectPath.IsEmpty() ) {
            request.mTarget.mSearchPaths.push_back( mProjectPath.GetAbsolute() );
        }

        return request;
    }

    auto ShaderLibrary::Reflect( const filesystem::Path &path ) -> shaders::ShaderReflection {
        MKT_BEGIN_PROFILER_NAMED();

        if ( !mCompiler ) {
            MKT_THROW_RUNTIME_ERROR( "There is no shader compiler." );
        }

        auto request{ MakeRequest( path, ShaderType::eCompute, "main", {} ) };

        // Vulkan's layout is the C layout that both APIs load parameters with. Asked for HLSL, Slang would report a
        // constant buffer's padding.
        request.mTarget.mTarget = shaders::ShaderTarget::eSPIRV;
        request.mTarget.mProfile = "spirv_1_6";
        request.mTarget.mMacros = { { "MKT_SUPPORT_VULKAN" } };

        return mCompiler->Reflect( request );
    }

    auto ShaderLibrary::CompileNative( const filesystem::Path &path, ShaderType stage, eastl::string_view entryPoint,
        eastl::span<const shaders::ShaderMacro> macros, eastl::vector<eastl::string> *dependencies ) -> NativeShaderCode {
        if ( !mCompiler ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Shader '{}' is not cached and no shader compiler was given.", path.GetPath() ) );
        }

        const auto request{ MakeRequest( path, stage, entryPoint, macros ) };
        const core::WorkScope work{ "Compiling", path.GetStem() };
        auto compiled{ mCompiler->Compile( request ) };

        if ( dependencies ) {
            *dependencies = eastl::move( compiled.mDependencies );
        }

        const auto language{ GetLanguage( request.mTarget.mTarget ) };

        return NativeShaderCode{
            .mCode = eastl::move( compiled.mCode ),
            .mLanguage = language,
            .mStage = stage,
            .mEntryPoint = eastl::string{ GetNativeEntryPoint( language, entryPoint ) },
            .mSourceName = eastl::string{ path.GetPath() },
        };
    }

    auto ShaderLibrary::Compile( eastl::string_view uri, ShaderType stage, eastl::string_view entryPoint,
        eastl::span<const shaders::ShaderMacro> macros ) -> NativeShaderCode {
        MKT_BEGIN_PROFILER_NAMED();
        return CompileNative( Resolve( uri ), stage, entryPoint, macros, nullptr );
    }

    auto ShaderLibrary::CreateModule( const filesystem::Path &path, ShaderType stage, eastl::string_view entryPoint,
        eastl::span<const shaders::ShaderMacro> macros ) -> ShaderModuleHandle {
        if ( !mDevice ) {
            MKT_THROW_RUNTIME_ERROR( "The shader library has no device to create modules on." );
        }

        const auto cachedLanguage{ GetCachedLanguage( mApi ) };
        const auto absolute{ path.GetAbsolute() };
        std::string identity{};
        std::filesystem::path metadataPath{};

        if ( mCacheShaders ) {
            identity = string::Format( "mktshader|{}|{}|{}|{}|{}", filesystem::CacheDirectories::GetKey( path ).c_str(), static_cast<u32>( mApi ), static_cast<u32>( stage ), entryPoint,
                mCompiler ? mCompiler->GetTargetKey( MakeRequest( path, stage, entryPoint, macros ).mTarget ).c_str() : "" ).c_str();

            auto name{ filesystem::CacheDirectories::GetEntryName( path.GetStem(), identity.c_str() ) };
            name.append( kCacheExtension.data(), kCacheExtension.size() );
            metadataPath = mCachePath.GetPathTyped<std::filesystem::path>() / name.c_str();

            const auto cached{ LoadCache( metadataPath, identity, cachedLanguage ) };

            if ( !cached.empty() ) {
                return mDevice->CreateShader( ShaderModuleCreateDescription{}
                        .SetContents( const_cast<ubyte *>( cached.data() ), cached.size() )
                        .SetLanguage( cachedLanguage )
                        .SetStage( stage )
                        .SetEntryPoint( GetNativeEntryPoint( cachedLanguage, entryPoint ) )
                        .SetSourceName( absolute ) );
            }
        }

        eastl::vector<eastl::string> dependencies{};
        auto native{ CompileNative( path, stage, entryPoint, macros, &dependencies ) };

        auto module{ mDevice->CreateShader( ShaderModuleCreateDescription{}
                .SetContents( native.mCode.data(), native.mCode.size() )
                .SetLanguage( native.mLanguage )
                .SetStage( stage )
                .SetEntryPoint( native.mEntryPoint )
                .SetSourceName( absolute ) ) };

        if ( mCacheShaders && module && module->GetContents() && module->GetContentsByteSize() > 0 ) {
            try {
                PublishCache( metadataPath, identity, cachedLanguage, dependencies, module->GetContents(), module->GetContentsByteSize() );
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_WARN( "Cannot store shader cache '{}': {}", metadataPath.string(), error.what() );
            }
        }

        return module;
    }

    auto ShaderLibrary::GetShader( eastl::string_view uri, ShaderType stage, eastl::string_view entryPoint,
        eastl::span<const shaders::ShaderMacro> macros ) -> ShaderModuleHandle {
        MKT_BEGIN_PROFILER();
        const memory::AllocationScope memoryOwner{ "Renderer/Shaders" };

        const auto path{ Resolve( uri ) };
        std::shared_future<ShaderModuleHandle> result{};

        {
            const std::lock_guard lock{ mMutex };

            if ( const auto *variant{ FindVariant( path, stage, entryPoint, macros ) } ) {
                result = variant->mResult;
            }
        }

        if ( result.valid() && result.wait_for( std::chrono::seconds{ 0 } ) == std::future_status::ready ) {
            try {
                return result.get();
            } catch ( ... ) {
                // A failed compilation is forgotten so LoadShader() can retry it.
            }
        }

        return ShaderModuleHandle::CreateEmpty();
    }

    auto ShaderLibrary::LoadShader( eastl::string_view uri, ShaderType stage, eastl::string_view entryPoint,
        eastl::span<const shaders::ShaderMacro> macros ) -> ShaderModuleHandle {
        MKT_BEGIN_PROFILER_NAMED();
        const memory::AllocationScope memoryOwner{ "Renderer/Shaders" };

        const auto path{ Resolve( uri ) };
        std::promise<ShaderModuleHandle> compilation{};
        std::shared_future<ShaderModuleHandle> result{};
        bool ownsCompilation{};

        {
            const std::lock_guard lock{ mMutex };

            if ( const auto *variant{ FindVariant( path, stage, entryPoint, macros ) } ) {
                result = variant->mResult;
            }
            else {
                result = compilation.get_future().share();
                mVariants.push_back( Variant{
                    .mPath = path,
                    .mStage = stage,
                    .mEntryPoint = eastl::string{ entryPoint },
                    .mMacros = { macros.begin(), macros.end() },
                    .mResult = result,
                } );
                ++mPendingCompilations;
                ownsCompilation = true;
            }
        }

        // Others wait for the owner's single compilation, without the lock.
        if ( !ownsCompilation ) {
            return result.get();
        }

        bool failed{};

        try {
            auto module{ CreateModule( path, stage, entryPoint, macros ) };
            failed = !module;
            compilation.set_value( eastl::move( module ) );
        } catch ( ... ) {
            failed = true;
            compilation.set_exception( std::current_exception() );
        }

        {
            const std::lock_guard lock{ mMutex };

            // Every waiter sees the same failure; a later request retries.
            if ( failed ) {
                eastl::erase_if( mVariants, [&]( const Variant &variant ) {
                    return variant.Matches( path, stage, entryPoint, macros );
                } );
            }

            --mPendingCompilations;
            mCompilationsFinished.notify_all();
        }

        return result.get();
    }

    auto ShaderLibrary::Clear() -> void {
        std::unique_lock lock{ mMutex };

        mCompilationsFinished.wait( lock, [this] {
            return mPendingCompilations == 0;
        } );

        mVariants.clear();
    }
}// namespace mikoto::renderer
