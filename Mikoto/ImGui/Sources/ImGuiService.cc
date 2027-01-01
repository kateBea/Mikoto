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

#include <fstream>

#include <imgui.h>
#include <imgui_internal.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <implot.h>

#include <SDL3/SDL.h>

#include <imgui_impl_sdl3.h>

// ImGuizmo needs ImGui's types before its own header.
#include <ImGuizmo.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Platform.hh>
#include <Core/Profiler.hh>
#include <Core/Exception.hh>

#include <Logging/Assert.hh>
#include <Logging/Logger.hh>

#include <Memory/HeapAllocator.hh>

#include <Filesystem/Path.hh>
#include <Filesystem/FileService.hh>

#include <Renderer/Core/RenderSystem.hh>

#include <Text/LocalizationService.hh>

#include <ImGui/Utility.hh>
#include <ImGui/ImGuiService.hh>
#include <ImGui/Theme.hh>
#include <ImGui/IconsFontAwesome6.h>
#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>

namespace mikoto::imgui {

    using namespace mikoto::core;
    using namespace mikoto::platform;
    using namespace mikoto::filesystem;
    using namespace mikoto::renderer;
    using namespace mikoto::renderer::rhi;

    // Inside the font folder.
    // Inter comes with the engine in all weights. Its variable file, the one people install, has only one here.
    static constexpr eastl::string_view kInterFamily{ "Inter" };
    static constexpr const char *kInterStrongFont{ "Resources/Fonts/Inter/static/Inter-SemiBold.ttf" };

    static constexpr const char *kInterfaceFont{ "Fira_Sans/FiraSans-Light.ttf" };
    static constexpr const char *kJapaneseFont{ "Noto_Sans_JP/static/NotoSansJP-Light.ttf" };

    // The engine's own.
    static constexpr const char *kConsoleFont{ "Resources/Fonts/JetBrains_Mono/static/JetBrainsMono-Regular.ttf" };
    static constexpr const char *kCodeFont{ "Resources/Fonts/JetBrains_Mono/static/JetBrainsMono-Light.ttf" };

    static auto Allocate( const size_t size, void * ) -> void * {
        const memory::AllocationScope memoryOwner{ "Editor/ImGui" };
        return ::operator new[]( size );
    }

    static auto Free( void *block, void * ) -> void {
        ::operator delete[]( block );
    }

    ImGuiService::ImGuiService( const ImGuiServiceDescription &options )
        : mWindow{ options.mWindow },
          mFontDirectory{ options.mFontDirectory },
          mLayoutFile{ options.mLayoutFile } {
    }

    auto ImGuiService::Initialize() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        MKT_CORE_LOGGER_INFO( "Initializing ImGuiService..." );

        IMGUI_CHECKVERSION();

        // The engine's heap, so that what ImGui holds is listed with everything else.
        ImGui::SetAllocatorFunctions( Allocate, Free );
        ImGui::CreateContext();
        ImPlot::CreateContext();

        ImGuiIO &io{ ImGui::GetIO() };

        // Before the fonts: it reads them.
        try {
            mRenderer = eastl::make_unique<ImGuiRenderer>( ImGuiRendererCreateInfo{ .mDevice = RenderSystem::Get()->GetGpuDevice() } );
            InitializePlatform();
        } catch ( ... ) {
            mRenderer.reset();
            ImPlot::DestroyContext();
            ImGui::DestroyContext();
            throw;
        }

        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;// Enable Keyboard Controls
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad; // Enable Gamepad Controls
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;    // Enable Docking
        io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;  // Enable Multi-Viewport / Platform Windows

        // Content clicks belong to controls and canvases; move windows from their title bars or dock tabs.
        io.ConfigWindowsMoveFromTitleBarOnly = true;

        // When viewports are enabled, we tweak WindowRounding/WindowBg
        // so platform windows can look identical to regular ones.
        ImGuiStyle &style{ ImGui::GetStyle() };

        if ( io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable ) {
            style.Colors[ImGuiCol_WindowBg].w = 1.0f;
        }

        MakeDefaultTheme().ApplyTo( style );

        // Keep dock tabs and close buttons, without the window-menu arrow.
        style.WindowMenuButtonPosition = ImGuiDir_None;

        const auto path{ GetFontPath( kInterfaceFont ) };

        if ( auto* font{ AddInterfaceFont( path, 0 ) } ) {
            mImGuiFonts.try_emplace( filesystem::Path{ path.GetAbsolute() }, font );
        } else {
            io.Fonts->AddFontDefault();
        }

        ApplyStrongFont( path );

        // Start with the console's own face before saved preferences are applied.
        mConsoleFont = AddInterfaceFont( filesystem::Path{ kConsoleFont }, 0 );

        // Code editors keep one face regardless of the interface and console preferences.
        mCodeFont = AddInterfaceFont( filesystem::Path{ kCodeFont }, 0 );

        mIsInitialized = true;
    }

    // A font's weight is the end of its file's name ( "Lexend-Regular.ttf" ), and its other weights are beside it.
    static auto FindStrongFont( const filesystem::Path& path ) -> filesystem::Path {
        static constexpr eastl::array kStrongWeights{ "SemiBold", "Bold" };

        const eastl::string stem{ path.GetStem() };

        if ( eastl::string_view{ stem }.starts_with( kInterFamily ) ) {
            return filesystem::Path{ kInterStrongFont };
        }

        const auto dash{ stem.rfind( '-' ) };

        if ( dash == eastl::string::npos ) {
            return {};
        }

        for ( const auto* weight: kStrongWeights ) {
            const auto name{ stem.substr( 0, dash + 1 ) + weight + ".ttf" };
            const filesystem::Path file{ path.GetPathTyped<std::filesystem::path>().parent_path() / name.c_str() };

            if ( file.IsFile() ) {
                return file;
            }
        }

        return {};
    }

    auto ImGuiService::ApplyStrongFont( const filesystem::Path& path ) -> void {
        const auto file{ FindStrongFont( path ) };

        if ( auto* previous{ eastl::exchange( mStrongFont, file.IsEmpty() ? nullptr : AddInterfaceFont( file, 0 ) ) } ) {
            ImGui::GetIO().Fonts->RemoveFont( previous );
        }
    }

    auto ImGuiService::GetStrongFont() const -> ImFont* {
        return mStrongFont;
    }

    auto ImGuiService::GetFontPath( const core::cstr file ) const -> filesystem::Path {
        return filesystem::Path{ mFontDirectory.GetPathTyped<std::filesystem::path>() / file };
    }

    auto ImGuiService::AddInterfaceFont( const filesystem::Path& path, core::u32 faceIndex ) -> ImFont* {
        if ( !path.IsFile() ) {
            return nullptr;
        }

        auto* atlas{ ImGui::GetIO().Fonts };

        // Keep the editor's icon glyphs when a system font includes its own private-use characters.
        // https://github.com/ocornut/imgui/blob/v1.92.9b/docs/FONTS.md
        static constexpr ImWchar iconCodePoints[]{ ICON_MIN_MD, ICON_MAX_16_MD, 0 };
        ImFontConfig config{};
        config.FontNo = faceIndex;
        config.GlyphExcludeRanges = iconCodePoints;

        auto* font{ atlas->AddFontFromFileTTF( path.GetC_Str(), kFontBaseSize, &config, atlas->GetGlyphRangesDefault() ) };
        if ( !font ) {
            return nullptr;
        }

        // Preserve the existing Japanese fallback for every interface face.
        const auto notoSansPath{ GetFontPath( kJapaneseFont ) };

        ImFontConfig jpConfig{};
        jpConfig.MergeMode = true;
        jpConfig.DstFont = font;
        jpConfig.OversampleH = 2;
        jpConfig.OversampleV = 2;
        jpConfig.PixelSnapH = false;
        jpConfig.GlyphExcludeRanges = iconCodePoints;
        if ( notoSansPath.IsFile() ) {
            atlas->AddFontFromFileTTF( notoSansPath.GetC_Str(), kFontBaseSize, &jpConfig, atlas->GetGlyphRangesJapanese() );
        }

        // Font Awesome and Material use E000-EFFF for different icons, and the font added first wins. That block is
        // Material's; Font Awesome keeps its classic one. ImGui looks glyphs up when they are needed and goes by what a
        // font leaves out, no longer by the ranges it is given.
        // Previews: https://react-icons.github.io/react-icons/icons?name=md
        static constexpr eastl::array<ImWchar, 3> kMaterialOnly{ ICON_MIN_MD, 0xEFFF, 0 };

        AddIconFont( GetFontPath( "Icons/" FONT_ICON_FILE_NAME_FAS ), font, kMaterialOnly );
        AddIconFont( GetFontPath( "Icons/" FONT_ICON_FILE_NAME_MD ), font );
        AddIconFont( GetFontPath( "Icons/" FONT_ICON_FILE_NAME_MDI ), font );

        return font;
    }

    auto ImGuiService::AddFont( const filesystem::Path& path ) -> void {
        MKT_BEGIN_PROFILER();

        if ( auto* font{ ImGui::GetIO().Fonts->AddFontFromFileTTF( path.GetC_Str(), kFontBaseSize ) } ) {
            mImGuiFonts.try_emplace( filesystem::Path{ path.GetAbsolute() }, font );
        }
    }

    auto ImGuiService::AddIconFont( const filesystem::Path& path, ImFont* target, const eastl::span<const ImWchar> excluded ) -> void {
        MKT_BEGIN_PROFILER();
        ImFontConfig config{};
        config.MergeMode = true;
        config.DstFont = target;
        config.GlyphExcludeRanges = excluded.empty() ? nullptr : excluded.data();
        config.GlyphMinAdvanceX = 4.0f;
        config.PixelSnapH = true;
        config.GlyphOffset.y = 4.0f;
        config.GlyphOffset.x = 0.0f;
        config.OversampleH = config.OversampleV = 3.0f;
        config.SizePixels = 12.0f;

        constexpr core::f32 iconFontSize{ kFontBaseSize * 1.01f };
        if ( path.IsFile() ) {
            ImGui::GetIO().Fonts->AddFontFromFileTTF( path.GetC_Str(), iconFontSize, &config );
        }
    }

    auto ImGuiService::AddDrawTask( ImDrawList &list, DrawTask task ) -> void {
        mRenderer->AddDrawTask( list, eastl::move( task ) );
    }

    auto ImGuiService::GetTextureID( const renderer::rhi::TextureHandle &texture, const ImageOptions &options ) -> ImTextureID {
        return mRenderer->GetTextureID( texture, options );
    }

    auto ImGuiService::GetGpuMilliseconds() const -> core::f64 {
        return mRenderer->GetGpuMilliseconds();
    }

    auto ImGuiService::SetConsoleFontScale( core::f32 scale ) -> void {
        mConsoleFontScale = scale >= 0.8f && scale <= 1.2f ? scale : 0.95f;
    }

    auto ImGuiService::PushConsoleFont() -> ImGuiScopedTextFont {
        return ImGuiScopedTextFont{ mConsoleFont, kFontBaseSize * mConsoleFontScale };
    }

    auto ImGuiService::PushCodeFont( core::f32 scale ) -> ImGuiScopedTextFont {
        return ImGuiScopedTextFont{ mCodeFont, kFontBaseSize * scale };
    }

    auto ImGuiService::PushFont( eastl::string_view str ) -> ImGuiScopedTextFont {
        MKT_BEGIN_PROFILER_NAMED();

        const filesystem::Path path{ filesystem::Path{ str }.GetAbsolute() };

        if ( const auto found{ mImGuiFonts.find( path ) }; found != mImGuiFonts.end() ) {
            // Inspector previews reuse their font every frame. Avoid filesystem
            // refreshes once the ImGui font has already been registered.
            return ImGuiScopedTextFont{ found->second };
        }

        const auto fontFile{ filesystem::FileService::Get()->LoadFile( path ) };

        if ( fontFile.IsEmpty() ) {
            MKT_CORE_LOGGER_WARN( "ImGuiService::PushFont - Failed to load font at {}", str );
            return ImGuiScopedTextFont{ ImGuiScopedTextFont::Invalid };
        }

        AddFont( fontFile->GetPath() );
        const auto found{ mImGuiFonts.find( path ) };
        return ImGuiScopedTextFont{ found == mImGuiFonts.end() ? nullptr : found->second };
    }


    auto ImGuiService::InitializePlatform() -> void {
        MKT_BEGIN_PROFILER();

        // ImGui keeps the pointer; without a file it saves nothing.
        ImGui::GetIO().IniFilename = mLayoutFile.IsEmpty() ? nullptr : mLayoutFile.GetC_Str();

        const auto native{ mWindow ? mWindow->GetNativeWindow() : eastl::any{} };
        auto *const *window{ eastl::any_cast<SDL_Window *>( &native ) };

        if ( !window || !*window ) {
            MKT_THROW_RUNTIME_ERROR( "The interface requires an SDL window." );
        }

        bool isInitialized{};

        // The API decides how SDL opens the windows of panels dragged out of the main one.
        switch ( RenderSystem::Get()->GetActiveGraphicsApi() ) {
            case GraphicsAPI::eVulkan:
                isInitialized = ImGui_ImplSDL3_InitForVulkan( *window );
                break;
            case GraphicsAPI::eOpenGL:
            case GraphicsAPI::eOpenGLES:
                isInitialized = mWindow->GetOpenGLContext() && mWindow->GetOpenGLContext()->MakeCurrent() &&
                                ImGui_ImplSDL3_InitForOpenGL( *window, SDL_GL_GetCurrentContext() );
                break;
            default:
                isInitialized = ImGui_ImplSDL3_InitForD3D( *window );
                break;
        }

        if ( !isInitialized ) {
            MKT_THROW_RUNTIME_ERROR( "ImGui could not be set up with the SDL window." );
        }
    }

    auto ImGuiService::Shutdown() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( !mIsInitialized ) {
            return;
        }

        MKT_CORE_LOGGER_INFO( "Shutting down ImGuiService..." );

        // It closes the other windows, which SDL's side still has to see.
        mRenderer.reset();
        ImGui_ImplSDL3_Shutdown();

        mPendingInterfaceFont.reset();
        mSelectedInterfaceFont = nullptr;
        mImGuiFonts.clear();
        mConsoleFont = nullptr;
        mCodeFont = nullptr;
        mPendingConsoleFont.reset();

        ImPlot::DestroyContext();
        ImGui::DestroyContext();

        // The atlas read from it until here.
        mLanguageFont.clear();
        mFontLanguage = {};
        mIsInitialized = false;
    }

    auto ImGuiService::EndFrame() const -> void {
        MKT_BEGIN_PROFILER_NAMED();
        ImGui::Render();
        mRenderer->Render();
    }

    auto ImGuiService::QueueLayoutRestore( eastl::string settings ) -> void {
        mPendingLayout = eastl::move( settings );
    }

    auto ImGuiService::QueueInterfaceFont( const filesystem::Path& path, core::u32 faceIndex ) -> void {
        mPendingInterfaceFont = InterfaceFontRequest{
            .mPath = path,
            .mFaceIndex = faceIndex
        };
    }

    auto ImGuiService::QueueConsoleFont( const filesystem::Path &path, core::u32 faceIndex ) -> void {
        mPendingConsoleFont = InterfaceFontRequest{ .mPath = path, .mFaceIndex = faceIndex };
    }

    auto ImGuiService::ApplyConsoleFont() -> void {
        if ( !mPendingConsoleFont ) {
            return;
        }
        const auto request{ *mPendingConsoleFont };
        mPendingConsoleFont.reset();
        auto *font{ AddInterfaceFont( request.mPath, request.mFaceIndex ) };
        if ( !font ) {
            MKT_CORE_LOGGER_WARN( "Could not load console font '{}'; keeping the current face.", request.mPath.GetC_Str() );
            return;
        }
        if ( mConsoleFont ) {
            ImGui::GetIO().Fonts->RemoveFont( mConsoleFont );
        }
        mConsoleFont = font;
    }

    auto ImGuiService::ApplyInterfaceFont() -> void {
        if ( !mPendingInterfaceFont ) {
            return;
        }

        const auto& request{ *mPendingInterfaceFont };
        auto* font{ request.mPath.IsEmpty() ? nullptr : AddInterfaceFont( request.mPath, request.mFaceIndex ) };
        auto& io{ ImGui::GetIO() };

        // Retire the previous selection so browsing system fonts cannot accumulate faces.
        if ( mSelectedInterfaceFont ) {
            io.Fonts->RemoveFont( mSelectedInterfaceFont );
        }

        io.FontDefault = font;
        mSelectedInterfaceFont = font;
        ApplyStrongFont( request.mPath.IsEmpty() ? GetFontPath( kInterfaceFont ) : request.mPath );
        mPendingInterfaceFont.reset();
    }

    auto ImGuiService::AddLanguageFont() -> void {
        // A language that needs no font keeps the one of the language before: characters stay drawn.
        if ( const auto language{ text::GetCurrentLanguageCode() }; language != mFontLanguage ) {
            mFontLanguage = language;

            if ( const auto path{ text::FindSystemFont() }; mLanguageFont.empty() && !path.IsEmpty() ) {
                std::ifstream file{ path.GetC_Str(), std::ios::binary | std::ios::ate };

                if ( const auto size{ static_cast<std::streamoff>( file.tellg() ) }; size > 0 ) {
                    mLanguageFont.resize( static_cast<core::usize>( size ) );
                    file.seekg( 0 );
                    file.read( mLanguageFont.data(), size );
                }
            }
        }

        if ( mLanguageFont.empty() ) {
            return;
        }

        auto *atlas{ ImGui::GetIO().Fonts };

        for ( auto *font: atlas->Fonts ) {
            const bool hasFont{ eastl::any_of( font->Sources.begin(), font->Sources.end(), [this]( const ImFontConfig *source ) -> bool {
                return source->FontData == mLanguageFont.data();
            } ) };

            if ( hasFont ) {
                continue;
            }

            ImFontConfig config{};
            config.MergeMode = true;
            config.DstFont = font;
            config.FontDataOwnedByAtlas = false;

            if ( !atlas->AddFontFromMemoryTTF( mLanguageFont.data(), static_cast<int>( mLanguageFont.size() ), kFontBaseSize, &config ) ) {
                MKT_CORE_LOGGER_WARN( "Could not add the system's font for the language '{}'.", mFontLanguage );
                mLanguageFont.clear();
                return;
            }
        }
    }

    // The parts of ImGui's settings that say where windows are.
    static constexpr eastl::array<core::cstr, 2> kLayoutSettings{ "Window", "Docking" };

    auto ImGuiService::CaptureLayout() -> eastl::string {
        MKT_BEGIN_PROFILER();
        ImGuiTextBuffer text{};

        for ( const auto name: kLayoutSettings ) {
            auto *handler{ ImGui::FindSettingsHandler( name ) };
            handler->WriteAllFn( ImGui::GetCurrentContext(), handler, &text );
        }

        return eastl::string{ text.c_str() };
    }

    auto ImGuiService::PrepareFrame() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        ApplyInterfaceFont();
        ApplyConsoleFont();
        AddLanguageFont();

        if ( !mPendingLayout.empty() ) {
            // Dock nodes may be referenced by active windows. Replace them only between frames.
            // Tables keep the widths of their columns, which belong to no layout.
            for ( const auto name: kLayoutSettings ) {
                auto *handler{ ImGui::FindSettingsHandler( name ) };
                handler->ClearAllFn( ImGui::GetCurrentContext(), handler );
            }

            ImGui::LoadIniSettingsFromMemory( mPendingLayout.data(), mPendingLayout.size() );
            mPendingLayout.clear();
        }

        // Floating docking nodes update their tab bars during NewFrame.
        const ImGuiScopedStyleVar tabPadding{ ImGuiStyleVar_FramePadding, kWindowTabPadding };
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        ImGuizmo::BeginFrame();
    }

    auto ImGuiService::GetFinalComposition() const -> renderer::rhi::TextureHandle {
        MKT_BEGIN_PROFILER();
        return mRenderer->GetImage();
    }
}// namespace mikoto::imgui
