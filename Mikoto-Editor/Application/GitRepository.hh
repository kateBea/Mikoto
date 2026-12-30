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

#ifndef MIKOTO_APPLICATION_GIT_REPOSITORY_HH
#define MIKOTO_APPLICATION_GIT_REPOSITORY_HH

#include <chrono>
#include <filesystem>
#include <future>

#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Application/BackgroundTasks.hh>
#include <Application/GitChanges.hh>
#include <Application/GitCommands.hh>
#include <Application/Notifications.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor {

    /** The files that the editor has open and must read again when git changes them. */
    struct GitOpenFiles {
        eastl::function<eastl::vector<std::filesystem::path>()> mGet{};
        eastl::function<void( const eastl::vector<std::filesystem::path> & )> mReload{};
    };

    /**
     * The open project's repository, for the Git panel and the icon in the footer.
     *
     * Workers run git; what is here is the last they found. Every method is called on the main thread.
     */
    class GitRepository final {
    public:
        GitRepository( BackgroundTasks &tasks, Notifications &notifications );

        /** Empty while no project is open. */
        auto SetProject( const std::filesystem::path &folder ) -> void;
        auto SetOpenFiles( GitOpenFiles files ) -> void;

        /** Takes what the workers found, and looks again after a while; more often while the panel is visible. */
        auto Update() -> void;
        auto SetPanelVisible( bool isVisible ) -> void;

        /** Looks again as soon as it can, for git itself too when it wasn't installed. */
        auto Refresh() -> void;

        // Commands. Each runs in the background, one at a time; what goes wrong is GetProblem.
        auto Create( const GitCreation &creation ) -> void;
        auto Commit( eastl::vector<eastl::string> paths, const eastl::string &message, bool isPushed ) -> void;
        auto Fetch() -> void;
        auto Pull() -> void;
        auto Push() -> void;
        auto Connect( const eastl::string &address ) -> void;
        auto SetUser( const eastl::string &name, const eastl::string &email ) -> void;
        auto SwitchTo( const eastl::string &branch ) -> void;
        auto CreateBranch( const eastl::string &branch, const eastl::string &commit ) -> void;
        auto Show( const eastl::string &commit ) -> void;
        auto UndoChanges( const eastl::vector<GitFile> &files ) -> void;
        auto Solve( const eastl::string &path, eastl::optional<GitSide> side ) -> void;
        auto FinishMerge() -> void;
        auto AbortMerge() -> void;

        auto ClearProblem() -> void;

        MKT_NODISCARD auto IsBusy() const -> bool;
        MKT_NODISCARD auto GetStatus() const -> const GitStatus &;

        /** Which programs there are, or nothing while they are being looked for. */
        MKT_NODISCARD auto GetInstallation() -> const GitInstallation *;
        MKT_NODISCARD auto GetProblem() const -> const eastl::string &;

        /** Goes up with every command that worked. */
        MKT_NODISCARD auto GetCommandCount() const -> core::u64;

        /** The newest commits; read when they are asked for, so the first answer is empty. */
        MKT_NODISCARD auto GetHistory( core::u32 count ) -> const eastl::vector<GitCommit> &;
        MKT_NODISCARD auto GetCommitFiles( const GitCommit &commit ) -> const eastl::vector<GitFile> &;

        /** What changed in a file, or nothing while it is being found out. */
        MKT_NODISCARD auto GetChange( const GitComparison &comparison ) -> const GitFileChange *;

    private:
        // [Internal types]
        using Clock = std::chrono::steady_clock;
        using Command = eastl::function<GitAnswer( const GitStatus & )>;

        /** Something that a worker reads, with what it was read for. */
        template<typename Key, typename Value>
        struct Reading {
            Key mKey{};
            Key mPendingKey{};
            eastl::optional<Value> mValue{};
            std::future<Value> mWorker{};

            /** Takes the worker's answer when it is ready. */
            auto Take() -> bool;
            auto Clear() -> void;
        };

        struct HistoryKey {
            eastl::string mCommit{};
            eastl::vector<eastl::string> mRemotes{};
            core::u64 mToPush{};
            core::u32 mCount{};

            auto operator==( const HistoryKey & ) const -> bool = default;
        };

        struct ChangeKey {
            GitComparison mComparison{};
            std::filesystem::file_time_type mTime{}; /**< of the file on the disk */

            auto operator==( const ChangeKey & ) const -> bool = default;
        };

    private:
        // [Internal usage]
        auto Run( core::cstr title, Command command, bool changesFiles = false ) -> void;
        auto Finish( const GitAnswer &answer, const eastl::string &title ) -> void;
        auto StartReading() -> void;

    private:
        BackgroundTasks &mTasks;
        Notifications &mNotifications;
        GitOpenFiles mOpenFiles{};

        std::filesystem::path mProject{};
        GitStatus mStatus{};
        eastl::string mProblem{};
        core::u64 mCommandCount{};

        // Looking at the repository.
        std::future<GitStatus> mReader{};
        Clock::time_point mReadStart{};
        Clock::time_point mNextRead{};
        bool mIsReadComplete{ true }; /**< the next one reads what rarely changes too */
        bool mIsPanelVisible{};

        Reading<core::u64, GitInstallation> mInstallation{};
        Reading<HistoryKey, eastl::vector<GitCommit>> mHistory{};
        Reading<eastl::string, eastl::vector<GitFile>> mCommitFiles{};
        Reading<ChangeKey, GitFileChange> mChange{};
        core::u64 mChangeCount{};
    };

}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_GIT_REPOSITORY_HH
