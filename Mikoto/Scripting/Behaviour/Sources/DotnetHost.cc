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

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Filesystem/Path.hh>

#include <Logging/Logger.hh>

#include <Scripting/Behaviour/DotnetHost.hh>

#if MIKOTO_ENABLE_DOTNET_SCRIPTING
#include <coreclr_delegates.h>
#include <hostfxr.h>
#include <nethost.h>

#if defined( _WIN32 )
#include <Platform/Windows/Windows.hh>
#else
#include <dlfcn.h>
#endif
#endif

namespace mikoto::scripting {

#if MIKOTO_ENABLE_DOTNET_SCRIPTING
    static constexpr const char *kRuntimeConfig{ "Resources/Scripting/Mikoto.ScriptCore.runtimeconfig.json" };
    static constexpr const char *kCoreAssembly{ "Resources/Scripting/Mikoto.ScriptCore.dll" };
    static constexpr eastl::string_view kCoreAssemblyName{ "Mikoto.ScriptCore" };

    using HostString = eastl::basic_string<char_t>;

    // Type and method names are ASCII; hostfxr wants the platform's characters ( UTF-16 on Windows ).
    static auto ToHost( eastl::string_view text ) -> HostString {
        HostString result{};
        result.reserve( text.size() );

        for ( const auto character: text ) {
            result.push_back( static_cast<char_t>( character ) );
        }

        return result;
    }

    static auto PathToHost( const filesystem::Path &path ) -> HostString {
#if defined( _WIN32 )
        return filesystem::Path{ path.GetAbsolute() }.GetPathTyped<eastl::wstring>();
#else
        return path.GetAbsolute();
#endif
    }

    struct LoadedHost {
        load_assembly_and_get_function_pointer_fn mLoad{};
        HostString mAssembly{};
    };

    static auto FindSymbol( const char_t *library, const char *name ) -> void * {
#if defined( _WIN32 )
        static const auto module{ LoadLibraryW( library ) };
        return module ? reinterpret_cast<void *>( GetProcAddress( module, name ) ) : nullptr;
#else
        static const auto module{ dlopen( library, RTLD_NOW | RTLD_LOCAL ) };
        return module ? dlsym( module, name ) : nullptr;
#endif
    }

    // Initializing hostfxr again in a process that already runs CoreCLR returns a handle to that
    // runtime, so this host and the older bridge share one CLR.
    static auto LoadHost() -> eastl::optional<LoadedHost> {
        core::usize length{};
        ( void )get_hostfxr_path( nullptr, &length, nullptr );
        eastl::vector<char_t> hostPath( length );

        if ( length == 0 || get_hostfxr_path( hostPath.data(), &length, nullptr ) != 0 ) {
            MKT_CORE_LOGGER_ERROR( "C#: .NET hostfxr was not found. Install the .NET 10 runtime." );
            return eastl::nullopt;
        }

        const auto initialize{ reinterpret_cast<hostfxr_initialize_for_runtime_config_fn>( FindSymbol( hostPath.data(), "hostfxr_initialize_for_runtime_config" ) ) };
        const auto getDelegate{ reinterpret_cast<hostfxr_get_runtime_delegate_fn>( FindSymbol( hostPath.data(), "hostfxr_get_runtime_delegate" ) ) };
        const auto close{ reinterpret_cast<hostfxr_close_fn>( FindSymbol( hostPath.data(), "hostfxr_close" ) ) };

        if ( !initialize || !getDelegate || !close ) {
            MKT_CORE_LOGGER_ERROR( "C#: could not load the hostfxr entry points." );
            return eastl::nullopt;
        }

        const filesystem::Path config{ kRuntimeConfig };
        const filesystem::Path assembly{ kCoreAssembly };

        if ( !config.Exists() || !assembly.Exists() ) {
            MKT_CORE_LOGGER_ERROR( "C#: Resources/Scripting is missing. Build the MikotoScriptCore target and run from the editor's output folder." );
            return eastl::nullopt;
        }

        hostfxr_handle context{};
        const auto status{ initialize( PathToHost( config ).c_str(), nullptr, &context ) };

        if ( status < 0 || !context ) {
            if ( context ) {
                close( context );
            }

            MKT_CORE_LOGGER_ERROR( "C#: hostfxr initialization failed ({:#x}). A .NET 10 runtime is required.", static_cast<core::u32>( status ) );
            return eastl::nullopt;
        }

        void *load{};
        const auto delegateStatus{ getDelegate( context, hdt_load_assembly_and_get_function_pointer, &load ) };
        close( context );

        if ( delegateStatus != 0 || !load ) {
            MKT_CORE_LOGGER_ERROR( "C#: the assembly loader is unavailable ({:#x}).", static_cast<core::u32>( delegateStatus ) );
            return eastl::nullopt;
        }

        return LoadedHost{ .mLoad = reinterpret_cast<load_assembly_and_get_function_pointer_fn>( load ), .mAssembly = PathToHost( assembly ) };
    }

    auto DotnetHost::GetFunction( eastl::string_view type, eastl::string_view method ) -> void * {
        // One attempt per process: a missing runtime is reported once.
        static const auto host{ LoadHost() };

        if ( !host ) {
            return nullptr;
        }

        eastl::string qualified{ type };
        qualified.append( ", " ).append( kCoreAssemblyName.data(), kCoreAssemblyName.size() );

        void *function{};
        const auto status{ host->mLoad( host->mAssembly.c_str(), ToHost( eastl::string_view{ qualified } ).c_str(), ToHost( method ).c_str(), UNMANAGEDCALLERSONLY_METHOD, nullptr, &function ) };

        if ( status != 0 || !function ) {
            const eastl::string methodName{ method };
            MKT_CORE_LOGGER_ERROR( "C#: {}.{} is not in Mikoto.ScriptCore ({:#x}).", eastl::string{ type }.c_str(), methodName.c_str(), static_cast<core::u32>( status ) );
            return nullptr;
        }

        return function;
    }
#else
    auto DotnetHost::GetFunction( eastl::string_view type, eastl::string_view method ) -> void * {
        ( void )type;
        ( void )method;
        MKT_CORE_LOGGER_ERROR( "C#: enable MIKOTO_ENABLE_DOTNET_SCRIPTING and rebuild to run C# behaviours." );
        return nullptr;
    }
#endif

}// namespace mikoto::scripting
