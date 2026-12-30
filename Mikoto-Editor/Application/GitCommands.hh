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

#ifndef MIKOTO_APPLICATION_GIT_COMMANDS_HH
#define MIKOTO_APPLICATION_GIT_COMMANDS_HH

#include <filesystem>
#include <string>

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor {

    // What the Git panel asks of the git program that is installed on this computer. Signing in, Git LFS and the
    // user's own settings work as they do everywhere else because of that. Everything here blocks and belongs on a worker.

    inline constexpr core::cstr kGitDownloadPage{ "https://git-scm.com/downloads" };

    /** Which of the programs are there. */
    struct GitInstallation {
        bool mHasGit{};
        bool mHasLargeFiles{}; /**< Git LFS */
    };

    /** How a command ended. */
    struct GitAnswer {
        bool mIsDone{};
        eastl::string mText{}; /**< what git printed, which says why it didn't work */
    };

    enum class GitState : core::u8 {
        eNoProject,
        eReading,
        eNotInstalled,
        eNoRepository,
        eUnreadable, /**< there is one, but git refuses to work with it */
        eReady,
    };

    enum class GitFileState : core::u8 {
        eChanged,
        eNew,
        eDeleted,
        eConflict, /**< changed on both sides of a merge, until one is chosen */
    };

    /** What stands between a pull with conflicts and its end. */
    enum class GitOperation : core::u8 {
        eNone,
        eMerge,
        eRebase,
    };

    /** Whose version of a file wins a conflict. */
    enum class GitSide : core::u8 {
        eMine,
        eTheirs,
    };

    struct GitFile {
        eastl::string mPath{}; /**< from the repository's folder, with slashes */
        GitFileState mState{};

        auto operator==( const GitFile & ) const -> bool = default;
    };

    struct GitCommit {
        eastl::string mID{};
        eastl::string mParent{}; /**< the first one; empty for the first commit of all */
        eastl::string mTitle{};
        eastl::string mText{}; /**< what follows the title */
        eastl::string mAuthor{};
        eastl::string mEmail{};
        core::i64 mTime{}; /**< in seconds since 1970 */
        bool mIsLocal{};   /**< no server has it */
    };

    /** Where a project's repository stands. */
    struct GitStatus {
        GitState mState{ GitState::eNoProject };
        eastl::string mProblem{}; /**< why it is unreadable */

        std::filesystem::path mProject{};
        std::filesystem::path mRoot{};
        std::filesystem::path mGitFolder{};
        eastl::string mPrefix{}; /**< from the root to the project, with a slash at the end; empty when they are the same */

        eastl::string mCommit{}; /**< empty before the first one */
        eastl::string mBranch{}; /**< empty while an older version is shown */
        eastl::string mUpstream{};
        eastl::string mPreviousBranch{};
        eastl::vector<eastl::string> mBranches{};
        eastl::vector<eastl::string> mRemotes{};

        core::u64 mToPull{};
        core::u64 mToPush{};
        GitOperation mOperation{};
        eastl::vector<GitFile> mFiles{};

        eastl::string mUserName{};
        eastl::string mUserEmail{};
        eastl::optional<std::filesystem::file_time_type> mLastFetch{};

        MKT_NODISCARD auto HasConflicts() const -> bool;
        MKT_NODISCARD auto ShowsOlderVersion() const -> bool;
    };

    /** What a new repository has. */
    struct GitCreation {
        bool mKeepsLargeFiles{ true }; /**< models, textures, sounds and videos go to Git LFS */
        bool mCommits{ true };         /**< everything that is there right away */
    };

    MKT_NODISCARD auto FindGitInstallation() -> GitInstallation;

    /**
     * Reads where a project stands.
     * @param last What was read before; while its commit and branch are the same, what rarely changes is taken from it.
     */
    MKT_NODISCARD auto ReadGitStatus( const std::filesystem::path &project, const GitStatus *last = nullptr ) -> GitStatus;

    /** The newest commits that touch the project. */
    MKT_NODISCARD auto ReadGitHistory( const GitStatus &status, core::u32 count ) -> eastl::vector<GitCommit>;

    MKT_NODISCARD auto ReadGitCommitFiles( const GitStatus &status, const GitCommit &commit ) -> eastl::vector<GitFile>;

    /** A revision that has no files, to compare the first commit with. */
    MKT_NODISCARD auto GetEmptyGitRevision( const GitStatus &status ) -> eastl::string;

    /** A file as it was; nothing when it wasn't there. */
    MKT_NODISCARD auto ReadGitFile( const GitStatus &status, eastl::string_view revision, eastl::string_view path ) -> eastl::optional<std::string>;

    /** The changed lines with some around them, as `git diff` prints them. An empty @p after is what lies on the disk. */
    MKT_NODISCARD auto ReadGitLines( const GitStatus &status, eastl::string_view before, eastl::string_view after, eastl::string_view path ) -> std::string;

    /** Keeps caches, builds and this computer's own files out of a project's repository. Adds only the lines that are missing. */
    auto WriteGitIgnore( const std::filesystem::path &project ) -> void;

    MKT_NODISCARD auto CreateGitRepository( const std::filesystem::path &project, const GitCreation &creation ) -> GitAnswer;

    /** Commits exactly these files; what else is staged stays staged. */
    MKT_NODISCARD auto CommitGitFiles( const GitStatus &status, eastl::span<const eastl::string> paths, eastl::string_view message ) -> GitAnswer;

    MKT_NODISCARD auto FetchGit( const GitStatus &status ) -> GitAnswer;

    /** After conflicts the project's own files stay as they were on this computer, so that the editor can still read them. */
    MKT_NODISCARD auto PullGit( const GitStatus &status ) -> GitAnswer;
    MKT_NODISCARD auto PushGit( const GitStatus &status ) -> GitAnswer;

    /** Sets the server that Pull and Push talk to. */
    MKT_NODISCARD auto ConnectGit( const GitStatus &status, eastl::string_view address ) -> GitAnswer;

    /** The name on the commits, for this project only. */
    MKT_NODISCARD auto SetGitUser( const GitStatus &status, eastl::string_view name, eastl::string_view email ) -> GitAnswer;

    MKT_NODISCARD auto SwitchGitBranch( const GitStatus &status, eastl::string_view branch ) -> GitAnswer;

    /** @param commit Where the branch starts; empty for where the project stands. */
    MKT_NODISCARD auto CreateGitBranch( const GitStatus &status, eastl::string_view branch, eastl::string_view commit ) -> GitAnswer;

    /** Puts the project's files back to a commit without leaving anything behind on a branch. */
    MKT_NODISCARD auto ShowGitCommit( const GitStatus &status, eastl::string_view commit ) -> GitAnswer;

    /** Puts files back to the last commit. What they were goes to the project's trash first. */
    MKT_NODISCARD auto UndoGitChanges( const GitStatus &status, eastl::span<const GitFile> files ) -> GitAnswer;

    /** Ends a file's conflict with one of the versions, or with the file as it lies there when there is no side. */
    MKT_NODISCARD auto SolveGitConflict( const GitStatus &status, eastl::string_view path, eastl::optional<GitSide> side ) -> GitAnswer;

    MKT_NODISCARD auto FinishGitMerge( const GitStatus &status ) -> GitAnswer;

    /** Goes back to before the pull. */
    MKT_NODISCARD auto AbortGitMerge( const GitStatus &status ) -> GitAnswer;

}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_GIT_COMMANDS_HH
