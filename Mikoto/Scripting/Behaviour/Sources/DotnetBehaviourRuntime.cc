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

#include <Logging/Logger.hh>

#include <Scene/Components/ScriptingComponents.hh>

#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Behaviour/DotnetBehaviourRuntime.hh>
#include <Scripting/Behaviour/DotnetHost.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting {

    static constexpr eastl::string_view kHostType{ "Mikoto.Hosting.BehaviourHost" };
    static constexpr eastl::string_view kBindMethod{ "Bind" };

    using BindFunction = core::i32 ( * )( const void *api, DotnetBehaviourHost *host );

    class DotnetBehaviourInstance final : public IBehaviourInstance {
    public:
        DotnetBehaviourInstance( const DotnetBehaviourHost &host, std::intptr_t handle ) : mHost{ host }, mHandle{ handle } {
        }

        DotnetBehaviourInstance( const DotnetBehaviourInstance & ) = delete;

        auto operator=( const DotnetBehaviourInstance & ) -> DotnetBehaviourInstance & = delete;

        // The host catches and logs script exceptions.
        auto Send( BehaviourMessage message, const void *argument ) -> void override {
            mHost.mSend( mHandle, static_cast<core::u32>( message ), argument );
        }

        auto SetFields( eastl::string_view fields ) -> void override {
            const eastl::string text{ fields };
            mHost.mSetFields( mHandle, text.c_str() );
        }

        auto CaptureFields() -> eastl::optional<eastl::string> override {
            auto *fields{ mHost.mCaptureFields( mHandle ) };

            if ( fields == nullptr ) {
                return eastl::nullopt;
            }

            eastl::string text{ fields };
            mHost.mFreeText( fields );
            return text;
        }

        auto Invoke( eastl::string_view method, eastl::string_view arguments ) -> eastl::optional<eastl::string> override {
            const eastl::string name{ method };
            const eastl::string values{ arguments };
            auto *result{ mHost.mInvoke( mHandle, name.c_str(), values.c_str() ) };

            if ( result == nullptr ) {
                return eastl::nullopt;
            }

            eastl::string text{ result };
            mHost.mFreeText( result );
            return text;
        }

        ~DotnetBehaviourInstance() override {
            mHost.mRelease( mHandle );
        }

    private:
        const DotnetBehaviourHost &mHost;
        std::intptr_t mHandle{};
    };

    // A slot names the C# project, as Unity's components name a script; the runtime runs that
    // project's build. A slot naming an assembly runs it directly.
    static auto GetAssembly( const filesystem::Path &source ) -> eastl::string {
        static constexpr eastl::string_view kProjectExtension{ "csproj" };
        const auto resolved{ ProjectScripts::Resolve( source ) };
        return resolved.GetNormalizedExtension() == kProjectExtension ? ProjectScripts::GetCSharpAssembly( resolved ).GetAbsolute() : resolved.GetAbsolute();
    }

    auto DotnetBehaviourRuntime::GetLanguage() const -> ScriptLanguage {
        return ScriptLanguage::eCSharp;
    }

    auto DotnetBehaviourRuntime::Bind() -> bool {
        if ( mAttempted ) {
            return mBound;
        }

        mAttempted = true;
        const auto bind{ reinterpret_cast<BindFunction>( DotnetHost::GetFunction( kHostType, kBindMethod ) ) };

        if ( bind == nullptr ) {
            return false;
        }

        // The host checks the table's size and version, and ScriptApi.Bind the API's hash.
        mBound = bind( &api::GetScriptApi(), &mHost ) == 1;

        if ( !mBound ) {
            MKT_CORE_LOGGER_ERROR( "C#: Mikoto.ScriptCore was built against another scripting API; rebuild it." );
        }

        return mBound;
    }

    // Assemblies load when their first class is described.
    auto DotnetBehaviourRuntime::BeginSession( scene::World &world ) -> void {
        ( void )world;
    }

    auto DotnetBehaviourRuntime::EndSession( scene::World &world ) -> void {
        if ( mBound ) {
            mHost.mEndSession( ScriptContext::GetWorldId( world ) );
        }
    }

    auto DotnetBehaviourRuntime::Tick( scene::World &world, BehaviourTick tick ) -> bool {
        return mBound && mHost.mTick( ScriptContext::GetWorldId( world ), static_cast<core::u32>( tick ) ) != 0;
    }

    auto DotnetBehaviourRuntime::Describe( scene::World &world, const scene::BehaviourSlot &slot ) -> eastl::optional<BehaviourClassInfo> {
        if ( !Bind() ) {
            return eastl::nullopt;
        }

        const auto assembly{ GetAssembly( slot.mSource ) };
        Track( assembly );
        DotnetBehaviourClass managed{};

        if ( mHost.mDescribe( ScriptContext::GetWorldId( world ), assembly.c_str(), slot.mClassName.c_str(), &managed ) != 1 ) {
            return eastl::nullopt;
        }

        BehaviourClassInfo info{ .mExecutionOrder = managed.mExecutionOrder, .mExecuteInEditMode = managed.mExecuteInEditMode != 0 };

        for ( core::usize index{}; index < info.mMessages.size(); ++index ) {
            info.mMessages.set( index, ( ( managed.mMessages >> index ) & 1 ) != 0 );
        }

        return info;
    }

    auto DotnetBehaviourRuntime::Track( const eastl::string &assembly ) -> void {
        if ( mAssemblies.contains( assembly ) ) {
            return;
        }

        std::error_code error{};
        mAssemblies[assembly] = std::filesystem::last_write_time( std::filesystem::u8path( assembly.c_str() ), error );

        // The editor builds the scripts by itself and reloads them; a game only has what it came with.
        if ( error && !ProjectScripts::IsEditor() ) {
            MKT_CORE_LOGGER_ERROR( "C#: {} is missing, so none of its scripts run. Build the scripts before you start or package the game.", assembly.c_str() );
        }
    }

    // A rebuilt assembly loads again in a new context for every world; behaviours of the old one
    // keep running until the behaviour system recreates them.
    auto DotnetBehaviourRuntime::Reload() -> void {
        bool changed{};

        for ( auto &[assembly, written]: mAssemblies ) {
            std::error_code error{};
            const auto current{ std::filesystem::last_write_time( std::filesystem::u8path( assembly.c_str() ), error ) };

            if ( !error && current != written ) {
                written = current;
                changed = true;
            }
        }

        if ( changed && mBound ) {
            mHost.mReloadAssemblies();
            ++mGeneration;
        }
    }

    auto DotnetBehaviourRuntime::GetGeneration() const -> core::u64 {
        return mGeneration;
    }

    // The host describes classes in a metadata session of its own; ending it unloads the old
    // assembly, so a rebuilt one is read afresh.
    static constexpr core::u64 kMetadataWorld{ ~core::u64{} };

    auto DotnetBehaviourRuntime::ListClasses( const filesystem::Path &source ) -> eastl::vector<BehaviourSchema> {
        if ( !Bind() ) {
            return {};
        }

        const auto assembly{ GetAssembly( source ) };
        std::error_code error{};
        const auto written{ std::filesystem::last_write_time( std::filesystem::u8path( assembly.c_str() ), error ) };

        if ( error ) {
            return {};
        }

        auto &list{ mClassLists[assembly] };

        if ( list.mWritten == written ) {
            return list.mClasses;
        }

        mHost.mEndSession( kMetadataWorld );
        auto *json{ mHost.mListClasses( assembly.c_str() ) };

        if ( json == nullptr ) {
            return {};
        }

        list = { .mWritten = written, .mClasses = BehaviourSchema::ParseList( json ) };
        mHost.mFreeText( json );
        return list.mClasses;
    }

    auto DotnetBehaviourRuntime::Create( const BehaviourCreateInfo &info ) -> eastl::unique_ptr<IBehaviourInstance> {
        if ( !Bind() ) {
            return nullptr;
        }

        const auto assembly{ GetAssembly( info.mSlot.mSource ) };
        const auto handle{ mHost.mCreate( info.mReference.mWorld, assembly.c_str(), info.mSlot.mClassName.c_str(), &info.mReference, info.mSlot.mFields.c_str() ) };

        if ( handle == 0 ) {
            return nullptr;
        }

        return eastl::make_unique<DotnetBehaviourInstance>( mHost, handle );
    }

}// namespace mikoto::scripting
