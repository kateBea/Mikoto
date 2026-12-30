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
#include <memory>
#include <system_error>

#include <EASTL/utility.h>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Filesystem/CacheDirectories.hh>

#include <Logging/Logger.hh>

#include <Text/LocalizationService.hh>

#include <Application/GitRepository.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace std::chrono_literals;

    static constexpr cstr kTaskKey{ "git" };
    static constexpr cstr kPictureFolder{ "Git" };

    // How often to look for changes that nobody asked git for, such as a saved scene.
    static constexpr auto kReadWhileVisible{ 3s };
    static constexpr auto kReadWhileHidden{ 15s };

    // A large repository takes long to look at, so that it is looked at less often.
    static constexpr i64 kRestPerRead{ 10 };

    template<typename Value>
    static auto IsReady( const std::future<Value> &worker ) -> bool {
        return worker.valid() && worker.wait_for( 0s ) == std::future_status::ready;
    }

    template<typename Key, typename Value>
    auto GitRepository::Reading<Key, Value>::Take() -> bool {
        if ( !IsReady( mWorker ) ) {
            return false;
        }

        mKey = mPendingKey;

        try {
            mValue = mWorker.get();
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "Could not read the repository: {}", error.what() );
            mValue = Value{};
        }

        return true;
    }

    template<typename Key, typename Value>
    auto GitRepository::Reading<Key, Value>::Clear() -> void {
        mKey = {};
        mValue.reset();
    }

    GitRepository::GitRepository( BackgroundTasks &tasks, Notifications &notifications )
        : mTasks{ tasks },
          mNotifications{ notifications } {
    }

    auto GitRepository::SetOpenFiles( GitOpenFiles files ) -> void {
        mOpenFiles = eastl::move( files );
    }

    auto GitRepository::SetProject( const std::filesystem::path &folder ) -> void {
        if ( folder == mProject ) {
            return;
        }

        mProject = folder;
        mStatus = { .mState = folder.empty() ? GitState::eNoProject : GitState::eReading, .mProject = folder };
        mProblem.clear();
        mHistory.Clear();
        mCommitFiles.Clear();
        mChange.Clear();
        Refresh();
    }

    auto GitRepository::SetPanelVisible( const bool isVisible ) -> void {
        // Opened, it shows what is there now.
        if ( isVisible && !mIsPanelVisible ) {
            mNextRead = {};
        }

        mIsPanelVisible = isVisible;
    }

    auto GitRepository::Refresh() -> void {
        mNextRead = {};
        mIsReadComplete = true;

        // It may have been installed since.
        if ( mInstallation.mValue && !mInstallation.mValue->mHasGit ) {
            mInstallation.Clear();
        }
    }

    auto GitRepository::StartReading() -> void {
        mReadStart = Clock::now();
        const auto last{ eastl::exchange( mIsReadComplete, false ) ? nullptr : std::make_shared<GitStatus>( mStatus ) };
        mReader = std::async( std::launch::async, [folder = mProject, last]() -> GitStatus {
            return ReadGitStatus( folder, last.get() );
        } );
    }

    auto GitRepository::Update() -> void {
        const auto now{ Clock::now() };

        if ( IsReady( mReader ) ) {
            const auto shortest{ mIsPanelVisible ? Clock::duration{ kReadWhileVisible } : Clock::duration{ kReadWhileHidden } };
            const auto rest{ eastl::max( shortest, ( now - mReadStart ) * kRestPerRead ) };

            try {
                // The project may be another one by now.
                if ( auto status{ mReader.get() }; status.mProject == mProject ) {
                    const bool isStopped{ status.HasConflicts() && !mStatus.HasConflicts() };
                    mStatus = eastl::move( status );

                    if ( isStopped && !mIsPanelVisible ) {
                        mNotifications.Add( { .mKey = kTaskKey, .mLevel = NoticeLevel::eWarning, .mTitle = MKT_LOC( "git_pull_stopped" ), .mText = MKT_LOC( "git_pull_stopped_text" ) } );
                    }
                }
            } catch ( const std::exception &error ) {
                mStatus = { .mState = GitState::eUnreadable, .mProblem = error.what(), .mProject = mProject };
            }

            // Asked for in the meantime.
            if ( !mIsReadComplete ) {
                mNextRead = now + rest;
            }
        }

        // Without git there is nothing to look at until the user asks again.
        const bool isDue{ mIsReadComplete || ( now >= mNextRead && mStatus.mState != GitState::eNotInstalled ) };

        if ( isDue && !mProject.empty() && !mReader.valid() && !IsBusy() ) {
            StartReading();
        }
    }

    auto GitRepository::Run( const cstr title, Command command, const bool changesFiles ) -> void {
        // What the editor has open may be different afterwards.
        struct OpenFile {
            std::filesystem::path mPath{};
            std::filesystem::file_time_type mTime{};
        };

        const auto getTime{ []( const std::filesystem::path &path ) {
            std::error_code error{};
            return std::filesystem::last_write_time( path, error );
        } };

        eastl::vector<OpenFile> files{};

        if ( changesFiles && mOpenFiles.mGet ) {
            for ( auto &path: mOpenFiles.mGet() ) {
                const auto time{ getTime( path ) };
                files.push_back( { .mPath = eastl::move( path ), .mTime = time } );
            }
        }

        mProblem.clear();

        const auto work{ [this, name = MKT_LOC( title ), status = mStatus, command = eastl::move( command ), files, getTime]( BackgroundTaskProgress & ) -> BackgroundTasks::Finisher {
            GitAnswer answer{};

            try {
                answer = command( status );
            } catch ( const std::exception &error ) {
                answer = { .mText = error.what() };
            }

            eastl::vector<std::filesystem::path> changed{};

            for ( const auto &file: files ) {
                if ( getTime( file.mPath ) != file.mTime ) {
                    changed.push_back( file.mPath );
                }
            }

            return [this, name, answer, changed, project = status.mProject]() -> void {
                if ( project != mProject ) {
                    return;
                }

                Finish( answer, name );

                if ( !changed.empty() && mOpenFiles.mReload ) {
                    mOpenFiles.mReload( changed );
                }
            };
        } };

        ( void )mTasks.Start( kTaskKey, MKT_LOC( title ), work );
    }

    auto GitRepository::Finish( const GitAnswer &answer, const eastl::string &title ) -> void {
        Refresh();
        mChange.Clear();

        if ( answer.mIsDone ) {
            ++mCommandCount;
            return;
        }

        mProblem = answer.mText.empty() ? MKT_LOC( "git_failed" ) : answer.mText;

        // The panel says it by itself.
        if ( !mIsPanelVisible ) {
            mNotifications.Add( {
                .mKey = kTaskKey,
                .mLevel = NoticeLevel::eError,
                .mTitle = string::Format( fmt::runtime( MKT_LOC( "notifications_task_failed" ).c_str() ), title.c_str() ),
                .mText = mProblem,
            } );
        }
    }

    auto GitRepository::Create( const GitCreation &creation ) -> void {
        Run( "git_task_create", [project = mProject, creation]( const GitStatus & ) { return CreateGitRepository( project, creation ); } );
    }

    auto GitRepository::Commit( eastl::vector<eastl::string> paths, const eastl::string &message, const bool isPushed ) -> void {
        Run( "git_task_commit", [paths = eastl::move( paths ), message, isPushed]( const GitStatus &status ) -> GitAnswer {
            auto answer{ CommitGitFiles( status, paths, message ) };
            return answer.mIsDone && isPushed ? PushGit( status ) : answer;
        } );
    }

    auto GitRepository::Fetch() -> void {
        Run( "git_task_fetch", FetchGit );
    }

    auto GitRepository::Pull() -> void {
        Run( "git_task_pull", PullGit, true );
    }

    auto GitRepository::Push() -> void {
        Run( "git_task_push", PushGit );
    }

    auto GitRepository::Connect( const eastl::string &address ) -> void {
        Run( "git_task_connect", [address]( const GitStatus &status ) { return ConnectGit( status, address ); } );
    }

    auto GitRepository::SetUser( const eastl::string &name, const eastl::string &email ) -> void {
        Run( "git_task_user", [name, email]( const GitStatus &status ) { return SetGitUser( status, name, email ); } );
    }

    auto GitRepository::SwitchTo( const eastl::string &branch ) -> void {
        Run( "git_task_switch", [branch]( const GitStatus &status ) { return SwitchGitBranch( status, branch ); }, true );
    }

    auto GitRepository::CreateBranch( const eastl::string &branch, const eastl::string &commit ) -> void {
        Run( "git_task_branch", [branch, commit]( const GitStatus &status ) { return CreateGitBranch( status, branch, commit ); }, true );
    }

    auto GitRepository::Show( const eastl::string &commit ) -> void {
        Run( "git_task_switch", [commit]( const GitStatus &status ) { return ShowGitCommit( status, commit ); }, true );
    }

    auto GitRepository::UndoChanges( const eastl::vector<GitFile> &files ) -> void {
        Run( "git_task_undo", [files]( const GitStatus &status ) { return UndoGitChanges( status, files ); }, true );
    }

    auto GitRepository::Solve( const eastl::string &path, const eastl::optional<GitSide> side ) -> void {
        Run( "git_task_solve", [path, side]( const GitStatus &status ) { return SolveGitConflict( status, path, side ); }, true );
    }

    auto GitRepository::FinishMerge() -> void {
        Run( "git_task_merge", FinishGitMerge, true );
    }

    auto GitRepository::AbortMerge() -> void {
        Run( "git_task_abort", AbortGitMerge, true );
    }

    auto GitRepository::ClearProblem() -> void {
        mProblem.clear();
    }

    auto GitRepository::IsBusy() const -> bool {
        return mTasks.IsRunning( kTaskKey );
    }

    auto GitRepository::GetStatus() const -> const GitStatus & {
        return mStatus;
    }

    auto GitRepository::GetInstallation() -> const GitInstallation * {
        ( void )mInstallation.Take();

        if ( !mInstallation.mValue && !mInstallation.mWorker.valid() ) {
            mInstallation.mWorker = std::async( std::launch::async, FindGitInstallation );
        }

        return mInstallation.mValue ? &*mInstallation.mValue : nullptr;
    }

    auto GitRepository::GetProblem() const -> const eastl::string & {
        return mProblem;
    }

    auto GitRepository::GetCommandCount() const -> u64 {
        return mCommandCount;
    }

    auto GitRepository::GetHistory( const u32 count ) -> const eastl::vector<GitCommit> & {
        static const eastl::vector<GitCommit> kNone{};
        const HistoryKey key{ .mCommit = mStatus.mCommit, .mRemotes = mStatus.mRemotes, .mToPush = mStatus.mToPush, .mCount = count };
        ( void )mHistory.Take();

        if ( mStatus.mState == GitState::eReady && !mHistory.mWorker.valid() && ( !mHistory.mValue || mHistory.mKey != key ) ) {
            mHistory.mPendingKey = key;
            mHistory.mWorker = std::async( std::launch::async, [status = mStatus, count]() { return ReadGitHistory( status, count ); } );
        }

        return mHistory.mValue ? *mHistory.mValue : kNone;
    }

    auto GitRepository::GetCommitFiles( const GitCommit &commit ) -> const eastl::vector<GitFile> & {
        static const eastl::vector<GitFile> kNone{};
        ( void )mCommitFiles.Take();

        if ( !mCommitFiles.mWorker.valid() && ( !mCommitFiles.mValue || mCommitFiles.mKey != commit.mID ) ) {
            mCommitFiles.mPendingKey = commit.mID;
            mCommitFiles.mWorker = std::async( std::launch::async, [status = mStatus, commit]() { return ReadGitCommitFiles( status, commit ); } );
        }

        return mCommitFiles.mValue && mCommitFiles.mKey == commit.mID ? *mCommitFiles.mValue : kNone;
    }

    auto GitRepository::GetChange( const GitComparison &comparison ) -> const GitFileChange * {
        ChangeKey key{ .mComparison = comparison };

        if ( comparison.mAfter.empty() ) {
            const auto &name{ comparison.mFile.mPath };
            std::error_code error{};
            key.mTime = std::filesystem::last_write_time( mStatus.mRoot / std::filesystem::path{ std::u8string{ reinterpret_cast<const char8_t *>( name.data() ), name.size() } }, error );
        }

        if ( mChange.Take() ) {
            mChange.mValue->mRevision = ++mChangeCount;
        }

        if ( !mChange.mWorker.valid() && ( !mChange.mValue || mChange.mKey != key ) ) {
            mChange.mPendingKey = key;
            const auto folder{ filesystem::CacheDirectories::GetRoots().mCache.GetPathTyped<std::filesystem::path>() / kPictureFolder };
            mChange.mWorker = std::async( std::launch::async, [status = mStatus, comparison, folder]() { return CompareGitFile( status, comparison, folder ); } );
        }

        // The last answer for the same file stays while a newer one is on its way.
        return mChange.mValue && mChange.mKey.mComparison == comparison ? &*mChange.mValue : nullptr;
    }

}// namespace mikoto::editor
