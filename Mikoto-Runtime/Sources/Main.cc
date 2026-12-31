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

#include <Application/RuntimeApp.hh>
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

    bool mShowHelp{};
};

MKT_NODISCARD static auto ExecutablePath( mikoto::core::cstr argument ) -> fs::path {
#if defined( MIKOTO_PLATFORM_WINDOWS )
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
        else if ( option == "--api" ) {
            const auto api{ renderer::rhi::InferAPI( value() ) };

            if ( api == renderer::rhi::GraphicsAPI::eInvalid ) {
                MKT_THROW_RUNTIME_ERROR( "Supported renderer APIs: vulkan, d3d12, d3d11, opengl." );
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

    return {
        .mProject = executable.parent_path() / fs::u8path( project.Scalar() ),
        .mNetwork = runtime::ReadNetworkStart( document["Network"] ),
    };
}

// In the console, or in a box where a game has none.
static auto ShowFailure( const char* reason ) -> void {
    std::cerr << "MikotoRuntime: " << reason << '\n';

#if defined( MIKOTO_PLATFORM_WINDOWS )
    if ( !GetConsoleWindow() ) {
        MessageBoxA( nullptr, reason, "The game can't go on", MB_OK | MB_ICONERROR );
    }
#endif
}

// The command line goes over the project, and Vulkan is for projects that leave it open.
MKT_NODISCARD static auto GetGraphicsApi( const project::Project& project, const StartupOptions& options ) -> renderer::rhi::GraphicsAPI {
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

    if ( options.mFullscreen ) {
        window->SetScreenMode( platform::ScreenMode::eFullScreen );
    }

    return window;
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
            std::cout << "MikotoRuntime [--project FILE] [--api vulkan|d3d12|d3d11|opengl] [--width N] [--height N] [--fullscreen]\n"
                         "              [--resources DIRECTORY] [--package NEW_DIRECTORY] [--scene FILE]\n"
                         "              [--server | --host | --connect ADDRESS[:PORT]] [--port N]\n"
                         "              [--perf] [--debug-view NAME]\n"
                         "Without --api, the project's graphics API counts, or Vulkan if it names none.\n"
                         "d3d11 and opengl draw a simpler picture.\n"
                         "--perf shows what a frame costs. --debug-view shows what the renderer sees, with vulkan and d3d12:\n"
                         "wireframe, overdraw, normals, color, depth, motion, lods or lights. Not in games with other players.\n"
                         "--server runs the game for others without a window or a graphics card, --host also plays.\n"
                         "Without --project, loads game.yaml beside the executable. --package creates a distributable game folder,\n"
                         "whose game does what the network options beside it say.\n";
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

        if ( !options.mPackageDirectory.empty() ) {
            runtime::PackageGame( project, executable, options.mResources, options.mPackageDirectory, options.mNetwork );
            std::cout << "Game packaged at " << options.mPackageDirectory << '\n';
            return 0;
        }

        CheckDebugView( project, options );

        platform::IWindow *window{};

        if ( options.mNetwork.mRole != multiplayer::NetworkRole::eServer ) {
            windows = eastl::make_unique<platform::WindowsService>( platform::WindowsServiceCreateInfo{} );
            windows->Initialize();
            window = CreateGameWindow( *windows, project, options );
        }

        app = eastl::make_unique<runtime::RuntimeApp>( window, project, options.mNetwork, options.mDebug );
        app->Init();
        app->Run();
        cleanup();
        return 0;
    } catch ( const std::exception& error ) {
        ShowFailure( error.what() );

        try {
            cleanup();
        } catch ( const std::exception& shutdownError ) {
            std::cerr << "Shutdown: " << shutdownError.what() << '\n';
        }

        return 1;
    }
}
