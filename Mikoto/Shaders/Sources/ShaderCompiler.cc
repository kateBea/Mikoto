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

#include <algorithm>
#include <filesystem>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <slang-com-ptr.h>
#include <slang.h>

#include <EASTL/utility.h>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#include <Shaders/ShaderCompiler.hh>

namespace mikoto::shaders {

    using namespace mikoto::core;

    // Upper bound on pooled compiler contexts, whatever the hardware concurrency.
    static constexpr usize kMaxCompilerContexts{ 15 };

    // Hex digits for the session digest.
    static constexpr char kHexDigits[]{ "0123456789abcdef" };
    static constexpr u32 kNibbleBits{ 4 };
    static constexpr u32 kNibbleMask{ 0xF };

    static auto GetSlangTarget( ShaderTarget target ) -> SlangCompileTarget {
        switch ( target ) {
            case ShaderTarget::eSPIRV:
                return SLANG_SPIRV;
            case ShaderTarget::eHLSL:
                return SLANG_HLSL;
            case ShaderTarget::eGLSL:
                return SLANG_GLSL;
        }

        MKT_THROW_INVALID_ARGUMENT( "Unknown shader target." );
    }

    static auto GetSlangOptimization( ShaderOptimization optimization ) -> SlangOptimizationLevel {
        switch ( optimization ) {
            case ShaderOptimization::eNone:
                return SLANG_OPTIMIZATION_LEVEL_NONE;
            case ShaderOptimization::eDefault:
                return SLANG_OPTIMIZATION_LEVEL_DEFAULT;
            case ShaderOptimization::eMaximal:
                return SLANG_OPTIMIZATION_LEVEL_MAXIMAL;
        }

        return SLANG_OPTIMIZATION_LEVEL_DEFAULT;
    }

    static auto GetSlangDebugInfo( ShaderDebugInfo debugInfo ) -> SlangDebugInfoLevel {
        switch ( debugInfo ) {
            case ShaderDebugInfo::eNone:
                return SLANG_DEBUG_INFO_LEVEL_NONE;
            case ShaderDebugInfo::eStandard:
                return SLANG_DEBUG_INFO_LEVEL_STANDARD;
            case ShaderDebugInfo::eMaximal:
                return SLANG_DEBUG_INFO_LEVEL_MAXIMAL;
        }

        return SLANG_DEBUG_INFO_LEVEL_STANDARD;
    }

    static auto GetDiagnostics( slang::IBlob *diagnostics, eastl::string_view fallback ) -> eastl::string {
        return diagnostics ? eastl::string{ static_cast<const char *>( diagnostics->getBufferPointer() ) } : eastl::string{ fallback };
    }

    // Text naming every field of a target, used to find its session in a context.
    static auto GetConfigurationText( const ShaderTargetDescription &target ) -> eastl::string {
        eastl::string text{ string::Format( "{}|{}|{}|{}|{}|{}", static_cast<u32>( target.mTarget ), target.mProfile.c_str(),
            static_cast<u32>( target.mOptimization ), static_cast<u32>( target.mDebugInfo ), target.mPreciseFloatingPoint, target.mEmitSpirvDirectly ) };

        for ( const auto &macro: target.mMacros ) {
            text += string::Format( "|{}={}", macro.mName.c_str(), macro.mValue.c_str() );
        }

        return text;
    }

    /** The configuration a Slang session was created from. Slang reads it during
     * createSession only, but the storage stays with the session so a digest of the
     * same description can be taken later.
     */
    struct SessionConfiguration {
        eastl::string mProfile{};
        slang::TargetDesc mTarget{};
        eastl::vector<slang::CompilerOptionEntry> mOptions{};
        eastl::vector<ShaderMacro> mMacroText{};
        eastl::vector<slang::PreprocessorMacroDesc> mMacros{};
        eastl::vector<const char *> mSearchPaths{};
        slang::SessionDesc mSession{};

        auto Build( slang::IGlobalSession &global, const ShaderTargetDescription &target, const ShaderCompilerDescription &compiler ) -> void {
            mProfile = target.mProfile;

            mTarget = slang::TargetDesc{};
            mTarget.format = GetSlangTarget( target.mTarget );
            mTarget.profile = global.findProfile( mProfile.c_str() );
            mTarget.floatingPointMode = target.mPreciseFloatingPoint ? SLANG_FLOATING_POINT_MODE_PRECISE : SLANG_FLOATING_POINT_MODE_DEFAULT;

            // Engine structs mirror shader structs byte for byte: C layout everywhere.
            mOptions = {
                { slang::CompilerOptionName::ForceCLayout, { slang::CompilerOptionValueKind::Int, 1 } },
                { slang::CompilerOptionName::Optimization, { slang::CompilerOptionValueKind::Int, static_cast<int32_t>( GetSlangOptimization( target.mOptimization ) ) } },
                { slang::CompilerOptionName::DebugInformation, { slang::CompilerOptionValueKind::Int, static_cast<int32_t>( GetSlangDebugInfo( target.mDebugInfo ) ) } },
            };

            if ( target.mEmitSpirvDirectly ) {
                mOptions.push_back( { slang::CompilerOptionName::EmitSpirvDirectly, { slang::CompilerOptionValueKind::Int, 1 } } );
            }

            mMacroText = compiler.mMacros;
            mMacroText.insert( mMacroText.end(), target.mMacros.begin(), target.mMacros.end() );

            mMacros.clear();

            for ( const auto &macro: mMacroText ) {
                mMacros.push_back( { macro.mName.c_str(), macro.mValue.c_str() } );
            }

            mSearchPaths.clear();

            for ( const auto &path: compiler.mSearchPaths ) {
                mSearchPaths.push_back( path.c_str() );
            }

            mSession = slang::SessionDesc{};
            mSession.targets = &mTarget;
            mSession.targetCount = 1;
            mSession.defaultMatrixLayoutMode = SLANG_MATRIX_LAYOUT_COLUMN_MAJOR;
            mSession.searchPaths = mSearchPaths.data();
            mSession.searchPathCount = as<SlangInt>( mSearchPaths.size() );
            mSession.preprocessorMacros = mMacros.data();
            mSession.preprocessorMacroCount = as<SlangInt>( mMacros.size() );
            mSession.compilerOptionEntries = mOptions.data();
            mSession.compilerOptionEntryCount = as<u32>( mOptions.size() );
        }
    };

    struct ShaderCompiler::Context {
        struct Session {
            eastl::string mConfiguration{};
            eastl::unique_ptr<SessionConfiguration> mDescription{};
            Slang::ComPtr<slang::ISession> mSession{};
        };

        // Sessions are released before the global session they were created from.
        Slang::ComPtr<slang::IGlobalSession> mGlobal{};
        eastl::vector<Session> mSessions{};

        // Reserved by the pool mutex; only the pool clears it.
        bool mInUse{};

        auto Prepare() -> void {
            if ( !mGlobal && SLANG_FAILED( slang::createGlobalSession( mGlobal.writeRef() ) ) ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot create the Slang global session." );
            }
        }

        auto GetSession( const ShaderTargetDescription &target, const ShaderCompilerDescription &compiler ) -> Session & {
            Prepare();

            const auto configuration{ GetConfigurationText( target ) };
            const auto found{ eastl::find_if( mSessions.begin(), mSessions.end(), [&]( const Session &session ) {
                return session.mConfiguration == configuration;
            } ) };

            if ( found != mSessions.end() ) {
                return *found;
            }

            Session session{ .mConfiguration = configuration, .mDescription = eastl::make_unique<SessionConfiguration>() };
            session.mDescription->Build( *mGlobal, target, compiler );

            if ( SLANG_FAILED( mGlobal->createSession( session.mDescription->mSession, session.mSession.writeRef() ) ) ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot create a Slang session for profile '{}'.", target.mProfile.c_str() ) );
            }

            mSessions.push_back( eastl::move( session ) );
            return mSessions.back();
        }

        auto ReleaseResources() noexcept -> void {
            mSessions.clear();
            mGlobal = nullptr;
        }
    };

    class ShaderCompiler::Lease final {
    public:
        Lease( ShaderCompiler &owner, Context &context )
            : mOwner{ &owner }, mContext{ &context } {
        }

        Lease( Lease &&other ) noexcept
            : mOwner{ eastl::exchange( other.mOwner, nullptr ) }, mContext{ eastl::exchange( other.mContext, nullptr ) } {
        }

        Lease( const Lease & ) = delete;

        auto operator=( const Lease & ) -> Lease & = delete;
        auto operator=( Lease && ) -> Lease & = delete;

        MKT_NODISCARD auto GetContext() const -> Context & {
            return *mContext;
        }

        ~Lease() {
            if ( mOwner && mContext ) {
                mOwner->Release( *mContext );
            }
        }

    private:
        ShaderCompiler *mOwner{};
        Context *mContext{};
    };

    // Collects every file the module and its imports read, so caches can be
    // invalidated by content. The module's own query interface walks only this
    // program's imports; without it, the whole session's files are listed.
    static auto CollectDependencies( slang::ISession &session, slang::IModule &module, const std::filesystem::path &source ) -> eastl::vector<eastl::string> {
        std::set<std::string> paths{ source.generic_string() };
        std::vector<Slang::ComPtr<slang::IModule>> pending{ Slang::ComPtr<slang::IModule>{ &module } };
        std::set<slang::IModule *> visited{};
        bool queriedImports{ true };

        while ( !pending.empty() ) {
            const auto dependency{ pending.back() };
            pending.pop_back();

            if ( !visited.insert( dependency.get() ).second ) {
                continue;
            }

            for ( SlangInt32 i{}; i < dependency->getDependencyFileCount(); ++i ) {
                paths.insert( dependency->getDependencyFilePath( i ) );
            }

            Slang::ComPtr<slang::IModulePrecompileService_Experimental> imports{};

            if ( SLANG_FAILED( dependency->queryInterface( slang::IModulePrecompileService_Experimental::getTypeGuid(), reinterpret_cast<void **>( imports.writeRef() ) ) ) ) {
                queriedImports = false;
                break;
            }

            for ( SlangInt i{}; i < imports->getModuleDependencyCount(); ++i ) {
                Slang::ComPtr<slang::IModule> imported{};

                if ( SLANG_SUCCEEDED( imports->getModuleDependency( i, imported.writeRef() ) ) && imported ) {
                    pending.push_back( imported );
                }
            }
        }

        if ( !queriedImports ) {
            for ( SlangInt index{}; index < session.getLoadedModuleCount(); ++index ) {
                auto *loaded{ session.getLoadedModule( index ) };

                for ( SlangInt32 i{}; i < loaded->getDependencyFileCount(); ++i ) {
                    paths.insert( loaded->getDependencyFilePath( i ) );
                }
            }
        }

        // The main file first, then the rest in a stable order.
        eastl::vector<eastl::string> result{ eastl::string{ source.generic_string().c_str() } };

        for ( const auto &path: paths ) {
            const auto absolute{ std::filesystem::absolute( path ).lexically_normal().generic_string() };

            if ( absolute != source.generic_string() ) {
                result.emplace_back( absolute.c_str() );
            }
        }

        return result;
    }

    ShaderCompiler::ShaderCompiler( const ShaderCompilerDescription &description )
        : mDescription{ description } {
    }

    ShaderCompiler::~ShaderCompiler() {
        Shutdown();
    }

    auto ShaderCompiler::Initialize() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        const auto hardware{ static_cast<usize>( std::thread::hardware_concurrency() ) };
        const auto requested{ mDescription.mMaxContexts ? mDescription.mMaxContexts : hardware };

        const std::lock_guard lock{ mMutex };

        mMaxContexts = std::clamp<usize>( requested, 1, kMaxCompilerContexts );
        mContexts.reserve( mMaxContexts );
        mStopping = false;
        mIsInitialized = true;
    }

    auto ShaderCompiler::Shutdown() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        {
            std::unique_lock lock{ mMutex };

            if ( mStopping && mContexts.empty() ) {
                return;
            }

            mStopping = true;
            mAvailable.notify_all();
            mAvailable.wait( lock, [this] {
                return std::none_of( mContexts.begin(), mContexts.end(), []( const auto &context ) {
                    return context->mInUse;
                } );
            } );
        }

        // Sessions before their global sessions, then the process-wide state.
        mContexts.clear();
        slang::shutdown();

        mIsInitialized = false;
    }

    auto ShaderCompiler::Acquire() -> Lease {
        Context *available{};

        {
            std::unique_lock lock{ mMutex };

            mAvailable.wait( lock, [this] {
                return mStopping || mContexts.size() < mMaxContexts ||
                       std::any_of( mContexts.begin(), mContexts.end(), []( const auto &context ) {
                           return !context->mInUse;
                       } );
            } );

            if ( mStopping ) {
                MKT_THROW_RUNTIME_ERROR( "The shader compiler is stopped." );
            }

            for ( const auto &context: mContexts ) {
                if ( !context->mInUse ) {
                    available = context.get();
                    break;
                }
            }

            if ( !available ) {
                mContexts.push_back( eastl::make_unique<Context>() );
                available = mContexts.back().get();
            }

            available->mInUse = true;
        }

        // Session creation and compilation run outside the pool mutex.
        return Lease{ *this, *available };
    }

    auto ShaderCompiler::Release( Context &context ) -> void {
        const std::lock_guard lock{ mMutex };

        context.mInUse = false;
        mAvailable.notify_all();
    }

    auto ShaderCompiler::ReleaseIdleContexts() -> void {
        MKT_BEGIN_PROFILER();

        eastl::vector<Context *> idle{};

        {
            const std::lock_guard lock{ mMutex };

            if ( mStopping ) {
                return;
            }

            // Reserve each idle context while it is destroyed outside the mutex.
            for ( const auto &context: mContexts ) {
                if ( !context->mInUse && context->mGlobal ) {
                    context->mInUse = true;
                    idle.push_back( context.get() );
                }
            }
        }

        for ( auto *context: idle ) {
            context->ReleaseResources();
            Release( *context );
        }
    }

    auto ShaderCompiler::GetTargetKey( const ShaderTargetDescription &target ) -> eastl::string {
        MKT_BEGIN_PROFILER();

        auto lease{ Acquire() };
        auto &context{ lease.GetContext() };
        auto &session{ context.GetSession( target, mDescription ) };

        Slang::ComPtr<slang::IBlob> digest{};

        if ( SLANG_FAILED( context.mGlobal->getSessionDescDigest( &session.mDescription->mSession, digest.writeRef() ) ) || !digest ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot fingerprint the shader compiler configuration." );
        }

        eastl::string key{ context.mGlobal->getBuildTagString() };
        const auto *bytes{ static_cast<const u8 *>( digest->getBufferPointer() ) };

        for ( usize i{}; i < digest->getBufferSize(); ++i ) {
            key += kHexDigits[bytes[i] >> kNibbleBits];
            key += kHexDigits[bytes[i] & kNibbleMask];
        }

        return key;
    }

    auto ShaderCompiler::Compile( const ShaderCompileRequest &request ) -> CompiledShader {
        MKT_BEGIN_PROFILER_NAMED();

        const auto source{ std::filesystem::absolute( std::filesystem::path{ request.mSourcePath.c_str() } ).lexically_normal() };
        const auto moduleName{ source.stem().string() };

        auto lease{ Acquire() };
        auto &session{ *lease.GetContext().GetSession( request.mTarget, mDescription ).mSession };

        Slang::ComPtr<slang::IBlob> diagnostics{};
        Slang::ComPtr<slang::IModule> module{ session.loadModuleFromSource( moduleName.c_str(), source.generic_string().c_str(), nullptr, diagnostics.writeRef() ) };

        if ( !module ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Shader '{}': {}", source.generic_string(), GetDiagnostics( diagnostics, "cannot load the module." ).c_str() ) );
        }

        Slang::ComPtr<slang::IEntryPoint> entry{};

        if ( SLANG_FAILED( module->findEntryPointByName( request.mEntryPoint.c_str(), entry.writeRef() ) ) || !entry ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Shader '{}': no entry point '{}'.", source.generic_string(), request.mEntryPoint.c_str() ) );
        }

        // Compose only the requested entry point, link it, then generate its code.
        slang::IComponentType *components[]{ module, entry };
        Slang::ComPtr<slang::IComponentType> program{};
        Slang::ComPtr<slang::IComponentType> linked{};
        Slang::ComPtr<slang::IBlob> code{};

        const bool compiled{
            SLANG_SUCCEEDED( session.createCompositeComponentType( components, std::size( components ), program.writeRef(), diagnostics.writeRef() ) ) &&
            SLANG_SUCCEEDED( program->link( linked.writeRef(), diagnostics.writeRef() ) ) &&
            SLANG_SUCCEEDED( linked->getEntryPointCode( 0, 0, code.writeRef(), diagnostics.writeRef() ) ) && code
        };

        if ( !compiled ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Shader '{}': {}", source.generic_string(), GetDiagnostics( diagnostics, "compilation failed." ).c_str() ) );
        }

        const auto *bytes{ static_cast<const ubyte *>( code->getBufferPointer() ) };

        return CompiledShader{
            .mCode{ bytes, bytes + code->getBufferSize() },
            .mTarget = request.mTarget.mTarget,
            .mEntryPoint = request.mEntryPoint,
            .mDependencies = CollectDependencies( session, *module, source ),
        };
    }
}// namespace mikoto::shaders
