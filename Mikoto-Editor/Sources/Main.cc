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

#include <new>
#include <limits>
#include <exception>
#include <stdexcept>
#include <filesystem>
#include <system_error>

#include <EASTL/array.h>
#include <EASTL/utility.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/numeric_limits.h>

#include <Core/CVar.hh>
#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/String.hh>
#include <Core/Profiler.hh>
#include <Core/Exception.hh>
#include <Core/CLAParser.hh>
#include <Core/WorkStatus.hh>

#include <Logging/Logger.hh>

#include <Filesystem/FileSystem.hh>

#include <Platform/Window.hh>
#include <Platform/Utility.hh>
#include <Platform/WindowsService.hh>
#include <Platform/Windows/Windows.hh>

#include <Application/StartupPreferences.hh>
#include <Application/EditorRestart.hh>
#include <Application/EditorApp.hh>
#include <Application/Configuration.hh>
#include <Application/EditorPaths.hh>
#include <Application/SplashWindow.hh>

#include <Layers/EditorLayer.hh>
#include <Layers/TextDebugLayer.hh>
#include <Layers/EditorDebugLayer.hh>
#include <Layers/EditorRayTraceLayer.hh>
#include <Layers/EditorHelloCubeLayer.hh>
#include <Layers/EditorHelloTriangleLayer.hh>
#include <Layers/EditorPathTraceDebugModule.hh>
#include <Layers/EditorTextureCompressionLayer.hh>

#if MIKOTO_MODULE_NETWORKING
#include <Layers/NetworkDebugLayer.hh>
#endif

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Core/RenderSystem.hh>

#include <Text/LocalizationService.hh>

using namespace mikoto::core;
using namespace mikoto::editor;
using namespace mikoto::platform;
using namespace mikoto::filesystem;
using namespace mikoto::renderer;

mikoto::editor::EditorApp* gApplication{ nullptr };

mikoto::platform::IWindow* gWindow{ nullptr };
mikoto::platform::WindowsService* gWindowsService{ nullptr };

// Shown from the window service's start until the editor's first frame.
eastl::unique_ptr<mikoto::editor::SplashWindow> gSplash{};
eastl::string gStartupError{};

// From the preferences; empty when the configuration or a restart decides.
eastl::string gPreferredGraphicsApi{};

// From a restart for a project; empty when the editor was started by hand.
eastl::optional<mikoto::renderer::rhi::GraphicsAPI> gRestartGraphicsApi{};

constexpr eastl::string_view kConfigPath{ "app-config.toml" };
mikoto::editor::BaseConfiguration gConfiguration{};

// Seconds a call into Lua may take while the configuration does not say.
constexpr mikoto::core::f64 kLuaTimeLimit{ 2.0 };

template<typename DebugClass, typename... Args>
auto RegisterDebugLayer( const char *configName, Args &&...args ) -> void {
    if ( gConfiguration.Get<bool>( configName, false ) ) {
        gApplication->PushLayer<DebugClass>( eastl::forward<Args>( args )... );
    }
}

auto InitializeTestLayers() -> void {
    // You can enable these from the configuration file to test some features standalone. See app-config.toml for examples.
    RegisterDebugLayer<mikoto::editor::EditorRayTraceLayer>( "debug.ray_tracing_showcase", gWindow );
    RegisterDebugLayer<mikoto::editor::EditorPathTraceDebugModule>( "debug.path_tracing_showcase" );

    RegisterDebugLayer<mikoto::editor::TextDebugLayer>( "debug.text_rendering" );

    RegisterDebugLayer<mikoto::editor::EditorTextureCompressionLayer>( "debug.texture_compression_benchmark" );

    RegisterDebugLayer<mikoto::editor::EditorDebugLayer>( "debug.bindless_showcase", gWindow );
    RegisterDebugLayer<mikoto::editor::EditorHelloTriangleLayer>( "debug.simple_raster_triangle", gWindow );
    RegisterDebugLayer<mikoto::editor::EditorHelloCubeLayer>( "debug.simple_raster_cube", gWindow );

#if MIKOTO_MODULE_NETWORKING
    RegisterDebugLayer<mikoto::editor::NetworkDebugLayer>( "debug.simple_networking" );
#endif
}

auto InitCVariables() -> void {
    MKT_BEGIN_PROFILER();

    MKT_ASSERT( gWindow != nullptr, "Window must be initialized before CVar registration." );

    // Load Engine configuration variables into the CVar registry for runtime access.
    mikoto::core::CVarRegistry::Get()->Register<eastl::string>(
        "application.title",
        "Window title.",
        gConfiguration.Get<eastl::string>( "application.title", "Mikoto - Engine" ),
        mikoto::core::CVarFlags::eArchive );

    mikoto::core::CVarRegistry::Get()->Register<eastl::string>(
        "editor.home_logo",
        "The home screen's logo.",
        gConfiguration.Get<eastl::string>( "visual.home_logo", "" ),
        mikoto::core::CVarFlags::eReadOnly );

    // The home screen shows the splash art while there are no recent projects.
    mikoto::core::CVarRegistry::Get()->Register<eastl::string>(
        "editor.splash",
        "The home screen's welcome art.",
        gConfiguration.Get<eastl::string>( "visual.splash", "" ),
        mikoto::core::CVarFlags::eReadOnly );

    mikoto::core::CVarRegistry::Get()->Register<eastl::string>(
        "engine.version",
        "Engine version from the application configuration.",
        mikoto::string::Format(
            "{}.{}.{}",
            gConfiguration.Get<mikoto::core::i64>( "engine.version_major" ),
            gConfiguration.Get<mikoto::core::i64>( "engine.version_minor" ),
            gConfiguration.Get<mikoto::core::i64>( "engine.version_patch" ) ),
        mikoto::core::CVarFlags::eReadOnly );

    mikoto::core::CVarRegistry::Get()->Register<mikoto::core::i32>(
        "application.width",
        "Initial window width in pixels.",
        gWindow->GetWidth(),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly );

    mikoto::core::CVarRegistry::Get()->Register<mikoto::core::i32>(
        "application.height",
        "Initial window height in pixels.",
        gWindow->GetHeight(),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly );

    mikoto::core::CVarRegistry::Get()->Register<bool>(
        "application.resizable",
        "Whether the initial window is resizable.",
        gConfiguration.Get<bool>( "application.resizable", true ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly );

    mikoto::core::CVarRegistry::Get()->Register<eastl::string>(
        "renderer.api",
        "Renderer backend.",
        gConfiguration.Get<eastl::string>( "renderer.api", "vulkan" ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    mikoto::core::CVarRegistry::Get()->Register<eastl::string>(
        "renderer.d3d12_validation",
        "D3D12 validation: off, core ( API usage ) or gpu ( also GPU-based, slow ).",
        gConfiguration.Get<eastl::string>( "renderer.d3d12_validation", "" ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    mikoto::core::CVarRegistry::Get()->Register<eastl::string>(
        "renderer.vulkan_validation",
        "Vulkan validation: off, core ( API usage ) or gpu ( GPU-assisted and synchronization, slow ).",
        gConfiguration.Get<eastl::string>( "renderer.vulkan_validation", "" ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    mikoto::core::CVarRegistry::Get()->Register<eastl::string>(
        "renderer.crash_diagnostics",
        "What a GPU crash leaves behind: off, basic ( a report ) or full ( also NVIDIA's crash dump ).",
        gConfiguration.Get<eastl::string>( "renderer.crash_diagnostics", "full" ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    mikoto::core::CVarRegistry::Get()->Register<bool>(
        "renderer.general_layout",
        "Vulkan: keep every texture in one layout, so that barriers change none. For measuring.",
        gConfiguration.Get<bool>( "renderer.general_layout", false ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    mikoto::core::CVarRegistry::Get()->Register<eastl::string>(
        "renderer.present_method",
        "How the picture gets into the window: quad or copy. Empty keeps the API's default.",
        gConfiguration.Get<eastl::string>( "renderer.present_method", "" ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    mikoto::core::CVarRegistry::Get()->Register<mikoto::core::f32>(
        "scripting.lua_time_limit",
        "Seconds one call into a Lua script may take before it is stopped with an error; 0 for no limit.",
        static_cast<mikoto::core::f32>( gConfiguration.Get<mikoto::core::f64>( "scripting.lua_time_limit", kLuaTimeLimit ) ),
        mikoto::core::CVarFlags::eArchive );

    mikoto::core::CVarRegistry::Get()->Register<eastl::string>(
        "visual.assistant_logo",
        "Logo of a new chat in the Assistant panel ( [visual] assistant_logo ).",
        gConfiguration.Get<eastl::string>( "visual.assistant_logo", "" ),
        mikoto::core::CVarFlags::eReadOnly | mikoto::core::CVarFlags::eStartupOnly );

    mikoto::core::CVarRegistry::Get()->Register<eastl::string>(
        "visual.logo",
        "Editor window and title-bar icon ( [visual] logo ).",
        gConfiguration.Get<eastl::string>( "visual.logo", "" ),
        mikoto::core::CVarFlags::eReadOnly | mikoto::core::CVarFlags::eStartupOnly );

    mikoto::core::CVarRegistry::Get()->Register<eastl::string>(
        "language_iso",
        "Engine language specification.",
        gConfiguration.Get<eastl::string>( "engine.language", "en-us" ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    mikoto::core::CVarRegistry::Get()->Register<bool>(
        "profiling.memory_capture",
        "Enable automatic scoped memory captures; manual panel captures remain independent.",
        gConfiguration.Get<bool>( "profiling.memory_capture", false ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    // Device configurations
    mikoto::core::CVarRegistry::Get()->Register<eastl::string>(
        "device_type",
        "Type of adapter.",
        gConfiguration.Get<eastl::string>( "renderer.device_type", "Invalid" ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    // Existing configurations used one broad RT request. Preserve its pipeline
    // preference while allowing inline ray queries to be requested independently.
    mikoto::core::CVarRegistry::Get()->Register<bool>(
        "device_feature_raytracing_pipelines",
        "Request ray-tracing pipelines and shader binding tables.",
        gConfiguration.Get<bool>( "renderer.device_feature_raytracing_pipelines",
            gConfiguration.Get<bool>( "renderer.device_feature_hardware_raytracing", false ) ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    mikoto::core::CVarRegistry::Get()->Register<bool>(
        "device_feature_ray_queries",
        "Request inline ray queries from graphics and compute shaders.",
        gConfiguration.Get<bool>( "renderer.device_feature_ray_queries", false ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    mikoto::core::CVarRegistry::Get()->Register<bool>(
        "device_feature_shader_execution_reordering",
        "Request shader execution reordering for ray-tracing pipelines.",
        gConfiguration.Get<bool>( "renderer.device_feature_shader_execution_reordering", false ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    mikoto::core::CVarRegistry::Get()->Register<bool>(
        "device_feature_opacity_micromaps",
        "Request opacity micromaps for alpha-tested geometry in ray tracing; skipped where unsupported.",
        gConfiguration.Get<bool>( "renderer.device_feature_opacity_micromaps", true ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    mikoto::core::CVarRegistry::Get()->Register<bool>(
        "device_feature_cluster_structures",
        "Request ray-tracing structures made of clusters; skipped where unsupported.",
        gConfiguration.Get<bool>( "renderer.device_feature_cluster_structures", true ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    mikoto::core::CVarRegistry::Get()->Register<bool>(
        "device_feature_partitioned_top_levels",
        "Request ray-tracing scenes built in partitions; skipped where unsupported.",
        gConfiguration.Get<bool>( "renderer.device_feature_partitioned_top_levels", true ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    mikoto::core::CVarRegistry::Get()->Register<bool>(
        "device_feature_ray_tracing_tubes",
        "Request tubes as geometry for rays; skipped where unsupported.",
        gConfiguration.Get<bool>( "renderer.device_feature_ray_tracing_tubes", true ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    mikoto::core::CVarRegistry::Get()->Register<bool>(
        "device_feature_mesh_shaders",
        "Request the optional hardware mesh-shader path.",
        gConfiguration.Get<bool>( "renderer.device_feature_mesh_shaders", true ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    mikoto::core::CVarRegistry::Get()->Register<bool>(
        "device_feature_task_shaders",
        "Request task/amplification shaders for shadow meshlet pre-culling.",
        gConfiguration.Get<bool>( "renderer.device_feature_task_shaders", true ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    mikoto::core::CVarRegistry::Get()->Register<bool>(
        "device_feature_mesh_shader_queries",
        "Request task and mesh invocation counters for the GPU statistics ( Vulkan meshShaderQueries ).",
        gConfiguration.Get<bool>( "renderer.device_feature_mesh_shader_queries", true ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    // Older configurations enabled indirect count automatically when supported.
    // Keep that default while allowing an explicit false to request ordinary indirect draws.
    mikoto::core::CVarRegistry::Get()->Register<bool>(
        "device_feature_draw_indirect_count",
        "Request indirect draws whose draw count is read from a GPU buffer.",
        gConfiguration.Get<bool>( "renderer.device_feature_draw_indirect_count", true ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    mikoto::core::CVarRegistry::Get()->Register<bool>(
        "device_feature_texture_compression",
        "Request support for texture compression.",
        gConfiguration.Get<bool>( "renderer.device_feature_texture_compression", false ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    mikoto::core::CVarRegistry::Get()->Register<bool>(
        "device_feature_hardware_wireframe",
        "Request support hardware wireframe.",
        gConfiguration.Get<bool>( "renderer.device_feature_hardware_wireframe", false ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    mikoto::core::CVarRegistry::Get()->Register<bool>(
        "device_feature_presentation_support",
        "Request support for window presentation.",
        gConfiguration.Get<bool>( "renderer.device_feature_presentation_support", false ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    mikoto::core::CVarRegistry::Get()->Register<bool>(
        "device_feature_video_encoding",
        "Request support for video encoding.",
        gConfiguration.Get<bool>( "renderer.device_feature_video_encoding", true ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );

    mikoto::core::CVarRegistry::Get()->Register<bool>(
        "device_feature_video_decoding",
        "Request support for video decoding.",
        gConfiguration.Get<bool>( "renderer.device_feature_video_decoding", false ),
        mikoto::core::CVarFlags::eArchive | mikoto::core::CVarFlags::eStartupOnly | mikoto::core::CVarFlags::eRestartRequired );
}

auto InitWindow() -> bool {
    MKT_BEGIN_PROFILER();

    if ( !gConfiguration.IsLoaded() ) {
        MKT_CORE_LOGGER_ERROR( "Configuration at '{}' not loaded.", kConfigPath );
        return false;
    }
    
    // Initialize the Window service first
    gWindowsService = new ( std::nothrow ) mikoto::platform::WindowsService{ mikoto::platform::WindowsServiceCreateInfo{} };
    gWindowsService->Initialize();

    if ( !gWindowsService->IsInitialized() ) {
        return false;
    }

    // The splash needs the window service ( SDL's video ) and nothing else; it is optional.
    gSplash = mikoto::editor::SplashWindow::Create( mikoto::editor::SplashDescription{
        .mPanel = mikoto::filesystem::Path{ gConfiguration.Get<eastl::string>( "visual.splash_panel", "" ) },
        .mPictures = mikoto::filesystem::Path{ gConfiguration.Get<eastl::string>( "visual.splash_pictures", "" ) },
        .mBanner = mikoto::filesystem::Path{ gConfiguration.Get<eastl::string>( "visual.splash_banner", "" ) },
        .mFont = mikoto::filesystem::Path{ gConfiguration.Get<eastl::string>( "visual.splash_font", "" ) },
        .mVersion = mikoto::string::Format( "Version {}.{}.{}",
            gConfiguration.Get<mikoto::core::i64>( "engine.version_major" ),
            gConfiguration.Get<mikoto::core::i64>( "engine.version_minor" ),
            gConfiguration.Get<mikoto::core::i64>( "engine.version_patch" ) ),
    } );

    if ( gSplash ) {
        mikoto::core::WorkStatus::SetListener( [] { gSplash->Update(); } );
        gSplash->SetProgress( 0.0f );
    }

    // Load main window properties.
    const mikoto::core::i64 configuredWidth{ gConfiguration.Get<mikoto::core::i64>( "application.width" ) };
    const mikoto::core::i64 configuredHeight{ gConfiguration.Get<mikoto::core::i64>( "application.height" ) };
    const mikoto::core::i32 defaultWidth{ configuredWidth > 0 && configuredWidth <= eastl::numeric_limits<mikoto::core::i32>::max() ? mikoto::core::as<mikoto::core::i32>( configuredWidth ) : 1280 };
    const mikoto::core::i32 defaultHeight{ configuredHeight > 0 && configuredHeight <= eastl::numeric_limits<mikoto::core::i32>::max() ? mikoto::core::as<mikoto::core::i32>( configuredHeight ) : 720 };
    
    gRestartGraphicsApi = mikoto::editor::GetStartupGraphicsApi();
    gPreferredGraphicsApi = gRestartGraphicsApi ? eastl::string{} : mikoto::editor::ReadGraphicsApiPreference();
    const auto graphicsApi{ gPreferredGraphicsApi.empty() ? gConfiguration.Get<eastl::string>( "renderer.api" ) : gPreferredGraphicsApi };

    // Create the main window
    const mikoto::platform::WindowProperties properties{
        .mTitle = gConfiguration.Get<eastl::string>( "application.title", "Mikoto - Engine" ),
        .mWidth = gConfiguration.Get<mikoto::core::i32>( "application.width", defaultWidth ),
        .mHeight = gConfiguration.Get<mikoto::core::i32>( "application.height", defaultHeight ),
        .mBackend = gRestartGraphicsApi ? *gRestartGraphicsApi : mikoto::renderer::rhi::InferAPI( graphicsApi ),
        .mResizable = gConfiguration.Get<bool>( "application.resizable" ),
        .mCustomTitleBar = true,
        .mStartHidden = gSplash != nullptr,
    };
    gWindow = gWindowsService->Create( properties );

    return true;
}

auto InitializeApplication() -> void {
    MKT_FILE_LOGGER_INFO( "Startup working directory: {}", mikoto::filesystem::GetProcessPath().GetC_Str() );

    const mikoto::core::i64 compressionWorkers{ gConfiguration.Get<mikoto::core::i64>( "assets.texture_compression_workers", 0 ) };

    if ( compressionWorkers < 0 || compressionWorkers > eastl::numeric_limits<mikoto::core::u32>::max() ) {
        MKT_THROW_INVALID_ARGUMENT( "assets.texture_compression_workers must be a nonnegative 32-bit integer." );
    }

    gApplication = new ( std::nothrow ) mikoto::editor::EditorApp{ 
        gWindow, 
        mikoto::core::as<mikoto::core::u32>( compressionWorkers ) 
    };

    if ( gSplash ) {
        gApplication->SetStartupProgress( []( mikoto::core::f32 fraction ) {
            gSplash->SetProgress( fraction );
        } );
    }

    gApplication->Init();
}

auto InitializeMainLayers() -> void {
    const mikoto::core::WorkScope work{ "Loading", "the editor" };

    if ( gSplash ) {
        gSplash->SetProgress( mikoto::editor::kStartupEditorProgress );
    }

    // Editor layer always gets pushed
    gApplication->PushLayer<mikoto::editor::EditorLayer>( gWindow, gApplication->GetFrame() );
}

// The device is gone, and with it the editor's own windows: the operating system says what happened.
auto ShowGpuCrash() -> void {
    MKT_BEGIN_PROFILER();
    auto* render{ mikoto::renderer::RenderSystem::GetPtr() };
    auto* device{ render ? render->GetGpuDevice() : nullptr };

    if ( !device ) {
        return;
    }

    const auto summary{ device->GetCrashDiagnostics().GetSummary() };

    if ( !summary ) {
        return;
    }

    auto text{ mikoto::string::Format( "{}\n\n{}\n", MKT_LOC( "gpu_crash_message" ), summary->mFault ) };

    if ( !summary->mPass.empty() ) {
        text += mikoto::string::Format( "{}: {}\n", MKT_LOC( "gpu_crash_pass" ), summary->mPass );
    }

    if ( !summary->mShader.empty() ) {
        text += mikoto::string::Format( "{}: {}\n", MKT_LOC( "gpu_crash_shader" ), summary->mShader );
    }

    text += mikoto::string::Format( "\n{}: {}", MKT_LOC( "gpu_crash_report" ), summary->mReport.GetPath() );
    const eastl::array buttons{ eastl::string{ MKT_LOC( "gpu_crash_open_folder" ).c_str() }, eastl::string{ MKT_LOC( "gpu_crash_close" ).c_str() } };

    if ( mikoto::platform::ShowMessageBox( MKT_LOC( "gpu_crash_title" ).c_str(), text, buttons ) == 0 ) {
        mikoto::filesystem::OpenInExplorer( device->GetCrashDiagnostics().GetReportDirectory() );
    }
}

auto InitEditor() -> bool {
    MKT_BEGIN_PROFILER();

    if ( !gWindow ) {
        return false;
    }

    try {
        InitializeApplication();
        InitializeTestLayers();

        InitializeMainLayers();

    } catch ( const std::exception& e ) {
        MKT_CORE_LOGGER_ERROR( "Startup App Exception - e.what(): {}", e.what() );

        // With _HAS_EXCEPTIONS=0, MSVC's system_error::what() is only
        // "system error". I preserve the actionable OS/library error separately.
        if ( const auto* error{ dynamic_cast<const std::system_error*>( &e ) } ) {
            MKT_FILE_LOGGER_ERROR( "System error: category={}, code={}, message={}", error->code().category().name(), error->code().value(), error->code().message() );
        }

        MKT_FILE_LOGGER_ERROR( "StackTrace\n{}", mikoto::logging::stacktrace::ToString() );
        MKT_FILE_LOGGER_ERROR( "Exception message\n{}", e.what() );

        gStartupError = e.what();
        ShowGpuCrash();
        return false;
    }

    return true;
}

auto Cleanup() -> void {
    MKT_BEGIN_PROFILER();

    // Before the window service, which owns SDL's video.
    mikoto::core::WorkStatus::SetListener( {} );
    gSplash.reset();

    // Cleanup app
    if ( gApplication ) {
        gApplication->Shutdown();
        delete gApplication;
    }

    // Cleanup window service
    if ( gWindowsService ) {
        gWindowsService->Shutdown();
        delete gWindowsService;
    }
}

auto Run() -> void {
    MKT_BEGIN_PROFILER();

    if ( !gApplication || !gWindow ) {
        return;
    }

    try {
        gApplication->Run();
    } catch ( const std::exception& e ) {
        MKT_CORE_LOGGER_ERROR( "Run App Exception: e.what(): {}", e.what() );
        MKT_FILE_LOGGER_ERROR( "Run App Exception: {}", e.what() );
        ShowGpuCrash();
    }
}

auto RunEditor( const int argc, char** argv ) -> int {
    MKT_BEGIN_PROFILER();

    mikoto::core::CLAParser parser{ "MikotoEditor" };

    if ( !parser.Parse( argc, argv ) ) {
        MKT_COLOR_PRINT_FORMATTED( MKT_FMT_COLOR_AQUA, "{}", parser.GetMessageOutput() );
        return parser.IsHelpRequested() ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    for ( const eastl::string& assignment: parser.GetUserOptions() ) {
        if ( !mikoto::core::CVarRegistry::Get()->SetFromAssignment( assignment ) ) {
            MKT_CORE_LOGGER_ERROR( "Invalid CVar override '{}'. Expected --set name=value.", assignment );
            return EXIT_FAILURE;
        }
    }

    try {
        gConfiguration.Load( mikoto::filesystem::Path{ kConfigPath } );
    } catch ( const std::exception& error ) {
        MKT_CORE_LOGGER_ERROR( "{}", error.what() );
        return EXIT_FAILURE;
    }

    mikoto::editor::SetEditorPaths( gConfiguration );

    if ( !InitWindow() ) {
        return EXIT_FAILURE;
    }

    InitCVariables();

    if ( !InitEditor() ) {
        // The preference has nothing to do with a restart for a project, which must not happen by itself again.
        if ( gRestartGraphicsApi ) {
            mikoto::editor::ForgetProjectApiRestart();
            gStartupError += "\nThe next start uses the graphics API of the preferences again.";
        }
        // Otherwise the preference could only be changed back by hand.
        else if ( !gPreferredGraphicsApi.empty() ) {
            mikoto::editor::ForgetGraphicsApiPreference();
            gStartupError += "\nThe graphics API picked in the preferences was set back to the standard one.";
        }

        // The splash keeps the reason on screen until the user closes it.
        mikoto::core::WorkStatus::SetListener( {} );

        if ( gSplash ) {
            gSplash->ShowFailure( gStartupError.empty() ? eastl::string{ "See the log for details." } : gStartupError );
            gSplash.reset();
        }

        Cleanup();
        return EXIT_FAILURE;
    }

    // The editor is ready: its window takes over from the splash.
    if ( gSplash ) {
        gSplash->SetProgress( 1.0f );
        gWindow->Show();
        mikoto::core::WorkStatus::SetListener( {} );
        gSplash.reset();
    }

    Run();
    Cleanup();
    mikoto::editor::RunRequestedRestart();

    return EXIT_SUCCESS;
}

#if defined( _WIN32 ) && MIKOTO_EDITOR_USE_WINMAIN
// Disabled by default; enable the matching CMake option to restore GUI startup.
auto WINAPI WinMain( HINSTANCE, HINSTANCE, LPSTR, int ) -> int {
    MKT_BEGIN_PROFILER();
    return RunEditor( __argc, __argv );
}
#else
auto main( const int argc, char** argv ) -> int {
    MKT_BEGIN_PROFILER();
    return RunEditor( argc, argv );
}
#endif
