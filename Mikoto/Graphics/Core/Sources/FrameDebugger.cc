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

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>

#include <renderdoc_app.h>

#include <EASTL/array.h>
#include <EASTL/span.h>
#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Platform.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Core/FrameDebugger.hh>
#include <Graphics/Core/SceneRenderer.hh>

#include <Logging/Logger.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )
#include <windows.h>

#include <shellapi.h>
#else
#include <dlfcn.h>
#endif

namespace mikoto::graphics {

    using namespace core;
    using namespace mikoto::core;

    // =================================================
    // Captures
    // =================================================

    // By FrameDebuggerType.
    static constexpr cstr kNames[]{ "", "RenderDoc", "PIX", "Nsight Graphics" };
    static constexpr cstr kKeys[]{ "", "renderdoc", "pix", "nsight" };

    // PIX tells nobody when a recording is done: it is once its size stays for this many frames.
    static constexpr u32 kUnchangedFrames{ 60 };

#if defined( MIKOTO_PLATFORM_WINDOWS )
    static constexpr const wchar_t *kRenderDocLibrary{ L"renderdoc.dll" };
    static constexpr const wchar_t *kPixLibrary{ L"WinPixGpuCapturer.dll" };

    MKT_NODISCARD static auto FindLoadedLibrary( const wchar_t *name ) -> void * {
        return GetModuleHandleW( name );
    }

    MKT_NODISCARD static auto LoadDebuggerLibrary( const filesystem::Path &path ) -> void * {
        return LoadLibraryExW( path.GetPathTyped<std::filesystem::path>().c_str(), nullptr, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS | LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR );
    }

    MKT_NODISCARD static auto GetFunction( void *library, const cstr name ) -> void * {
        return reinterpret_cast<void *>( GetProcAddress( static_cast<HMODULE>( library ), name ) );
    }

    MKT_NODISCARD static auto GetProgramFiles() -> std::filesystem::path {
        const auto *folder{ _wgetenv( L"ProgramFiles" ) };
        return folder ? folder : L"C:\\Program Files";
    }

    // The newest folder in @p root whose name begins with @p prefix and that has one of the files.
    MKT_NODISCARD static auto FindNewest( const std::filesystem::path &root, const std::wstring &prefix, const eastl::span<const wchar_t *const> files ) -> filesystem::Path {
        std::filesystem::path newest{};
        std::filesystem::path found{};
        std::error_code error{};

        for ( std::filesystem::directory_iterator entry{ root, error }, end{}; !error && entry != end; entry.increment( error ) ) {
            const auto name{ entry->path().filename() };

            // Their numbers have a fixed length ( 2025.5.0, 2409.23 ), so the order of the letters is that of the versions.
            if ( !name.native().starts_with( prefix ) || ( !newest.empty() && name < newest ) ) {
                continue;
            }

            for ( const auto *file: files ) {
                std::error_code missing{};

                if ( std::filesystem::is_regular_file( entry->path() / file, missing ) ) {
                    newest = name;
                    found = entry->path() / file;
                    break;
                }
            }
        }

        return found.empty() ? filesystem::Path{} : filesystem::Path{ found };
    }

    // RenderDoc's installer registers its files with Windows, wherever they are.
    MKT_NODISCARD static auto FindRenderDoc() -> filesystem::Path {
        constexpr const wchar_t *kKey{ L"SOFTWARE\\Classes\\RenderDoc.RDCCapture.1\\DefaultIcon" };
        eastl::array<wchar_t, MAX_PATH> icon{};
        DWORD size{ sizeof( icon ) };
        std::error_code error{};

        if ( RegGetValueW( HKEY_LOCAL_MACHINE, kKey, nullptr, RRF_RT_REG_SZ, nullptr, icon.data(), &size ) == ERROR_SUCCESS ) {
            std::wstring program{ icon.data() };
            std::erase( program, L'"' );

            if ( const auto library{ std::filesystem::path{ program }.parent_path() / kRenderDocLibrary }; std::filesystem::is_regular_file( library, error ) ) {
                return filesystem::Path{ library };
            }
        }

        const auto library{ GetProgramFiles() / L"RenderDoc" / kRenderDocLibrary };
        return std::filesystem::is_regular_file( library, error ) ? filesystem::Path{ library } : filesystem::Path{};
    }

    auto FindFrameDebugger( const FrameDebuggerType type ) -> filesystem::Path {
        MKT_BEGIN_PROFILER();

        switch ( type ) {
            case FrameDebuggerType::eRenderDoc:
                return FindRenderDoc();
            case FrameDebuggerType::ePix: {
                static constexpr const wchar_t *kFiles[]{ kPixLibrary };
                return FindNewest( GetProgramFiles() / L"Microsoft PIX", {}, kFiles );
            }
            case FrameDebuggerType::eNsight: {
                static constexpr const wchar_t *kFiles[]{
                    L"host\\windows-desktop-nomad-x64\\ngfx-capture.exe",
                    L"target\\windows-desktop-nomad-x64\\ngfx-capture.exe",
                };
                return FindNewest( GetProgramFiles() / L"NVIDIA Corporation", L"Nsight Graphics", kFiles );
            }
            default:
                return {};
        }
    }

    MKT_NODISCARD static auto IsPixLoaded() -> bool {
        return FindLoadedLibrary( kPixLibrary ) != nullptr;
    }

    // What PIXGpuCaptureNextFrames of pix3.h calls.
    // https://github.com/microsoft/PixEvents/blob/main/include/pix3_win.h
    MKT_NODISCARD static auto CaptureWithPix( const filesystem::Path &path ) -> bool {
        using CaptureNextFrame = HRESULT( WINAPI * )( PCWSTR, UINT32 );
        const auto capture{ reinterpret_cast<CaptureNextFrame>( GetFunction( FindLoadedLibrary( kPixLibrary ), "CaptureNextFrame" ) ) };

        return capture && SUCCEEDED( capture( path.GetPathTyped<std::filesystem::path>().c_str(), 1 ) );
    }

    static auto OpenCapture( const filesystem::Path &path ) -> void {
        ShellExecuteW( nullptr, L"open", path.GetPathTyped<std::filesystem::path>().c_str(), nullptr, nullptr, SW_SHOWNORMAL );
    }
#else
    static constexpr cstr kRenderDocLibrary{ "librenderdoc.so" };

    MKT_NODISCARD static auto FindLoadedLibrary( const cstr name ) -> void * {
        return dlopen( name, RTLD_NOW | RTLD_NOLOAD );
    }

    MKT_NODISCARD static auto LoadDebuggerLibrary( const filesystem::Path &path ) -> void * {
        return dlopen( path.GetC_Str(), RTLD_NOW );
    }

    MKT_NODISCARD static auto GetFunction( void *library, const cstr name ) -> void * {
        return dlsym( library, name );
    }

    // The system knows where its libraries are.
    auto FindFrameDebugger( const FrameDebuggerType type ) -> filesystem::Path {
        if ( type != FrameDebuggerType::eRenderDoc ) {
            return {};
        }

        auto *library{ dlopen( kRenderDocLibrary, RTLD_LAZY | RTLD_NOLOAD ) };
        std::error_code error{};

        if ( library ) {
            dlclose( library );
            return filesystem::Path{ kRenderDocLibrary };
        }

        for ( const auto *folder: { "/usr/lib", "/usr/lib64", "/usr/lib/x86_64-linux-gnu", "/usr/local/lib" } ) {
            if ( const auto path{ std::filesystem::path{ folder } / kRenderDocLibrary }; std::filesystem::is_regular_file( path, error ) ) {
                return filesystem::Path{ path };
            }
        }

        return {};
    }

    MKT_NODISCARD static auto IsPixLoaded() -> bool {
        return false;
    }

    MKT_NODISCARD static auto CaptureWithPix( const filesystem::Path & ) -> bool {
        return false;
    }

    static auto OpenCapture( const filesystem::Path & ) -> void {
    }
#endif

    auto GetFrameDebuggerName( const FrameDebuggerType type ) -> cstr {
        return kNames[static_cast<usize>( type )];
    }

    auto GetFrameDebuggerKey( const FrameDebuggerType type ) -> cstr {
        return kKeys[static_cast<usize>( type )];
    }

    auto InferFrameDebugger( const eastl::string_view key ) -> FrameDebuggerType {
        for ( usize type{ 1 }; type < static_cast<usize>( FrameDebuggerType::eCount ); ++type ) {
            if ( key == kKeys[type] ) {
                return static_cast<FrameDebuggerType>( type );
            }
        }

        return FrameDebuggerType::eNone;
    }

    auto GetRequestedFrameDebugger() -> FrameDebuggerType {
        const auto *key{ std::getenv( kFrameDebuggerVariable ) };
        const auto type{ InferFrameDebugger( key ? key : "" ) };

        if ( key && *key && type == FrameDebuggerType::eNone ) {
            MKT_CORE_LOGGER_WARN( "{} is '{}'; expected renderdoc, pix or nsight.", kFrameDebuggerVariable, key );
        }

        return type;
    }

    FrameDebugger::FrameDebugger( const FrameDebuggerType wanted ) {
        MKT_BEGIN_PROFILER();

        // Already here: the program was started from the debugger.
        if ( AttachRenderDoc( FindLoadedLibrary( kRenderDocLibrary ) ) ) {
            mType = FrameDebuggerType::eRenderDoc;
        }
        else if ( IsPixLoaded() ) {
            mType = FrameDebuggerType::ePix;
        }
        else if ( wanted == FrameDebuggerType::eNsight ) {
            mType = wanted;
        }
        else if ( wanted != FrameDebuggerType::eNone ) {
            const auto path{ FindFrameDebugger( wanted ) };
            auto *library{ path.IsEmpty() ? nullptr : LoadDebuggerLibrary( path ) };
            const bool isReady{ library && ( wanted != FrameDebuggerType::eRenderDoc || AttachRenderDoc( library ) ) };

            if ( !isReady ) {
                MKT_CORE_LOGGER_ERROR( "{} could not be loaded{}{}.", GetFrameDebuggerName( wanted ), path.IsEmpty() ? ": it isn't installed" : " from ", path.GetC_Str() );
                return;
            }

            mType = wanted;

            // Its own keys and its line at the top of the picture are only in the way of an application's own.
            if ( mRenderDoc ) {
                mRenderDoc->SetCaptureKeys( nullptr, 0 );
                mRenderDoc->SetFocusToggleKeys( nullptr, 0 );
                mRenderDoc->MaskOverlayBits( eRENDERDOC_Overlay_None, eRENDERDOC_Overlay_None );
            }
        }

        if ( mType != FrameDebuggerType::eNone ) {
            MKT_CORE_LOGGER_INFO( "{} watches this program.", GetFrameDebuggerName( mType ) );
        }
    }

    auto FrameDebugger::AttachRenderDoc( void *library ) -> bool {
        if ( !library ) {
            return false;
        }

        const auto getApi{ reinterpret_cast<pRENDERDOC_GetAPI>( GetFunction( library, "RENDERDOC_GetAPI" ) ) };
        void *api{};

        // The oldest version with everything that is called here.
        if ( !getApi || getApi( eRENDERDOC_API_Version_1_5_0, &api ) != 1 ) {
            return false;
        }

        mRenderDoc = static_cast<RENDERDOC_API_1_7_0 *>( api );
        return true;
    }

    auto FrameDebugger::CaptureFrame( const filesystem::Path &directory ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mIsCapturing || !CanCapture() ) {
            return;
        }

        const auto folder{ directory.GetPathTyped<std::filesystem::path>() };
        std::error_code error{};
        std::filesystem::create_directories( folder, error );

        if ( mType == FrameDebuggerType::eRenderDoc ) {
            // It adds the frame's number and the ending.
            const filesystem::Path name{ folder / "Mikoto" };
            mRenderDoc->SetCaptureFilePathTemplate( name.GetC_Str() );
            mCaptureCount = mRenderDoc->GetNumCaptures();
            mRenderDoc->TriggerCapture();
            mIsCapturing = true;
            return;
        }

        for ( u32 number{ 1 }; mCapture.IsEmpty() || std::filesystem::exists( mCapture.GetPathTyped<std::filesystem::path>(), error ); ++number ) {
            mCapture = filesystem::Path{ folder / string::Format( "Mikoto_{}.wpix", number ).c_str() };
        }

        mCaptureSize = 0;
        mUnchangedFrames = 0;
        mIsCapturing = CaptureWithPix( mCapture );

        if ( !mIsCapturing ) {
            MKT_CORE_LOGGER_ERROR( "PIX could not record the frame. It only works with Direct3D 12." );
        }
    }

    auto FrameDebugger::Update() -> void {
        if ( !mIsCapturing ) {
            return;
        }

        if ( mType == FrameDebuggerType::eRenderDoc ) {
            if ( mRenderDoc->GetNumCaptures() > mCaptureCount ) {
                mIsCapturing = false;
                OpenRenderDocCapture();
            }
        }
        else if ( IsWritten() ) {
            mIsCapturing = false;
            MKT_CORE_LOGGER_INFO( "Frame recorded: {}", mCapture.GetC_Str() );
            OpenCapture( mCapture );
        }
    }

    auto FrameDebugger::OpenRenderDocCapture() const -> void {
        MKT_BEGIN_PROFILER();
        const auto index{ mRenderDoc->GetNumCaptures() - 1 };
        u32 length{};

        if ( mRenderDoc->GetCapture( index, nullptr, &length, nullptr ) != 1 || length == 0 ) {
            return;
        }

        eastl::string path( length, '\0' );
        ( void )mRenderDoc->GetCapture( index, path.data(), &length, nullptr );
        path.resize( std::strlen( path.c_str() ) );
        MKT_CORE_LOGGER_INFO( "Frame recorded: {}", path.c_str() );

        // An open RenderDoc that is connected lists the recording by itself.
        if ( mRenderDoc->IsTargetControlConnected() ) {
            ( void )mRenderDoc->ShowReplayUI();
        }
        else if ( mRenderDoc->LaunchReplayUI( 1, string::Format( "\"{}\"", path.c_str() ).c_str() ) == 0 ) {
            MKT_CORE_LOGGER_ERROR( "RenderDoc could not be opened. Open the recording from there." );
        }
    }

    auto FrameDebugger::IsWritten() -> bool {
        std::error_code error{};
        const auto size{ std::filesystem::file_size( mCapture.GetPathTyped<std::filesystem::path>(), error ) };

        if ( error || size == 0 || size != mCaptureSize ) {
            mCaptureSize = error ? 0 : size;
            mUnchangedFrames = 0;
            return false;
        }

        return ++mUnchangedFrames >= kUnchangedFrames;
    }

    auto FrameDebugger::GetType() const -> FrameDebuggerType {
        return mType;
    }

    auto FrameDebugger::CanCapture() const -> bool {
        return mType == FrameDebuggerType::eRenderDoc || mType == FrameDebuggerType::ePix;
    }

    auto FrameDebugger::IsCapturing() const -> bool {
        return mIsCapturing;
    }

    // =================================================
    // Crashes on purpose
    // =================================================

    static constexpr cstr kPassName{ "CrashTest" };

    static std::atomic<CrashTest> gRequestedTest{ CrashTest::eNone };

    struct CrashTestInfo {
        FGPipelineHandle mPipeline{};
        FGBufferHandle mFlag{};
    };

    class CrashTestFeature final : public IViewFeature {
    public:
        auto Prepare( const ViewFrame & ) -> void override {
        }

        auto PrepareWorldGraph() -> void override {
        }

        auto PrepareFrame( FrameGraph& graph ) -> void override {
            const bool requested{ gRequestedTest.load() != CrashTest::eNone };

            if ( !requested || mEnabled || !graph.IsPassPresent( kPassName ) ) {
                return;
            }

            graph.EnablePass( kPassName );
            mEnabled = true;
        }

        MKT_NODISCARD auto GetSurfacePasses() const -> eastl::span<const core::cstr> override {
            return {};
        }

        auto RegisterPasses( FrameGraph& graph, ViewFeatureStage stage, u32 ) -> void override {
            MKT_BEGIN_PROFILER();

            if ( stage != ViewFeatureStage::eSimulation ) {
                return;
            }

            auto& info{ graph.GetOrCreate<CrashTestInfo>() };

            info.mPipeline = graph.CreateCompute( "CrashTest_Pipeline", "CrashTest_Comp.slang" );

            info.mFlag = graph.Create( FGBufferDescription{}
                .SetName( "CrashTest_Flag" )
                .SetSizeBytes( sizeof( u32 ) )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured ) );

            graph.AddTask( FGTask::Compute( kPassName )
                .Writes( info.mFlag )
                .KeepAlive()
                .Executes( []( ComputeContext& context, Blackboard& blackboard ) {
                    const auto& data{ blackboard.Get<CrashTestInfo>() };

                    // Mirrors CrashTest_Comp.slang's Parameters.
                    struct Parameters {
                        u64 mFlag{};
                        u32 mTest{};
                        u32 mPadding{};
                    };

                    context.Bind( data.mPipeline );
                    context.SetParameters( Parameters{ .mFlag = context.GetAddress( data.mFlag ), .mTest = static_cast<u32>( gRequestedTest.load() ) } );
                    context.Dispatch( 1, 1, 1 );
                } ) );

            graph.DisablePass( kPassName );
            mEnabled = false;
        }

    private:
        bool mEnabled{};
    };

    auto RequestCrashTest( CrashTest test ) -> void {
        MKT_CORE_LOGGER_WARN( "GPU crash test {} requested: the device will be lost.", static_cast<u32>( test ) );
        gRequestedTest = test;
    }

    auto RegisterCrashTests() -> void {
        ViewFeatureRegistry::Register( kPassName, []( rhi::RenderResolution ) -> eastl::unique_ptr<IViewFeature> {
            return eastl::make_unique<CrashTestFeature>();
        } );
    }

}// namespace mikoto::graphics
