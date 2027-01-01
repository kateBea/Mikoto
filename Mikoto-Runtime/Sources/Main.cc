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
#include <charconv>
#include <iostream>
#include <filesystem>

#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Exception.hh>
#include <Core/YamlParser.hh>

#include <Platform/WindowsService.hh>
#include <Platform/Windows/Windows.hh>

#include <Renderer/Rhi/Utility.hh>

#include <Assets/ImageProcessing.hh>

#include <Application/AndroidStart.hh>
#include <Application/RuntimeApp.hh>
#include <Application/ExportGame.hh>
#include <Application/PackageGame.hh>


namespace fs = std::filesystem;
using namespace mikoto;
using namespace mikoto::core;

struct StartupOptions {
    fs::path mProject{};
    fs::path mPackageDirectory{};
    fs::path mResources{};
    eastl::optional<renderer::rhi::GraphicsAPI> mApi{}; /**< without it, the project's */
    mikoto::core::i32 mWidth{ 1280 };
    mikoto::core::i32 mHeight{ 720 };
    bool mFullscreen{};

    fs::path mScene{};
    runtime::NetworkStart mNetwork{};
    runtime::DebugStart mDebug{};

    bool mExports{};
    bool mTellsProgress{}; /**< in lines for a program that reads them */
    runtime::ExportRequest mExport{};

    fs::path mIcon{}; /**< of the window */
    project::ExportOrientation mOrientation{}; /**< of a phone */

    bool mShowHelp{};
};

MKT_NODISCARD static auto ExecutablePath( [[maybe_unused]] mikoto::core::cstr argument ) -> fs::path {
#if defined( MIKOTO_PLATFORM_ANDROID )
    // The program is a library in the app; its files are where the game was unpacked.
    return runtime::PrepareAndroid() / "MikotoRuntime";
#elif defined( MIKOTO_PLATFORM_WINDOWS )
    eastl::wstring path( 32768, L'\0' );
    const auto length{ GetModuleFileNameW( nullptr, path.data(), static_cast<DWORD>( path.size() ) ) };

    if ( length && length < path.size() ) {
        path.resize( length );
        return fs::path{ path.c_str() };
    }
#elif defined( MIKOTO_PLATFORM_LINUX )
    std::error_code error{};
    const auto path{ fs::read_symlink( "/proc/self/exe", error ) };

    if ( !error ) {
        return path;
    }
#endif
    return fs::absolute( fs::u8path( argument ) );
}

MKT_NODISCARD static auto ReadDimension( eastl::string_view text ) -> mikoto::core::i32 {
    constexpr mikoto::core::i32 kMaximumDimension{ 16384 };
    mikoto::core::i32 dimension{};
    const auto [end, error]{ std::from_chars( text.data(), text.data() + text.size(), dimension ) };

    if ( error != std::errc{} || end != text.data() + text.size() || dimension < 1 || dimension > kMaximumDimension ) {
        MKT_THROW_RUNTIME_ERROR( "Window dimensions must be between 1 and 16384." );
    }

    return dimension;
}

MKT_NODISCARD static auto ReadPort( eastl::string_view text ) -> mikoto::core::u16 {
    mikoto::core::u16 port{};
    const auto [end, error]{ std::from_chars( text.data(), text.data() + text.size(), port ) };

    if ( error != std::errc{} || end != text.data() + text.size() || port == 0 ) {
        MKT_THROW_RUNTIME_ERROR( "A port is a number from 1 to 65535." );
    }

    return port;
}

MKT_NODISCARD static auto ReadSystem( eastl::string_view text ) -> project::ExportSystem {
    for ( u32 index{}; index < project::kExportSystemCount; ++index ) {
        if ( const auto system{ static_cast<project::ExportSystem>( index ) }; text == project::GetExportSystemName( system ) ) {
            return system;
        }
    }

    MKT_THROW_RUNTIME_ERROR( "Games can be exported for windows, linux and android." );
}

// "linux=/home/kate/Mikoto/Player"
static auto ReadPlayer( eastl::string_view text, runtime::ExportRequest& request ) -> void {
    const auto sign{ text.find( '=' ) };

    if ( sign == eastl::string_view::npos ) {
        MKT_THROW_RUNTIME_ERROR( "A player is given as SYSTEM=FOLDER." );
    }

    const auto folder{ text.substr( sign + 1 ) };
    request.mPlayerFolders[static_cast<usize>( ReadSystem( text.substr( 0, sign ) ) )] = fs::absolute( fs::u8path( folder.begin(), folder.end() ) );
}

// TODO: Update to use Argument Parser
MKT_NODISCARD static auto ParseOptions( mikoto::core::i32 argc, char** argv, const fs::path& executable, StartupOptions options ) -> StartupOptions {
    options.mResources = executable.parent_path() / "Resources";

    for ( mikoto::core::i32 index{ 1 }; index < argc; ++index ) {
        const eastl::string_view option{ argv[index] };
        const auto value{ [&]() -> eastl::string_view {
            if ( ++index >= argc ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "Missing value for {}", option ) );
            }

            return argv[index];
        } };

        if ( option == "--help" || option == "-h" ) {
            options.mShowHelp = true;
            return options;
        }

        if ( option == "--project" || option == "--package" || option == "--resources" ) {
            const auto text{ value() };
            const auto path{ fs::absolute( fs::u8path( text.begin(), text.end() ) ) };

            if ( option == "--project" ) {
                options.mProject = path;
            }
            else if ( option == "--package" ) {
                options.mPackageDirectory = path;
            }
            else {
                options.mResources = path;
            }
        }
        else if ( option == "--export" ) {
            options.mExports = true;
        }
        else if ( option == "--system" ) {
            options.mExport.mSystems.push_back( ReadSystem( value() ) );
        }
        else if ( option == "--to" ) {
            const auto text{ value() };
            options.mExport.mFolder = fs::absolute( fs::u8path( text.begin(), text.end() ) );
        }
        else if ( option == "--player" ) {
            ReadPlayer( value(), options.mExport );
        }
        else if ( option == "--progress" ) {
            options.mTellsProgress = true;
        }
        else if ( option == "--api" ) {
            const auto api{ renderer::rhi::InferAPI( value() ) };

            if ( api == renderer::rhi::GraphicsAPI::eInvalid ) {
                MKT_THROW_RUNTIME_ERROR( "Supported renderer APIs: vulkan, d3d12, d3d11, opengl, opengles." );
            }

            if ( !renderer::rhi::IsGraphicsApiAvailable( api ) ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "{} requires Windows.", renderer::rhi::GetGraphicsApiName( api ) ) );
            }

            options.mApi = api;
        }
        else if ( option == "--width" ) {
            options.mWidth = ReadDimension( value() );
        }
        else if ( option == "--height" ) {
            options.mHeight = ReadDimension( value() );
        }
        else if ( option == "--fullscreen" ) {
            options.mFullscreen = true;
        }
        else if ( option == "--scene" ) {
            const auto text{ value() };
            options.mScene = fs::u8path( text.begin(), text.end() );
        }
        else if ( option == "--perf" ) {
            options.mDebug.mShowsPerformance = true;
        }
        else if ( option == "--debug-view" ) {
            options.mDebug.mView = runtime::FindDebugView( value() );

            if ( !options.mDebug.mView ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "Views to choose from: {}.", runtime::GetDebugViewNames() ) );
            }
        }
        else if ( option == "--server" ) {
            options.mNetwork.mRole = multiplayer::NetworkRole::eServer;
        }
        else if ( option == "--host" ) {
            options.mNetwork.mRole = multiplayer::NetworkRole::eHost;
        }
        else if ( option == "--connect" ) {
            options.mNetwork.mRole = multiplayer::NetworkRole::eClient;
            options.mNetwork.mAddress = value();
        }
        else if ( option == "--port" ) {
            options.mNetwork.mPort = ReadPort( value() );
        }
        else {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Unknown option: {}", option ) );
        }
    }

    return options;
}

// What a packaged game does without any options; nothing where no game.yaml lies beside the program.
MKT_NODISCARD static auto ReadManifest( const fs::path& executable ) -> StartupOptions {
    const auto file{ executable.parent_path() / "game.yaml" };

    if ( !fs::is_regular_file( file ) ) {
        return {};
    }

    const auto document{ core::YamlParser::ParseFile( file ) };

    if ( !document.IsMap() ) {
        MKT_THROW_RUNTIME_ERROR( "game.yaml must contain a Project path." );
    }

    const auto project{ document["Project"] };

    if ( !project.IsScalar() || project.Scalar().empty() ) {
        MKT_THROW_RUNTIME_ERROR( "game.yaml must contain a non-empty Project path." );
    }

    const auto icon{ document["Icon"].as<std::string>( "" ) };

    return {
        .mProject = executable.parent_path() / fs::u8path( project.Scalar() ),
        .mNetwork = runtime::ReadNetworkStart( document["Network"] ),
        .mIcon = icon.empty() ? fs::path{} : executable.parent_path() / fs::u8path( icon ),
        .mOrientation = project::ReadOrientation( document["Orientation"].as<std::string>( "" ).c_str() ),
    };
}

// In the console, or in a box where a game has none.
static auto ShowFailure( const char* reason, [[maybe_unused]] const bool isGame ) -> void {
    std::cerr << "MikotoRuntime: " << reason << '\n';

#if defined( MIKOTO_PLATFORM_WINDOWS )
    if ( isGame && !GetConsoleWindow() ) {
        MessageBoxA( nullptr, reason, "The game can't go on", MB_OK | MB_ICONERROR );
    }
#elif defined( MIKOTO_PLATFORM_ANDROID )
    SDL_Log( "%s", reason );
    SDL_ShowSimpleMessageBox( SDL_MESSAGEBOX_ERROR, "The game can't go on", reason, nullptr );
#endif
}

// The command line goes over the project, and Vulkan is for projects that leave it open.
MKT_NODISCARD static auto GetGraphicsApi( const project::Project& project, const StartupOptions& options ) -> renderer::rhi::GraphicsAPI {
#if defined( MIKOTO_PLATFORM_ANDROID )
    // The project names an API of computers, and the app brings the shaders of this one only.
    return renderer::rhi::GraphicsAPI::eOpenGLES;
#endif

    const auto api{ options.mApi ? options.mApi : project.GetGraphicsApi() };

    if ( !api ) {
        return renderer::rhi::GraphicsAPI::eVulkan;
    }

    if ( !renderer::rhi::IsGraphicsApiAvailable( *api ) ) {
        std::cerr << "MikotoRuntime: the project asks for " << renderer::rhi::GetGraphicsApiName( *api ) << ", which this system doesn't have. It runs with Vulkan.\n";
        return renderer::rhi::GraphicsAPI::eVulkan;
    }

    return *api;
}

static auto CheckDebugView( const project::Project& project, const StartupOptions& options ) -> void {
    if ( !options.mDebug.mView ) {
        return;
    }

    // Some of them show what is behind walls.
    if ( options.mNetwork.mRole != multiplayer::NetworkRole::eOffline ) {
        MKT_THROW_RUNTIME_ERROR( "--debug-view is for games without other players." );
    }

    if ( const auto api{ GetGraphicsApi( project, options ) }; api != renderer::rhi::GraphicsAPI::eVulkan && api != renderer::rhi::GraphicsAPI::eD3D12 ) {
        MKT_THROW_RUNTIME_ERROR( string::Format( "--debug-view needs Vulkan or DirectX 12, not {}.", renderer::rhi::GetGraphicsApiName( api ) ) );
    }
}

static auto SetWindowIcon( platform::IWindow& window, const fs::path& file ) -> void {
    if ( file.empty() ) {
        return;
    }

    try {
        const auto icon{ asset::ProcessImage2D( filesystem::Path{ file } ) };
        window.SetIcon( static_cast<const ubyte*>( icon->mBufferSpan->GetData() ), icon->mWidth, icon->mHeight );
    } catch ( const std::exception& error ) {
        std::cerr << "MikotoRuntime: the icon can't be shown: " << error.what() << '\n';
    }
}

MKT_NODISCARD static auto CreateGameWindow( platform::WindowsService& windows, const project::Project& project,
    const StartupOptions& options ) -> platform::IWindow* {
    auto* window{ windows.Create( platform::WindowProperties{
        .mTitle = eastl::string{ project.GetName() },
        .mWidth = options.mWidth,
        .mHeight = options.mHeight,
        .mBackend = GetGraphicsApi( project, options ),
        .mResizable = true,
        .mCustomTitleBar = false } ) };

    if ( !window ) {
        MKT_THROW_RUNTIME_ERROR( "Could not create the game window." );
    }

#if defined( MIKOTO_PLATFORM_ANDROID )
    // Without the bars of the system.
    window->SetScreenMode( platform::ScreenMode::eFullScreen );
#endif

    if ( options.mFullscreen ) {
        window->SetScreenMode( platform::ScreenMode::eFullScreen );
    }

    SetWindowIcon( *window, options.mIcon );
    return window;
}

// What is done now, for people or for a program.
MKT_NODISCARD static auto MakeListener( const bool isForProgram ) -> project::ExportListener {
    if ( isForProgram ) {
        return []( const project::ExportProgress& progress ) {
            std::cout << project::WriteExportProgress( progress ).c_str() << std::endl;
        };
    }

    return [last = project::ExportStep::eCount]( const project::ExportProgress& progress ) mutable {
        static constexpr eastl::array<cstr, project::kExportStepCount> kNames{ "Checking", "Scenes", "Textures", "Shaders", "Windows", "Linux", "Android" };

        if ( last != progress.mStep && last != project::ExportStep::eCount ) {
            std::cout << '\n';
        }

        last = progress.mStep;
        std::cout << '\r' << kNames[static_cast<usize>( progress.mStep )];

        if ( progress.mTotal > 0 ) {
            std::cout << ": " << progress.mDone << " of " << progress.mTotal << "    ";
        }

        std::cout << std::flush;
    };
}


auto main( int argc, char** argv ) -> int {
    using namespace mikoto;
    using namespace mikoto::core;

    // Keep borrowed project/window state alive through exceptional shutdown too.
    project::Project project{ "Game" };
    eastl::unique_ptr<platform::WindowsService> windows{};
    eastl::unique_ptr<runtime::RuntimeApp> app{};

    const auto cleanup{ [&] {
        if ( app ) {
            app->Shutdown();
            app.reset();
        }

        if ( windows ) {
            windows->Shutdown();
            windows.reset();
        }
    } };

    try {
        const auto executable{ ExecutablePath( argv[0] ) };

        // A project on the command line is not the packaged one.
        const bool hasProject{ std::any_of( argv + 1, argv + argc, []( const char* option ) { return eastl::string_view{ option } == "--project"; } ) };
        auto options{ ParseOptions( argc, argv, executable, hasProject ? StartupOptions{} : ReadManifest( executable ) ) };

        if ( options.mShowHelp ) {
            std::cout << "MikotoRuntime [--project FILE] [--api vulkan|d3d12|d3d11|opengl|opengles] [--width N] [--height N] [--fullscreen]\n"
                         "              [--resources DIRECTORY] [--package NEW_DIRECTORY] [--scene FILE]\n"
                         "              [--server | --host | --connect ADDRESS[:PORT]] [--port N]\n"
                         "              [--perf] [--debug-view NAME]\n"
                         "MikotoRuntime --project FILE --export [--system windows|linux|android]... [--to FOLDER]\n"
                         "              [--player SYSTEM=FOLDER]... [--port N] [--progress]\n"
                         "Without --api, the project's graphics API counts, or Vulkan if it names none.\n"
                         "d3d11 and opengl draw a simpler picture, opengles the same one as on a phone.\n"
                         "--perf shows what a frame costs. --debug-view shows what the renderer sees, with vulkan and d3d12:\n"
                         "wireframe, overdraw, normals, color, depth, motion, lods or lights. Not in games with other players.\n"
                         "--server runs the game for others without a window or a graphics card, --host also plays.\n"
                         "Without --project, loads game.yaml beside the executable. --package creates a distributable game folder,\n"
                         "whose game does what the network options beside it say.\n"
                         "--export makes the game as File > Export in the editor does, with what the project says there. A game for\n"
                         "another system needs the finished player from Mikoto's release for it: --player says where it is.\n"
                         "Games for Android are signed: with the key that the project names, whose password is in the variable\n"
                         "MIKOTO_ANDROID_KEY_PASSWORD, or with one that is only for trying them out.\n"
                         "--progress prints lines that a program can read.\n";
            return 0;
        }

        if ( options.mProject.empty() ) {
            MKT_THROW_RUNTIME_ERROR( "Pass --project FILE, or place a packaged game.yaml beside the executable." );
        }

        if ( !fs::is_directory( options.mResources / "Shaders" ) ) {
            MKT_THROW_RUNTIME_ERROR( "Engine Resources/Shaders directory is missing. Build the runtime staging target or use --resources." );
        }

        // Engine resources use Resources/ relative to the working directory, "engine:/" in game
        // files too. Other references in them are relative to the file.
        if ( options.mResources.filename() != "Resources" ) {
            MKT_THROW_RUNTIME_ERROR( "The resource directory must be named Resources." );
        }

        fs::current_path( fs::canonical( options.mResources ).parent_path() );

        project.Deserialize( filesystem::Path{ options.mProject } );

        if ( !options.mScene.empty() ) {
            const auto directory{ fs::absolute( options.mProject ).parent_path() };
            project.SetScenePath( filesystem::Path{ options.mScene.is_absolute() ? options.mScene : directory / options.mScene } );
        }

        const project::ExportPlayer player{ .mProgram = executable, .mResources = options.mResources };

        if ( !options.mPackageDirectory.empty() ) {
            runtime::PackageGame( project, player, options.mPackageDirectory, options.mNetwork, MakeListener( options.mTellsProgress ) );
            std::cout << "\nGame packaged at " << options.mPackageDirectory << '\n';
            return 0;
        }

        if ( options.mExports ) {
            options.mExport.mPlayer = player;
            options.mExport.mPort = options.mNetwork.mPort;
            runtime::ExportGame( project, options.mExport, MakeListener( options.mTellsProgress ) );
            std::cout << "\nThe game is ready.\n";
            return 0;
        }

        CheckDebugView( project, options );

        platform::IWindow *window{};

        if ( options.mNetwork.mRole != multiplayer::NetworkRole::eServer ) {
#if defined( MIKOTO_PLATFORM_ANDROID )
            runtime::SetOrientation( options.mOrientation );
#endif

            windows = eastl::make_unique<platform::WindowsService>( platform::WindowsServiceCreateInfo{} );
            windows->Initialize();
            window = CreateGameWindow( *windows, project, options );
        }

        app = eastl::make_unique<runtime::RuntimeApp>( window, project, options.mNetwork, options.mDebug );
        app->Init();
        app->Run();
        cleanup();

#if defined( MIKOTO_PLATFORM_ANDROID )
        // Otherwise the process stays, and the next start of the game finds the values of this one.
        std::_Exit( EXIT_SUCCESS );
#endif

        return 0;
    } catch ( const std::exception& error ) {
        // Who started an export hears what it prints.
        const bool isExport{ std::any_of( argv + 1, argv + argc, []( const char* option ) { return eastl::string_view{ option } == "--export"; } ) };
        ShowFailure( error.what(), !isExport );

        try {
            cleanup();
        } catch ( const std::exception& shutdownError ) {
            std::cerr << "Shutdown: " << shutdownError.what() << '\n';
        }

        return 1;
    }
}
