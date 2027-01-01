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

#include <exception>
#include <fstream>
#include <iterator>
#include <system_error>
#include <vector>

#include <EASTL/utility.h>

#include <imgui_internal.h>

#include <nlohmann/json.hpp>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Filesystem/CacheDirectories.hh>

#include <Logging/Logger.hh>

#include <Scripting/Behaviour/LuaDebugger.hh>

#include <Text/LocalizationService.hh>

#include <Layers/EditorChrome.hh>
#include <Layers/EditorDebugging.hh>

#include <Panels/DebuggerPanel.hh>
#include <Panels/HierarchyPanel.hh>
#include <Panels/InspectorPanel.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    using platform::KeyCode;
    using platform::ModKey;
    using scripting::LuaResume;

    static constexpr cstr kName{ "editor" };
    static constexpr cstr kBreakpointsFile{ "Breakpoints.json" };

    EditorDebugging::Moment::Moment( EditorDebugging &debugging )
        : mDebugging{ debugging } {
        mDebugging.mCanStop = true;
    }

    EditorDebugging::Moment::~Moment() {
        mDebugging.mCanStop = false;
    }

    EditorDebugging::EditorDebugging( EditorContext &context )
        : mContext{ context },
          mDebugger{ scripting::LuaDebugger::Get() },
          mAdapter{ mDebugger } {
    }

    auto EditorDebugging::Initialize( WaitTask wait ) -> void {
        mDebugger.SetHost( {
            .mCanStop = [this] { return mCanStop; },
            .mWait = std::move( wait ),
        } );
        mDebugger.AddOnChanged( [this] { mHasChanges = true; } );
    }

    auto EditorDebugging::Shutdown() -> void {
        UpdateBreakpoints();
        mAdapter.SetPort( 0 );
        mDebugger.SetHost( {} );
    }

    auto EditorDebugging::Update() -> void {
        MKT_BEGIN_PROFILER();
        const auto &state{ *mContext.mEditorState };

        ApplySettings();
        mAdapter.Update();
        mDebugger.SetWatched( kName, state.mRuntimeActive && mContext.mPanelRegistry.Get<DebuggerPanel>()->IsVisible() );
        UpdateBreakpoints();

        // The game can only end once its script did.
        if ( mContext.mStopRequested ) {
            mDebugger.Release();
        }

        if ( mFramesToPanel > 0 && --mFramesToPanel == 0 ) {
            ShowPanel();
        }

        if ( mDebugger.IsStopped() && eastl::exchange( mStopCount, mDebugger.GetStopCount() ) != mDebugger.GetStopCount() ) {
            ShowStop();
        }
    }

    auto EditorDebugging::ApplySettings() -> void {
        auto &settings{ mContext.mEditorState->mDebuggerSettings };

        // A program that is connected can change it, too.
        if ( settings.mStopsAtErrors != mStopsAtErrors ) {
            mDebugger.SetStopsAtErrors( settings.mStopsAtErrors );
        }

        mStopsAtErrors = mDebugger.StopsAtErrors();
        settings.mStopsAtErrors = mStopsAtErrors;
        mAdapter.SetPort( settings.mServesEditors ? settings.mPort : u16{} );

        if ( const auto &problem{ mAdapter.GetProblem() }; problem != mProblem ) {
            mProblem = problem;

            if ( !problem.empty() ) {
                mContext.mNotifications.Add( {
                    .mKey = "debugger_port",
                    .mLevel = NoticeLevel::eWarning,
                    .mTitle = string::Format( fmt::runtime( MKT_LOC( "debugger_port_problem" ).c_str() ), settings.mPort ),
                    .mText = problem.c_str(),
                } );
            }
        }
    }

    // ---------------------------------------------------------------- Breakpoints

    auto EditorDebugging::GetBreakpointsFile() const -> std::filesystem::path {
        return mWorkFolder / kBreakpointsFile;
    }

    auto EditorDebugging::UpdateBreakpoints() -> void {
        const bool hasProject{ mContext.mEditorState->mHasProject && !mContext.mEditorState->mViewerMode };
        const auto folder{ hasProject ? filesystem::CacheDirectories::GetWorkDirectory().GetPathTyped<std::filesystem::path>() : std::filesystem::path{} };

        if ( folder != mWorkFolder ) {
            mWorkFolder = folder;
            LoadBreakpoints();
        }

        if ( eastl::exchange( mHasChanges, false ) && !mWorkFolder.empty() ) {
            SaveBreakpoints();
        }
    }

    // By the scripts' paths from the project's folder, so that it can move. The work folder is in it.
    auto EditorDebugging::LoadBreakpoints() -> void {
        mDebugger.ClearBreakpoints();
        mSavedText.clear();

        if ( mWorkFolder.empty() ) {
            return;
        }

        if ( std::ifstream file{ GetBreakpointsFile(), std::ios::binary } ) {
            mSavedText.assign( std::istreambuf_iterator<char>{ file }, {} );
        }

        const auto files = nlohmann::json::parse( mSavedText, nullptr, false );

        if ( !files.is_object() ) {
            return;
        }

        for ( const auto &[name, lines]: files.items() ) {
            try {
                const auto path{ mWorkFolder.parent_path() / std::filesystem::u8path( name ) };
                const auto text{ path.u8string() };
                mDebugger.SetBreakpoints( std::string{ text.begin(), text.end() }, lines.get<std::vector<i32>>() );
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_WARN( "Cannot read the breakpoints of {}: {}", name, error.what() );
            }
        }
    }

    auto EditorDebugging::SaveBreakpoints() -> void {
        auto files = nlohmann::json::object();

        for ( const auto &[path, breakpoints]: mDebugger.GetBreakpoints() ) {
            std::vector<i32> lines{};

            for ( const auto &breakpoint: breakpoints ) {
                lines.push_back( breakpoint.mLine );
            }

            const auto name{ std::filesystem::u8path( path ).lexically_proximate( mWorkFolder.parent_path() ).generic_u8string() };
            files[std::string{ name.begin(), name.end() }] = std::move( lines );
        }

        static constexpr int kIndent{ 2 };
        const auto text{ files.empty() ? std::string{} : files.dump( kIndent ) };

        // They also change when a script finds their lines.
        if ( text == mSavedText ) {
            return;
        }

        std::error_code error{};
        std::filesystem::create_directories( mWorkFolder, error );

        if ( std::ofstream file{ GetBreakpointsFile(), std::ios::binary | std::ios::trunc }; !file || !( file << text ) ) {
            MKT_CORE_LOGGER_WARN( "Cannot keep the breakpoints in {}.", GetBreakpointsFile().string() );
        }

        mSavedText = text;
    }

    // ---------------------------------------------------------------- A script stands still

    auto EditorDebugging::HandleKeyPressed( const KeyCode key, const ModKey modifiers, const bool isRepeated ) -> bool {
        if ( !mDebugger.IsStopped() ) {
            return false;
        }

        const bool isPlain{ modifiers == ModKey::eNone };
        const bool isShift{ modifiers == ModKey::eShift };

        if ( key == KeyCode::Key_F5 && isPlain ) {
            // The next breakpoint may be reached while the key is still down.
            if ( !isRepeated ) {
                mDebugger.Resume( LuaResume::eContinue );
            }

            return true;
        }

        if ( key == KeyCode::Key_F10 && isPlain ) {
            mDebugger.Resume( LuaResume::eStepOver );
            return true;
        }

        if ( key == KeyCode::Key_F11 && ( isPlain || isShift ) ) {
            mDebugger.Resume( isShift ? LuaResume::eStepOut : LuaResume::eStepInto );
            return true;
        }

        return false;
    }

    auto EditorDebugging::ShowStop() -> void {
        auto &state{ *mContext.mEditorState };
        const auto &calls{ mDebugger.GetStop()->mFrames };
        state.mDebuggedCall = 0;

        // An error can be in a function of the engine, which has no script.
        while ( state.mDebuggedCall + 1 < calls.size() && calls[state.mDebuggedCall].mFile.empty() ) {
            ++state.mDebuggedCall;
        }

        // Another program shows it.
        if ( mAdapter.IsConnected() || state.mDebuggedCall >= calls.size() || calls[state.mDebuggedCall].mFile.empty() ) {
            return;
        }

        if ( state.mScreenPresentTarget != ScreenPresentTarget::ePanels ) {
            mContext.mChrome->ToggleViewportPresentation( state.mScreenPresentTarget );
        }

        const auto &call{ calls[state.mDebuggedCall] };
        const bool showsScripts{ mContext.mPanelRegistry.Get<HierarchyPanel>()->GetScriptEditor().IsVisible() };
        const bool showsPanel{ mContext.mPanelRegistry.Get<DebuggerPanel>()->IsVisible() };

        if ( !showsScripts || !showsPanel ) {
            state.mCommands.mShowScriptWorkspace();
            mFramesToPanel = kLayoutFrames;
        }

        state.mOpen.mScriptLine.Request( { .mScript = filesystem::Path{ call.mFile.c_str() }, .mLine = call.mLine } );
    }

    // The user's Script workspace can be older than the panel: then it gets a place beside the Inspector.
    auto EditorDebugging::ShowPanel() -> void {
        auto *panel{ mContext.mPanelRegistry.Get<DebuggerPanel>() };

        if ( panel->IsVisible() ) {
            return;
        }

        const auto name{ panel->GetHeaderName() };
        const auto *inspector{ ImGui::FindWindowByName( mContext.mPanelRegistry.Get<InspectorPanel>()->GetHeaderName().data() ) };

        if ( inspector && inspector->DockId != 0 && !ImGui::FindWindowByName( name.data() ) && !ImGui::FindWindowSettingsByID( ImHashStr( name.data() ) ) ) {
            ImGui::DockBuilderDockWindow( name.data(), inspector->DockId );
        }

        panel->SetVisible( true );
    }
}// namespace mikoto::editor
