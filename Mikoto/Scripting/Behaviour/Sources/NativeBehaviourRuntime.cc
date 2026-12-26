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
#include <string>
#include <system_error>

#include <EASTL/shared_ptr.h>

#include <ankerl/unordered_dense.h>

#include <Logging/Logger.hh>

#include <Scene/Components/ScriptingComponents.hh>

#include <Scripting/Api/MikotoBehaviourAbi.hh>
#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Behaviour/NativeBehaviourRuntime.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Behaviour/ScriptBuilder.hh>

#include "ScriptApiImplementation.g.hh"

#if defined( _WIN32 )
#include <Platform/Windows/Windows.hh>
#else
#include <dlfcn.h>
#endif

namespace mikoto::scripting {

    /** A loaded library, unloaded when destroyed. */
    class NativeLibrary final {
    public:
        explicit NativeLibrary( const std::string &path ) {
#if defined( _WIN32 )
            mHandle = LoadLibraryA( path.c_str() );
#else
            mHandle = dlopen( path.c_str(), RTLD_NOW | RTLD_LOCAL );
#endif
        }

        NativeLibrary( const NativeLibrary & ) = delete;

        auto operator=( const NativeLibrary & ) -> NativeLibrary & = delete;

        MKT_NODISCARD auto IsLoaded() const -> bool {
            return mHandle != nullptr;
        }

        MKT_NODISCARD auto Find( const char *name ) const -> void * {
#if defined( _WIN32 )
            return reinterpret_cast<void *>( GetProcAddress( static_cast<HMODULE>( mHandle ), name ) );
#else
            return dlsym( mHandle, name );
#endif
        }

        ~NativeLibrary() {
            if ( !mHandle ) {
                return;
            }
#if defined( _WIN32 )
            FreeLibrary( static_cast<HMODULE>( mHandle ) );
#else
            dlclose( mHandle );
#endif
        }

    private:
        void *mHandle{};
    };

    /** A module as loaded: a copy of the built file and its debug symbols, so a rebuild can write
     * the originals while instances still run the old code and a debugger reads its symbols. The
     * copy has a folder of its own, which goes with the module.
     */
    struct NativeModule {
        eastl::unique_ptr<NativeLibrary> mLibrary{};
        const abi::BehaviourModule *mModule{};
        std::filesystem::path mFolder{};

        NativeModule() = default;
        NativeModule( const NativeModule & ) = delete;
        auto operator=( const NativeModule & ) -> NativeModule & = delete;

        ~NativeModule() {
            mLibrary.reset();
            std::error_code error{};
            std::filesystem::remove_all( mFolder, error );
        }

        MKT_NODISCARD auto FindClass( eastl::string_view name ) const -> const abi::BehaviourClassEntry * {
            for ( core::u32 index{}; index < mModule->mClassCount; ++index ) {
                if ( name == mModule->mClasses[index].mName ) {
                    return &mModule->mClasses[index];
                }
            }

            return nullptr;
        }
    };

    /** A module file and its newest load; a failed load is kept as empty until the file changes. */
    struct NativeModuleFile {
        eastl::shared_ptr<NativeModule> mModule{};
        std::filesystem::file_time_type mWritten{};
    };

    struct NativeModules {
        ankerl::unordered_dense::map<std::string, NativeModuleFile> mByPath{};
        core::u64 mGeneration{};
    };

    // Where loaded copies go, in the temp folder.
    static constexpr const char *kCopyFolder{ "MikotoNativeModules" };

    // A module's debug symbols lie beside it, named after it ( ScriptBuilder's PDB_NAME ).
    static constexpr const char *kSymbolsExtension{ ".pdb" };

    static auto GetCopyFolder() -> std::filesystem::path {
        std::error_code error{};
        return std::filesystem::temp_directory_path( error ) / kCopyFolder;
    }

    // Copies stay behind when an editor crashes, or when a debugger still holds their symbols as
    // the module unloads. Windows cannot delete a library that is loaded, so a folder whose module
    // cannot be deleted belongs to a running editor and stays whole.
    static auto RemoveUnusedCopies() -> void {
        std::error_code error{};

        for ( const auto &copy: std::filesystem::directory_iterator{ GetCopyFolder(), error } ) {
            bool used{};

            for ( const auto &file: std::filesystem::directory_iterator{ copy.path(), error } ) {
                if ( file.path().extension() != kSymbolsExtension ) {
                    std::filesystem::remove( file.path(), error );
                    used |= static_cast<bool>( error );
                }
            }

            if ( !used ) {
                std::filesystem::remove_all( copy.path(), error );
            }
        }
    }

    // A new folder for one load. Creating it fails when it exists, so two editors never share one.
    static auto CreateCopyFolder() -> std::filesystem::path {
        std::error_code error{};
        const auto parent{ GetCopyFolder() };
        std::filesystem::create_directories( parent, error );

        for ( core::u64 index{ 1 }; !error; ++index ) {
            const auto folder{ parent / std::to_string( index ) };

            if ( std::filesystem::create_directory( folder, error ) ) {
                return folder;
            }
        }

        MKT_CORE_LOGGER_ERROR( "C++: could not create a folder in {}: {}", parent.string(), error.message() );
        return {};
    }

    class NativeBehaviourInstance final : public IBehaviourInstance {
    public:
        NativeBehaviourInstance( eastl::shared_ptr<NativeModule> module, const abi::BehaviourClassEntry &entry, void *instance )
            : mModule{ eastl::move( module ) }, mEntry{ entry }, mInstance{ instance } {
        }

        NativeBehaviourInstance( const NativeBehaviourInstance & ) = delete;

        auto operator=( const NativeBehaviourInstance & ) -> NativeBehaviourInstance & = delete;

        // The module catches its exceptions ( BehaviourRegistry ).
        auto Send( BehaviourMessage message, const void *argument ) -> void override {
            mEntry.mSend( mInstance, static_cast<core::u32>( message ), argument );
        }

        auto SetFields( eastl::string_view fields ) -> void override {
            const eastl::string text{ fields };
            mEntry.mSetFields( mInstance, text.c_str() );
        }

        auto CaptureFields() -> eastl::optional<eastl::string> override {
            const auto *fields{ mEntry.mCaptureFields( mInstance ) };
            return fields ? eastl::optional<eastl::string>{ fields } : eastl::nullopt;
        }

        auto Invoke( eastl::string_view method, eastl::string_view arguments ) -> eastl::optional<eastl::string> override {
            const eastl::string name{ method };
            const eastl::string values{ arguments };
            const auto *result{ mEntry.mInvoke( mInstance, name.c_str(), values.c_str() ) };
            return result ? eastl::optional<eastl::string>{ result } : eastl::nullopt;
        }

        ~NativeBehaviourInstance() override {
            mEntry.mDestroy( mInstance );
        }

    private:
        // Keeps the module loaded while the instance lives, across reloads.
        eastl::shared_ptr<NativeModule> mModule{};
        const abi::BehaviourClassEntry &mEntry;
        void *mInstance{};
    };

    static auto LoadModule( const std::filesystem::path &path ) -> eastl::shared_ptr<NativeModule> {
        std::error_code error{};

        // No module yet: the project has no C++ scripts, or their first build has not finished.
        // Reload loads it once a build writes it.
        if ( !std::filesystem::is_regular_file( path, error ) ) {
            return nullptr;
        }

        auto module{ eastl::make_shared<NativeModule>() };
        module->mFolder = CreateCopyFolder();

        if ( module->mFolder.empty() ) {
            return nullptr;
        }

        // The symbols come first, as a debugger looks for them while the module loads. Without them
        // the module runs all the same.
        auto symbols{ path };
        symbols += kSymbolsExtension;
        std::filesystem::copy_file( symbols, module->mFolder / symbols.filename(), error );

        const auto library{ module->mFolder / path.filename() };

        if ( !std::filesystem::copy_file( path, library, error ) ) {
            MKT_CORE_LOGGER_ERROR( "C++: could not copy the script module {}: {}", path.string(), error.message() );
            return nullptr;
        }

        module->mLibrary = eastl::make_unique<NativeLibrary>( library.string() );

        if ( !module->mLibrary->IsLoaded() ) {
            MKT_CORE_LOGGER_ERROR( "C++: could not load the script module {}", path.string() );
            return nullptr;
        }

        const auto entry{ reinterpret_cast<abi::GetBehaviourModuleFunction>( module->mLibrary->Find( abi::kBehaviourModuleExport ) ) };

        if ( entry == nullptr ) {
            MKT_CORE_LOGGER_ERROR( "C++: {} has no {}; its build must run MikotoHeaderTool", path.string(), abi::kBehaviourModuleExport );
            return nullptr;
        }

        module->mModule = entry( &api::GetScriptApi() );

        if ( module->mModule == nullptr || module->mModule->mSize != sizeof( abi::BehaviourModule ) || module->mModule->mApiHash != abi::kApiHash ) {
            MKT_CORE_LOGGER_ERROR( "C++: {} was built against another scripting API; rebuild it", path.string() );
            return nullptr;
        }

        return module;
    }

    static auto GetWriteTime( const std::filesystem::path &path ) -> eastl::optional<std::filesystem::file_time_type> {
        std::error_code error{};
        const auto written{ std::filesystem::last_write_time( path, error ) };
        return error ? eastl::nullopt : eastl::optional<std::filesystem::file_time_type>{ written };
    }

    NativeBehaviourRuntime::NativeBehaviourRuntime() : mModules{ eastl::make_unique<NativeModules>() } {
        RemoveUnusedCopies();
    }

    NativeBehaviourRuntime::~NativeBehaviourRuntime() = default;

    auto NativeBehaviourRuntime::GetLanguage() const -> ScriptLanguage {
        return ScriptLanguage::eNative;
    }

    // Modules load when their first class is described, and stay for every world.
    auto NativeBehaviourRuntime::BeginSession( scene::World &world ) -> void {
        ( void )world;
    }

    auto NativeBehaviourRuntime::EndSession( scene::World &world ) -> void {
        ( void )world;
    }

    auto NativeBehaviourRuntime::GetModule( const filesystem::Path &source ) -> eastl::shared_ptr<NativeModule> {
        // A slot names the scripts' folder ( Assets/Scripts/Cpp ): the project's module runs it.
        // A slot naming a module file runs that one.
        const auto resolved{ ProjectScripts::Resolve( source ) };
        const auto module{ resolved.IsDirectory() || resolved.GetExtension().empty() ? ProjectScripts::GetNativeModule() : resolved };
        const std::filesystem::path path{ module.GetAbsolute().c_str() };
        const auto [found, inserted]{ mModules->mByPath.try_emplace( path.string() ) };

        // While a build links the module it is not loaded: an unset write time makes the first
        // Reload after the build load it.
        if ( inserted && !ScriptBuilder::Get( ScriptBuilder::Language::eNative ).IsBuilding() ) {
            found->second.mWritten = GetWriteTime( path ).value_or( std::filesystem::file_time_type{} );
            found->second.mModule = LoadModule( path );
        }

        return found->second.mModule;
    }

    auto NativeBehaviourRuntime::Reload() -> void {
        // The module changes while the build links it, and the linker holds the file until the
        // end: a copy then fails. The build's last write is the one to load.
        if ( ScriptBuilder::Get( ScriptBuilder::Language::eNative ).IsBuilding() ) {
            return;
        }

        for ( auto &[path, file]: mModules->mByPath ) {
            const auto written{ GetWriteTime( path ) };

            if ( !written || *written == file.mWritten ) {
                continue;
            }

            // A failed build keeps the old module running; the next change tries again.
            file.mWritten = *written;

            if ( auto module{ LoadModule( path ) } ) {
                file.mModule = eastl::move( module );
                ++mModules->mGeneration;
                MKT_CORE_LOGGER_INFO( "C++: reloaded the script module {}", path.c_str() );
            }
        }
    }

    auto NativeBehaviourRuntime::GetGeneration() const -> core::u64 {
        return mModules->mGeneration;
    }

    auto NativeBehaviourRuntime::Tick( scene::World &world, BehaviourTick tick ) -> bool {
        bool ran{};

        for ( const auto &[path, file]: mModules->mByPath ) {
            if ( file.mModule && file.mModule->mModule->mTick ) {
                ran |= file.mModule->mModule->mTick( ScriptContext::GetWorldId( world ), static_cast<core::u32>( tick ) ) != 0;
            }
        }

        return ran;
    }

    auto NativeBehaviourRuntime::Describe( scene::World &world, const scene::BehaviourSlot &slot ) -> eastl::optional<BehaviourClassInfo> {
        ( void )world;
        const auto module{ GetModule( slot.mSource ) };
        const auto *entry{ module ? module->FindClass( slot.mClassName ) : nullptr };

        if ( entry == nullptr ) {
            if ( module ) {
                MKT_CORE_LOGGER_ERROR( "C++: {} has no behaviour {}", slot.mSource.GetC_Str(), slot.mClassName.c_str() );
            }

            return eastl::nullopt;
        }

        BehaviourClassInfo info{ .mExecutionOrder = entry->mExecutionOrder, .mExecuteInEditMode = entry->mExecuteInEditMode != 0 };

        for ( core::usize index{}; index < info.mMessages.size(); ++index ) {
            info.mMessages.set( index, ( ( entry->mMessages >> index ) & 1 ) != 0 );
        }

        return info;
    }

    auto NativeBehaviourRuntime::Create( const BehaviourCreateInfo &info ) -> eastl::unique_ptr<IBehaviourInstance> {
        auto module{ GetModule( info.mSlot.mSource ) };
        const auto *entry{ module ? module->FindClass( info.mSlot.mClassName ) : nullptr };
        auto *instance{ entry ? entry->mCreate( entry, &info.mReference, info.mSlot.mFields.c_str() ) : nullptr };

        if ( instance == nullptr ) {
            return nullptr;
        }

        return eastl::make_unique<NativeBehaviourInstance>( eastl::move( module ), *entry, instance );
    }

    auto NativeBehaviourRuntime::ListClasses( const filesystem::Path &source ) -> eastl::vector<BehaviourSchema> {
        Reload();
        const auto module{ GetModule( source ) };

        if ( !module ) {
            return {};
        }

        eastl::string json{ "[" };

        for ( core::u32 index{}; index < module->mModule->mClassCount; ++index ) {
            json += index > 0 ? "," : "";
            json += module->mModule->mClasses[index].mSchema;
        }

        json += "]";
        return BehaviourSchema::ParseList( json );
    }

}// namespace mikoto::scripting
