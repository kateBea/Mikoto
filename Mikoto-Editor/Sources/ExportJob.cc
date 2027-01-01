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

#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>

#include <Platform/Program.hh>

#include <Application/BackgroundTasks.hh>
#include <Application/ExportJob.hh>

namespace mikoto::editor {

    namespace fs = std::filesystem;
    using namespace mikoto::core;

    static auto ToUtf8( const fs::path &path ) -> std::string {
        const auto text{ path.u8string() };
        return { reinterpret_cast<const char *>( text.data() ), text.size() };
    }

    // What the player reads the password from ( ExportGame.hh ).
    static constexpr cstr kKeyPasswordVariable{ "MIKOTO_ANDROID_KEY_PASSWORD" };

    // ---------------------------------------------------------------- Before

    auto FindOwnPlayer() -> project::ExportPlayer {
        // Beside the editor in a release, and beside its folder where both were built.
        std::error_code error{};
        const auto folder{ fs::current_path( error ) };

        for ( const auto &place: { folder / "Player", folder.parent_path() / "Mikoto-Runtime" } ) {
            if ( auto player{ project::FindExportPlayer( place, project::GetHostSystem() ) }; player.IsValid() ) {
                return player;
            }
        }

        return {};
    }

    auto FindExportIssues( const project::ExportCheckInput &input, const eastl::array<filesystem::Path, project::kExportSystemCount> &playerFolders ) -> ExportFindings {
        ExportFindings findings{};
        const auto own{ FindOwnPlayer() };

        for ( u32 index{}; index < project::kExportSystemCount; ++index ) {
            const auto system{ static_cast<project::ExportSystem>( index ) };
            auto &player{ findings.mPlayers[index] };
            player = system == project::GetHostSystem() ? own : project::FindExportPlayer( playerFolders[index].GetPathTyped<fs::path>(), system );

            if ( !player.IsValid() ) {
                player = project::FindNearPlayer( own, system );
            }

            findings.mIsOtherVersion[index] = player.IsValid() && !project::IsSameEngine( "Resources", player.mResources );
        }

        findings.mReport = project::CheckExport( input );
        return findings;
    }

    // ---------------------------------------------------------------- While it runs

    auto ExportJob::HearLine( const std::string_view line ) -> void {
        if ( line.empty() ) {
            return;
        }

        const std::lock_guard lock{ mMutex };

        if ( const auto progress{ project::ReadExportProgress( { line.data(), line.size() } ) } ) {
            mState.mStep = progress->mStep;
            mState.mSteps[static_cast<usize>( progress->mStep )] = *progress;
        }
        else {
            mState.mMessages.emplace_back( line.data(), line.size() );
        }
    }

    auto ExportJob::Finish( eastl::string error, const bool isStopped, const f64 seconds ) -> void {
        const std::lock_guard lock{ mMutex };
        mState.mError = eastl::move( error );
        mState.mIsStopped = isStopped;
        mState.mSeconds = seconds;
        mState.mIsFinished = true;
    }

    auto ExportJob::GetState() const -> ExportJobState {
        const std::lock_guard lock{ mMutex };
        return mState;
    }

    // What was wrong, without the lines that say where in the code: "MikotoRuntime: Message: ... @File: ...".
    static auto ReadReason( const platform::ProgramResult &result ) -> eastl::string {
        static constexpr std::string_view kStart{ "Message: " };
        static constexpr std::string_view kEnd{ "\n@File" };

        std::string_view text{ result.mOutput };

        if ( const auto start{ text.rfind( kStart ) }; result.mIsStarted && start != std::string_view::npos ) {
            text.remove_prefix( start + kStart.size() );
            text = text.substr( 0, text.find( kEnd ) );
        }
        else if ( result.mIsStarted ) {
            // It was ended by something else, and what it printed last says most.
            static constexpr usize kMost{ 600 };
            text.remove_prefix( text.size() > kMost ? text.size() - kMost : 0 );
        }

        while ( !text.empty() && ( text.back() == '\n' || text.back() == '\r' ) ) {
            text.remove_suffix( 1 );
        }

        return text.empty() ? eastl::string{ "The player ended without a word." } : eastl::string{ text.data(), text.size() };
    }

    static auto MakeCall( const ExportOrder &order ) -> platform::ProgramCall {
        platform::ProgramCall call{ .mArguments = { ToUtf8( order.mPlayer.mProgram ), "--project", order.mProject.GetC_Str(), "--export", "--progress" } };

        for ( const auto system: order.mSystems ) {
            const std::string name{ project::GetExportSystemName( system ) };
            call.mArguments.insert( call.mArguments.end(), { "--system", name } );

            if ( const auto &folder{ order.mPlayerFolders[static_cast<usize>( system )] }; system != project::GetHostSystem() && !folder.IsEmpty() ) {
                call.mArguments.insert( call.mArguments.end(), { "--player", name + "=" + folder.GetC_Str() } );
            }
        }

        if ( !order.mKeyPassword.empty() ) {
            // Not with the arguments, which every program on the computer can read.
            call.mVariables.emplace_back( kKeyPasswordVariable, order.mKeyPassword.c_str() );
        }

        return call;
    }

    auto StartExport( BackgroundTasks &tasks, const ExportOrder &order ) -> eastl::shared_ptr<ExportJob> {
        auto job{ eastl::make_shared<ExportJob>() };

        const bool isStarted{ tasks.Start( kExportTask, order.mTitle, [job, call = MakeCall( order )]( BackgroundTaskProgress &progress ) -> BackgroundTasks::Finisher {
            const auto start{ std::chrono::steady_clock::now() };
            const auto result{ platform::RunProgram( call, {
                .mOnLine = [&]( const std::string_view line ) { job->HearLine( line ); },
                .mIsStopped = [&] { return progress.IsCancelled(); },
            } ) };
            const std::chrono::duration<f64> seconds{ std::chrono::steady_clock::now() - start };
            const bool isStopped{ progress.IsCancelled() };
            const auto error{ result.IsSuccess() || isStopped ? eastl::string{} : ReadReason( result ) };
            job->Finish( error, isStopped, seconds.count() );

            if ( !error.empty() ) {
                // The notices tell of it, too: people read this one.
                throw std::runtime_error{ error.c_str() };
            }

            return {};
        } ) };

        return isStarted ? job : nullptr;
    }
}// namespace mikoto::editor
