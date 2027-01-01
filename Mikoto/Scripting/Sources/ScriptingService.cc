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
#include <cctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>

#include <fmt/format.h>

#include <Core/Profiler.hh>

#include <Filesystem/FileSystem.hh>

#include <Logging/Logger.hh>

#include <Multiplayer/MultiplayerSystem.hh>

#include <FrameGraph/ShaderLibrary.hh>

#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Modules/Surfaces/UserShaderWorld.hh>

#include <Scripting/Api/LuaScriptApi.hh>
#include <Scripting/Behaviour/BehaviourRuntime.hh>
#include <Scripting/Behaviour/BehaviourWorldSystem.hh>
#include <Scripting/Behaviour/DotnetBehaviourRuntime.hh>
#include <Scripting/Behaviour/LuaBehaviourRuntime.hh>
#include <Scripting/Behaviour/NativeBehaviourRuntime.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Game/GameFlow.hh>
#include <Scripting/ScriptingService.hh>

namespace mikoto::scripting {

    // The name a new script takes; a taken name gets a number ( NewBehaviour1, NewBehaviour2, ... ).
    // Not Behaviour: a class of that name would hide the base class it derives from.
    static constexpr std::string_view kDefaultScriptName{ "NewBehaviour" };

    // The templates spell the class name as {0}. Each shows the messages and a field, so a new
    // script already does something visible: it turns its actor. The C# base is named in full,
    // so a script its author calls Behaviour still derives from the engine's.
    static constexpr std::string_view kCSharpTemplate{ R"cs(using Mikoto;

/// <summary>A behaviour ( Unity's MonoBehaviour ): add it to an actor in the Inspector.</summary>
public sealed class {0} : Mikoto.Behaviour
{{
    [Tooltip("Degrees per second about the actor's up axis.")]
    public float Speed = 90f;

    private void Start()
    {{
    }}

    private void Update()
    {{
        Transform.Rotate(new Vector3(0f, Speed * Time.DeltaTime, 0f));
    }}
}}
)cs" };

    static constexpr std::string_view kLuaTemplate{ R"lua(-- A behaviour ( Unity's MonoBehaviour ): the table this file returns is its class. Add it to
-- an actor in the Inspector; Properties are its fields there.
local {0} = {{
    Properties = {{
        Speed = {{ Default = 90, Tooltip = "Degrees per second about the actor's up axis." }},
    }},
}}

function {0}:Start()
end

function {0}:Update()
    self.Transform:Rotate( Vector3( 0, self.Speed * Time.DeltaTime, 0 ) )
end

return {0}
)lua" };

    // {1} is the include guard.
    static constexpr std::string_view kNativeHeaderTemplate{ R"cpp(#ifndef {1}
#define {1}

#include <MikotoScript.hh>

// A behaviour ( Unreal's UCLASS on a Unity-style component ): MikotoHeaderTool reflects it,
// so it shows in the Inspector's Add Behaviour menu once the scripts build.
MKT_CLASS()
class {0} final : public mikoto::script::Behaviour {{
    MKT_GENERATED_BODY()

public:
    auto Start() -> void override;
    auto Update() -> void override;

    MKT_PROPERTY( Tooltip = "Degrees per second about the actor's up axis." )
    float Speed{{ 90.0f }};
}};

#endif// {1}
)cpp" };

    static constexpr std::string_view kNativeSourceTemplate{ R"cpp(#include "{0}.hh"

using namespace mikoto::script;

auto {0}::Start() -> void {{
}}

auto {0}::Update() -> void {{
    GetTransform().Rotate( Vector3{{ 0.0f, Speed * Time::GetDeltaTime(), 0.0f }} );
}}
)cpp" };

    static auto GetExtension( ScriptLanguage language ) -> std::string_view {
        switch ( language ) {
            case ScriptLanguage::eCSharp: return ".cs";
            case ScriptLanguage::eLua: return ".lua";
            case ScriptLanguage::eNative: return ".hh";
            default: return {};
        }
    }

    // C# and C++ name the class after the file, so the file's name must be an identifier.
    static auto IsIdentifier( std::string_view name ) -> bool {
        const auto letter{ []( char character ) { return std::isalpha( static_cast<unsigned char>( character ) ) || character == '_'; } };
        const auto digit{ []( char character ) { return std::isdigit( static_cast<unsigned char>( character ) ) != 0; } };
        return !name.empty() && letter( name.front() ) && std::all_of( name.begin() + 1, name.end(), [&]( char character ) { return letter( character ) || digit( character ); } );
    }

    // Never over an existing file: a template only starts a script.
    static auto WriteNew( const std::filesystem::path &path, std::string_view text ) -> bool {
        std::error_code error{};

        if ( std::filesystem::exists( path, error ) ) {
            return false;
        }

        std::filesystem::create_directories( path.parent_path(), error );
        std::ofstream stream{ path, std::ios::binary };
        stream << text;
        return static_cast<bool>( stream );
    }

    ScriptingService::ScriptingService() = default;

    ScriptingService::~ScriptingService() {
        Shutdown();
    }

    auto ScriptingService::Initialize() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( mIsInitialized ) {
            return;
        }

        MKT_CORE_LOGGER_INFO( "Initializing ScriptingService..." );

        mLuaBehaviours = eastl::make_unique<LuaBehaviourRuntime>();
        mDotnetBehaviours = eastl::make_unique<DotnetBehaviourRuntime>();
        mNativeBehaviours = eastl::make_unique<NativeBehaviourRuntime>();
        BehaviourRuntimes::Register( *mLuaBehaviours );
        BehaviourRuntimes::Register( *mDotnetBehaviours );
        BehaviourRuntimes::Register( *mNativeBehaviours );
        // First, so a playing world's game layer exists before its behaviours start ( GameFlow.hh ).
        GameFlowWorldSystem::Register();
        // Between them: what other machines sent is there when the scripts run.
        multiplayer::MultiplayerSystem::Register();
        BehaviourWorldSystem::Register();

        mIsInitialized = true;
    }

    auto ScriptingService::Shutdown() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( !mIsInitialized ) {
            return;
        }

        MKT_CORE_LOGGER_INFO( "Shutting down ScriptingService..." );

        // Every world's behaviours end with its system; the runtimes go last.
        BehaviourWorldSystem::Unregister();
        multiplayer::MultiplayerSystem::Unregister();
        GameFlowWorldSystem::Unregister();
        BehaviourRuntimes::Unregister( *mLuaBehaviours );
        BehaviourRuntimes::Unregister( *mDotnetBehaviours );
        BehaviourRuntimes::Unregister( *mNativeBehaviours );

        mNativeBehaviours.reset();
        mDotnetBehaviours.reset();
        mLuaBehaviours.reset();

        mIsInitialized = false;
    }

    // Behaviours run in each world's systems ( BehaviourWorldSystem ), not here.
    auto ScriptingService::Update( [[maybe_unused]] float timeStep ) -> void {
    }

    auto ScriptingService::SetProject( const filesystem::Path &directory, const filesystem::Path &assets, const filesystem::Path &cache, bool editor ) -> void {
        ProjectScripts::SetProject( directory, assets, cache );
        ProjectScripts::SetEditor( editor );

        // The project's shaders include each other by their paths in it. Those of the last project are over.
        if ( auto *renderer{ graphics::RenderSystem::GetPtr() } ) {
            renderer->GetShaderLibrary()->SetProjectPath( directory );

            if ( auto *shaders{ renderer->GetUserShaders() } ) {
                shaders->Clear();
            }
        }

        const std::string_view types{ api::GetLuaTypeDefinitions() };

        if ( editor && !filesystem::ReplaceFileContents( ProjectScripts::GetLuaTypes(), types.data(), types.size() ) ) {
            MKT_CORE_LOGGER_WARN( "The Lua types for code editors could not be written to the project's cache." );
        }
    }

    auto ScriptingService::SetInputFocus( bool focused, bool pointerOver ) -> void {
        mInputFocused = focused;
        mPointerOverInput = focused && pointerOver;
    }

    auto ScriptingService::SetGameView( const core::float2 &pointer, const core::float2 &size ) -> void {
        mPointer = pointer;
        mViewSize = size;
    }

    auto ScriptingService::SetTouches( eastl::vector<GameTouch> touches ) -> void {
        mTouches = eastl::move( touches );
    }

    auto ScriptingService::SetPaused( const bool paused ) -> void {
        if ( mPaused != paused ) {
            mPaused = paused;
            BehaviourWorldSystem::SetApplicationPaused( paused );
        }
    }

    auto ScriptingService::GetCursor() -> GameCursor & {
        return mCursor;
    }

    auto ScriptingService::GetPointer() const -> const core::float2 & {
        return mPointer;
    }

    auto ScriptingService::GetViewSize() const -> const core::float2 & {
        return mViewSize;
    }

    auto ScriptingService::HasInputFocus() const -> bool {
        return mInputFocused;
    }

    auto ScriptingService::IsPointerOverInput() const -> bool {
        return mPointerOverInput;
    }

    auto ScriptingService::GetScriptDirectory( ScriptLanguage language ) const -> filesystem::Path {
        switch ( language ) {
            case ScriptLanguage::eCSharp: return ProjectScripts::GetCSharpProject().GetDirectory();
            case ScriptLanguage::eLua: return ProjectScripts::GetLuaScriptsDirectory();
            case ScriptLanguage::eNative: return ProjectScripts::GetNativeScriptsDirectory();
            default: return {};
        }
    }

    auto ScriptingService::ExecuteLua( const scene::World &world, const eastl::string_view code, eastl::string &output ) -> bool {
        if ( !mLuaBehaviours ) {
            output = "Lua is not running.";
            return false;
        }

        return mLuaBehaviours->Execute( world, code, output );
    }

    auto ScriptingService::CreateScript( ScriptLanguage language, const filesystem::Path &path ) -> bool {
        const auto file{ path.GetPathTyped<std::filesystem::path>() };
        const auto name{ file.stem().string() };

        if ( language != ScriptLanguage::eLua && !IsIdentifier( name ) ) {
            return false;
        }

        switch ( language ) {
            case ScriptLanguage::eCSharp: return WriteNew( file, fmt::format( fmt::runtime( kCSharpTemplate ), name ) );
            case ScriptLanguage::eLua: return WriteNew( file, fmt::format( fmt::runtime( kLuaTemplate ), name ) );
            case ScriptLanguage::eNative: {
                // A header and its source, whichever of the two the path names.
                auto header{ file };
                auto source{ file };
                header.replace_extension( ".hh" );
                source.replace_extension( ".cpp" );

                auto guard{ name + "_HH" };
                std::transform( guard.begin(), guard.end(), guard.begin(), []( unsigned char character ) { return static_cast<char>( std::toupper( character ) ); } );

                // Both or neither: a header without its source would not build.
                if ( std::filesystem::exists( source ) || !WriteNew( header, fmt::format( fmt::runtime( kNativeHeaderTemplate ), name, guard ) ) ) {
                    return false;
                }

                return WriteNew( source, fmt::format( fmt::runtime( kNativeSourceTemplate ), name ) );
            }
            default: return false;
        }
    }

    auto ScriptingService::CreateScript( ScriptLanguage language, eastl::string_view name ) -> filesystem::Path {
        const auto directory{ GetScriptDirectory( language ).GetPathTyped<std::filesystem::path>() };
        const auto extension{ GetExtension( language ) };

        if ( directory.empty() || extension.empty() ) {
            return {};
        }

        const std::string stem{ name.empty() ? std::string{ kDefaultScriptName } : std::string{ name.data(), name.size() } };
        auto path{ directory / ( stem + std::string{ extension } ) };

        // A taken name gets the first free number; C++ checks its source too.
        for ( core::u32 suffix{ 1 }; std::filesystem::exists( path ) || std::filesystem::exists( std::filesystem::path{ path }.replace_extension( ".cpp" ) ); ++suffix ) {
            path = directory / fmt::format( "{}{}{}", stem, suffix, extension );
        }

        return CreateScript( language, filesystem::Path{ path } ) ? filesystem::Path{ path } : filesystem::Path{};
    }

}// namespace mikoto::scripting
