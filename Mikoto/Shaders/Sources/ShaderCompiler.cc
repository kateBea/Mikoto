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

// Slang has no version for phones ( AndroidShaderCompiler.cc ).
#if !defined( MIKOTO_PLATFORM_ANDROID )

#include <algorithm>
#include <bit>
#include <filesystem>
#include <set>
#include <string>
#include <chrono>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <slang-com-ptr.h>
#include <slang.h>

#include <EASTL/algorithm.h>
#include <EASTL/optional.h>
#include <EASTL/utility.h>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#include <Memory/HeapAllocator.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )
#include <Platform/Windows/Windows.hh>
#endif

#include <Shaders/ShaderCompiler.hh>

namespace mikoto::shaders {

    using namespace mikoto::core;

    // Upper bound on pooled compiler contexts, whatever the hardware concurrency. An idle one takes 175 MB, and the
    // path tracer's shaders need more than a gigabyte while they compile.
    static constexpr usize kMaxCompilerContexts{ 8 };

    // Starting one takes up to a second, so they stay for the next shaders of a build.
    static constexpr std::chrono::seconds kIdleTime{ 2 };

    // Part of every target's key. Raise it when SessionConfiguration::Build changes what all sessions have in common.
    static constexpr u32 kConfigurationVersion{ 2 };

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
            case ShaderDebugInfo::eMinimal:
                return SLANG_DEBUG_INFO_LEVEL_MINIMAL;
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

    static auto AppendConfiguration( eastl::string &text, const eastl::vector<ShaderMacro> &macros, const eastl::vector<eastl::string> &searchPaths ) -> void {
        for ( const auto &macro: macros ) {
            text += string::Format( "|{}={}", macro.mName.c_str(), macro.mValue.c_str() );
        }

        for ( const auto &path: searchPaths ) {
            text += string::Format( "|{}", path.c_str() );
        }
    }

    // The last global session takes Slang's SPIR-V optimizer with it. That library has an allocator of its own, which crashes
    // when it is unloaded by a thread that never compiled anything ( mimalloc's _mi_heap_unsafe_destroy_all ), such as the
    // main thread. So once it is there it stays until the process ends, as Slang itself keeps slang-llvm.
    // https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-getmodulehandleexw
    static auto KeepOptimizerLoaded() -> void {
#if defined( MIKOTO_PLATFORM_WINDOWS )
        HMODULE optimizer{};
        GetModuleHandleExW( GET_MODULE_HANDLE_EX_FLAG_PIN, L"slang-glslang.dll", &optimizer );
#endif
    }

    /** What a Slang session is created from. Slang reads it during createSession only. */
    struct SessionConfiguration {
        eastl::string mProfile{};
        slang::TargetDesc mTarget{};
        eastl::vector<slang::CompilerOptionEntry> mOptions{};
        eastl::vector<ShaderMacro> mMacroText{};
        eastl::vector<slang::PreprocessorMacroDesc> mMacros{};
        eastl::vector<eastl::string> mSearchPathText{};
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

            mSearchPathText = compiler.mSearchPaths;
            mSearchPathText.insert( mSearchPathText.end(), target.mSearchPaths.begin(), target.mSearchPaths.end() );
            mSearchPaths.clear();

            for ( const auto &path: mSearchPathText ) {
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
        Slang::ComPtr<slang::IGlobalSession> mGlobal{};
        std::chrono::steady_clock::time_point mReleased{};

        // Reserved by the pool mutex; only the pool clears it.
        bool mInUse{};

        // One per shader: a session keeps all it compiles, and shaders that include their files share nothing in it. It
        // takes a millisecond, and reads files that were edited meanwhile again.
        auto CreateSession( const ShaderTargetDescription &target, const ShaderCompilerDescription &compiler ) -> Slang::ComPtr<slang::ISession> {
            if ( !mGlobal && SLANG_FAILED( slang::createGlobalSession( mGlobal.writeRef() ) ) ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot create the Slang global session." );
            }

            SessionConfiguration configuration{};
            configuration.Build( *mGlobal, target, compiler );

            Slang::ComPtr<slang::ISession> session{};

            if ( SLANG_FAILED( mGlobal->createSession( configuration.mSession, session.writeRef() ) ) ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot create a Slang session for profile '{}'.", target.mProfile.c_str() ) );
            }

            return session;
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

        // Two threads share a core, and a second compiler on it is hardly faster.
        const auto hardware{ static_cast<usize>( std::thread::hardware_concurrency() / 2 ) };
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

        // The global sessions, then the process-wide state.
        KeepOptimizerLoaded();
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
        context.mReleased = std::chrono::steady_clock::now();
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

            const auto now{ std::chrono::steady_clock::now() };

            // Reserve each idle context while it is destroyed outside the mutex.
            for ( const auto &context: mContexts ) {
                if ( !context->mInUse && context->mGlobal && now - context->mReleased > kIdleTime ) {
                    context->mInUse = true;
                    idle.push_back( context.get() );
                }
            }
        }

        if ( idle.empty() ) {
            return;
        }

        KeepOptimizerLoaded();

        for ( auto *context: idle ) {
            context->mGlobal = nullptr;
            Release( *context );
        }

        // What they freed would stay with the process.
        memory::ReturnFreeMemory();
    }

    // Without a compiler: a start that finds every shader in the cache never needs one.
    auto ShaderCompiler::GetTargetKey( const ShaderTargetDescription &target ) const -> eastl::string {
        auto key{ string::Format( "{}|{}|{}|{}|{}|{}|{}|{}", spGetBuildTagString(), kConfigurationVersion, static_cast<u32>( target.mTarget ), target.mProfile.c_str(),
            static_cast<u32>( target.mOptimization ), static_cast<u32>( target.mDebugInfo ), target.mPreciseFloatingPoint, target.mEmitSpirvDirectly ) };

        AppendConfiguration( key, mDescription.mMacros, mDescription.mSearchPaths );
        AppendConfiguration( key, target.mMacros, target.mSearchPaths );
        return key;
    }

    static auto GetSourcePath( const ShaderCompileRequest &request ) -> std::filesystem::path {
        return std::filesystem::absolute( std::filesystem::path{ request.mSourcePath.c_str() } ).lexically_normal();
    }

    static auto LoadModule( slang::ISession &session, const std::filesystem::path &source ) -> Slang::ComPtr<slang::IModule> {
        Slang::ComPtr<slang::IBlob> diagnostics{};
        Slang::ComPtr<slang::IModule> module{ session.loadModuleFromSource( source.stem().string().c_str(), source.generic_string().c_str(), nullptr, diagnostics.writeRef() ) };

        if ( !module ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Shader '{}': {}", source.generic_string(), GetDiagnostics( diagnostics, "cannot load the module." ).c_str() ) );
        }

        return module;
    }

    // [Reflection]

    // The resource types of Mikoto.slang, by name.
    static auto FindResourceType( std::string_view name ) -> eastl::optional<ShaderValueType> {
        static constexpr std::pair<std::string_view, ShaderValueType> kTypes[]{
            { "Buffer", ShaderValueType::eBuffer },
            { "RWBuffer", ShaderValueType::eRWBuffer },
            { "Texture", ShaderValueType::eTexture },
            { "RWTexture", ShaderValueType::eRWTexture },
            { "RayScene", ShaderValueType::eScene },
        };

        for ( const auto &[known, type]: kTypes ) {
            if ( known == name ) {
                return type;
            }
        }

        return {};
    }

    static auto GetFullName( slang::TypeReflection &type ) -> std::string {
        Slang::ComPtr<slang::IBlob> name{};

        if ( SLANG_FAILED( type.getFullName( name.writeRef() ) ) || !name ) {
            return type.getName() ? type.getName() : "";
        }

        return std::string{ static_cast<const char *>( name->getBufferPointer() ) };
    }

    // "vector<float,3>" as it is written: float3.
    static auto GetWrittenName( slang::TypeReflection &type ) -> std::string {
        if ( type.getKind() != slang::TypeReflection::Kind::Vector ) {
            return GetFullName( type );
        }

        return GetFullName( *type.getElementType() ) + std::to_string( type.getElementCount() );
    }

    static auto FindScalarType( slang::TypeReflection &type ) -> eastl::optional<ShaderValueType> {
        switch ( type.getScalarType() ) {
            case slang::TypeReflection::ScalarType::Float32: return ShaderValueType::eFloat;
            case slang::TypeReflection::ScalarType::Int32: return ShaderValueType::eInt;
            case slang::TypeReflection::ScalarType::UInt32: return ShaderValueType::eUint;
            default: return {};
        }
    }

    // A generic's argument by its name in the shader: "RWBuffer<Bird>" holds Bird.
    static auto GetGenericArgument( const std::string &name ) -> std::string {
        const auto open{ name.find( '<' ) };
        const auto close{ name.rfind( '>' ) };

        return open == std::string::npos || close == std::string::npos || close <= open ? std::string{} : name.substr( open + 1, close - open - 1 );
    }

    static auto ReadDefault( slang::VariableReflection &variable, ShaderParameter &parameter ) -> void {
        Slang::ComPtr<slang::IBlob> value{};

        if ( SLANG_FAILED( variable.getDefaultValueBlob( value.writeRef() ) ) || !value ) {
            return;
        }

        // One 32-bit word per component; whole numbers fit a float up to 16 million.
        const auto *words{ static_cast<const u32 *>( value->getBufferPointer() ) };
        const auto count{ eastl::min<usize>( value->getBufferSize() / sizeof( u32 ), parameter.mComponents ) };

        for ( usize index{}; index < count; ++index ) {
            switch ( parameter.mType ) {
                case ShaderValueType::eInt: parameter.mDefault[as<glm::length_t>( index )] = as<f32>( std::bit_cast<i32>( words[index] ) ); break;
                case ShaderValueType::eUint: parameter.mDefault[as<glm::length_t>( index )] = as<f32>( words[index] ); break;
                default: parameter.mDefault[as<glm::length_t>( index )] = std::bit_cast<f32>( words[index] ); break;
            }
        }
    }

    static auto ReadParameter( slang::ProgramLayout &program, slang::VariableLayoutReflection &field ) -> ShaderParameter {
        auto &type{ *field.getTypeLayout()->getType() };
        auto &variable{ *field.getVariable() };
        const auto fullName{ GetFullName( type ) };

        ShaderParameter parameter{
            .mName = field.getName(),
            .mOffset = as<u32>( field.getOffset() ),
            .mSize = as<u32>( field.getTypeLayout()->getSize() ),
        };

        const auto reject{ [&]( cstr reason ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "error: parameter '{}' is a '{}': {}", parameter.mName.c_str(), GetWrittenName( type ), reason ) );
        } };

        switch ( type.getKind() ) {
            case slang::TypeReflection::Kind::Scalar:
            case slang::TypeReflection::Kind::Vector: {
                const auto scalar{ FindScalarType( type ) };

                if ( !scalar ) {
                    reject( "parameters are float, int or uint, alone or up to four; for a switch use uint." );
                }

                parameter.mType = *scalar;
                parameter.mComponents = as<u32>( type.getKind() == slang::TypeReflection::Kind::Vector ? type.getElementCount() : 1 );
                ReadDefault( variable, parameter );
                break;
            }
            case slang::TypeReflection::Kind::Matrix: {
                if ( type.getRowCount() != 4 || type.getColumnCount() != 4 || type.getScalarType() != slang::TypeReflection::ScalarType::Float32 ) {
                    reject( "a matrix parameter is a float4x4." );
                }

                parameter.mType = ShaderValueType::eMatrix;
                break;
            }
            default: {
                const auto resource{ FindResourceType( std::string_view{ fullName }.substr( 0, fullName.find( '<' ) ) ) };

                if ( !resource ) {
                    reject( "parameters are numbers and the resource types of Mikoto.slang." );
                }

                parameter.mType = *resource;

                if ( parameter.IsBuffer() ) {
                    const auto element{ GetGenericArgument( fullName ) };

                    if ( auto *elementType{ program.findTypeByName( element.c_str() ) } ) {
                        parameter.mElement = GetWrittenName( *elementType ).c_str();
                        parameter.mStride = as<u32>( program.getTypeLayout( elementType, slang::LayoutRules::DefaultStructuredBuffer )->getStride() );
                    }
                    else {
                        reject( "its element's type is unknown." );
                    }
                }

                break;
            }
        }

        for ( u32 index{}; index < variable.getUserAttributeCount(); ++index ) {
            auto &attribute{ *variable.getUserAttributeByIndex( index ) };
            const std::string_view name{ attribute.getName() };

            if ( name == "Range" ) {
                parameter.mHasRange = SLANG_SUCCEEDED( attribute.getArgumentValueFloat( 0, &parameter.mMin ) ) &&
                                      SLANG_SUCCEEDED( attribute.getArgumentValueFloat( 1, &parameter.mMax ) );
            }
            else if ( name == "Color" ) {
                parameter.mIsColor = true;
            }
        }

        return parameter;
    }

    static auto ReadParameters( slang::ProgramLayout &program, slang::TypeReflection &type ) -> ShaderParameterLayout {
        auto &layout{ *program.getTypeLayout( &type, slang::LayoutRules::DefaultStructuredBuffer ) };

        ShaderParameterLayout result{
            .mStruct = type.getName(),
            .mSize = as<u32>( layout.getSize() ),
        };

        for ( u32 index{}; index < layout.getFieldCount(); ++index ) {
            result.mParameters.push_back( ReadParameter( program, *layout.getFieldByIndex( index ) ) );
        }

        return result;
    }

    static auto GetEntryStage( SlangStage stage ) -> ShaderEntryStage {
        switch ( stage ) {
            case SLANG_STAGE_COMPUTE: return ShaderEntryStage::eCompute;
            case SLANG_STAGE_VERTEX: return ShaderEntryStage::eVertex;
            case SLANG_STAGE_FRAGMENT: return ShaderEntryStage::ePixel;
            default: return ShaderEntryStage::eOther;
        }
    }

    auto ShaderCompiler::Reflect( const ShaderCompileRequest &request ) -> ShaderReflection {
        MKT_BEGIN_PROFILER_NAMED();

        const auto source{ GetSourcePath( request ) };
        auto lease{ Acquire() };
        auto &context{ lease.GetContext() };
        const auto session{ context.CreateSession( request.mTarget, mDescription ) };
        const auto module{ LoadModule( *session, source ) };

        Slang::ComPtr<slang::IBlob> diagnostics{};
        auto *program{ module->getLayout( 0, diagnostics.writeRef() ) };

        if ( !program ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Shader '{}': {}", source.generic_string(), GetDiagnostics( diagnostics, "it has no layout." ).c_str() ) );
        }

        ShaderReflection reflection{ .mDependencies = CollectDependencies( *session, *module, source ) };

        for ( SlangInt32 index{}; index < module->getDefinedEntryPointCount(); ++index ) {
            Slang::ComPtr<slang::IEntryPoint> entry{};

            if ( SLANG_FAILED( module->getDefinedEntryPoint( index, entry.writeRef() ) ) || !entry ) {
                continue;
            }

            auto &layout{ *entry->getLayout()->getEntryPointByIndex( 0 ) };
            SlangUInt groupSize[3]{ 1, 1, 1 };
            layout.getComputeThreadGroupSize( std::size( groupSize ), groupSize );

            reflection.mEntryPoints.push_back( ShaderEntryPoint{
                .mName = layout.getName(),
                .mStage = GetEntryStage( layout.getStage() ),
                .mGroupSize = { as<u32>( groupSize[0] ), as<u32>( groupSize[1] ), as<u32>( groupSize[2] ) },
            } );
        }

        // Mikoto.slang names the parameter struct so ( MKT_SHADER_PARAMETERS ).
        if ( auto *parameters{ program->findTypeByName( "MktShaderParameters" ) } ) {
            reflection.mParameters = ReadParameters( *program, *parameters );
        }

        auto *effect{ program->findTypeByName( "IScreenEffect" ) };

        for ( const auto declaration: module->getModuleReflection()->getChildrenOfKind<slang::DeclReflection::Kind::Struct>() ) {
            auto *type{ effect ? declaration->getType() : nullptr };

            if ( type && program->isSubType( type, effect ) ) {
                reflection.mEffects.push_back( ReadParameters( *program, *type ) );
            }
        }

        return reflection;
    }

    auto ShaderCompiler::Compile( const ShaderCompileRequest &request ) -> CompiledShader {
        MKT_BEGIN_PROFILER_NAMED();

        const auto source{ GetSourcePath( request ) };

        auto lease{ Acquire() };
        auto &context{ lease.GetContext() };

        const auto session{ context.CreateSession( request.mTarget, mDescription ) };
        const auto module{ LoadModule( *session, source ) };
        Slang::ComPtr<slang::IBlob> diagnostics{};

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
            SLANG_SUCCEEDED( session->createCompositeComponentType( components, std::size( components ), program.writeRef(), diagnostics.writeRef() ) ) &&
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
            .mDependencies = CollectDependencies( *session, *module, source ),
        };
    }
}// namespace mikoto::shaders

#endif// !defined( MIKOTO_PLATFORM_ANDROID )
