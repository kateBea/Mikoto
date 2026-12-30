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

#include <charconv>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string_view>
#include <system_error>
#include <vector>

#include <SDL3/SDL_stdinc.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/sort.h>
#include <EASTL/utility.h>

#include <Platform/Program.hh>

#include <Application/FileUndo.hh>
#include <Application/GitCommands.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    using Arguments = std::vector<std::string>;

    static constexpr std::string_view kNoRepository{ "not a git repository" };
    static constexpr std::string_view kFirstBranch{ "main" };
    static constexpr std::string_view kFirstCommit{ "First commit" };
    static constexpr std::string_view kDetached{ "(detached)" };

    // Between the parts of a commit and between two commits: characters that no message has.
    static constexpr char kPart{ '\x1f' };
    static constexpr char kEnd{ '\x1e' };
    static constexpr const char *kHistoryFormat{ "--format=%H%x1f%P%x1f%an%x1f%ae%x1f%ct%x1f%s%x1f%b%x1e" };

    // Files of the editor, which it couldn't read with git's conflict marks inside.
    static constexpr std::string_view kDocumentExtension{ ".mkt" };

    static constexpr std::string_view kSecretFile{ ".mikoto/Mcp.toml" };

    // https://git-scm.com/docs/gitignore
    static constexpr eastl::array<std::string_view, 10> kIgnored{
        "# Rebuilt by Mikoto",
        ".cache/",
        "Assets/Scripts/**/bin/",
        "Assets/Scripts/**/obj/",
        "# This computer's",
        ".mikoto/Trash/",
        ".mikoto/Play/",
        ".mikoto/Recordings/",
        ".mikoto/Chats/",
        kSecretFile,
    };

    // https://github.com/git-lfs/git-lfs/blob/main/docs/man/git-lfs-track.adoc
    static constexpr std::string_view kLargeFileFilter{ " filter=lfs diff=lfs merge=lfs -text\n" };
    static constexpr eastl::array<std::string_view, 37> kLargeFiles{
        "png", "jpg", "jpeg", "tga", "bmp", "psd", "tif", "tiff", "webp", "hdr", "exr", "dds", "ktx", "ktx2",
        "fbx", "glb", "bin", "obj", "usd", "usdc", "usdz", "abc", "blend", "vdb",
        "wav", "ogg", "mp3", "flac",
        "mp4", "mkv", "mov", "webm", "avi",
        "ttf", "otf", "pdf", "zip",
    };

    // How a command runs.
    struct GitCall {
        Arguments mArguments{};
        std::string mInput{};
        bool mIsData{}; // The output is read by the editor, not by a person.
    };

    static auto ToText( const std::filesystem::path &path ) -> std::string {
        const auto text{ path.generic_u8string() };
        return { reinterpret_cast<const char *>( text.data() ), text.size() };
    }

    static auto ToPath( const std::string_view text ) -> std::filesystem::path {
        return std::filesystem::path{ std::u8string{ reinterpret_cast<const char8_t *>( text.data() ), text.size() } };
    }

    static auto ToStandard( const eastl::string_view text ) -> std::string {
        return { text.data(), text.size() };
    }

    static auto ToEastl( const std::string_view text ) -> eastl::string {
        return { text.data(), text.size() };
    }

    static auto Trim( std::string_view text ) -> std::string_view {
        static constexpr std::string_view kSpaces{ " \t\r\n" };
        const auto first{ text.find_first_not_of( kSpaces ) };
        return first == std::string_view::npos ? std::string_view{} : text.substr( first, text.find_last_not_of( kSpaces ) - first + 1 );
    }

    // Goes through the parts of a text and calls back for each that isn't empty.
    template<typename Function>
    static auto ForEachPart( std::string_view text, const char separator, Function &&function ) -> void {
        while ( !text.empty() ) {
            const auto end{ text.find( separator ) };

            if ( const auto part{ text.substr( 0, end ) }; !part.empty() ) {
                function( part );
            }

            text.remove_prefix( end == std::string_view::npos ? text.size() : end + 1 );
        }
    }

    // The part up to the separator, which is taken off the text.
    static auto TakePart( std::string_view &text, const char separator ) -> std::string_view {
        const auto end{ text.find( separator ) };
        const auto part{ text.substr( 0, end ) };
        text.remove_prefix( end == std::string_view::npos ? text.size() : end + 1 );
        return part;
    }

    template<typename Number>
    static auto ReadNumber( const std::string_view text ) -> Number {
        Number value{};
        std::from_chars( text.data(), text.data() + text.size(), value );
        return value;
    }

    // Where git is, besides the folders that PATH names: installed while the editor runs, it isn't in the editor's PATH yet.
    static auto GetGitCandidates() -> std::vector<std::string> {
        std::vector<std::string> candidates{ "git" };

#if defined( _WIN32 )
        static constexpr eastl::array<std::pair<const char *, const char *>, 2> kFolders{ {
            { "ProgramFiles", "/Git/cmd/git.exe" },
            { "LOCALAPPDATA", "/Programs/Git/cmd/git.exe" },
        } };

        for ( const auto &[variable, file]: kFolders ) {
            if ( const auto *folder{ SDL_getenv( variable ) } ) {
                candidates.push_back( std::string{ folder } + file );
            }
        }
#endif

        return candidates;
    }

    // Empty while it isn't installed; it is looked for again then.
    static auto GetGitProgram() -> std::string {
        static std::mutex sMutex{};
        static std::string sProgram{};
        const std::lock_guard lock{ sMutex };

        if ( sProgram.empty() ) {
            for ( const auto &candidate: GetGitCandidates() ) {
                if ( platform::RunProgram( { .mArguments = { candidate, "--version" } } ).IsSuccess() ) {
                    sProgram = candidate;
                    break;
                }
            }
        }

        return sProgram;
    }

    static auto RunGit( const std::filesystem::path &folder, GitCall call ) -> platform::ProgramResult {
        const auto program{ GetGitProgram() };

        if ( program.empty() ) {
            return {};
        }

        platform::ProgramCall run{
            .mArguments = { program, "-C", ToText( folder ), "--literal-pathspecs" },
            .mInput = eastl::move( call.mInput ),
            .mVariables = {
                // Nobody sees a question in a terminal. Windows that ask for a password still come up.
                { "GIT_TERMINAL_PROMPT", "0" },
                { "GIT_EDITOR", "true" },
            },
            .mKeepsErrors = !call.mIsData,
        };

        if ( call.mIsData ) {
            // Looking at a repository must not get in the way of the user's own commands.
            run.mVariables.emplace_back( "GIT_OPTIONAL_LOCKS", "0" );
        }

        run.mArguments.insert( run.mArguments.end(), std::make_move_iterator( call.mArguments.begin() ), std::make_move_iterator( call.mArguments.end() ) );
        return platform::RunProgram( run );
    }

    static auto RunGit( const GitStatus &status, GitCall call ) -> platform::ProgramResult {
        return RunGit( status.mRoot, eastl::move( call ) );
    }

    // What a command prints, without the line's end.
    static auto ReadGit( const std::filesystem::path &folder, Arguments arguments ) -> eastl::string {
        const auto result{ RunGit( folder, { .mArguments = std::move( arguments ), .mIsData = true } ) };
        return result.IsSuccess() ? ToEastl( Trim( result.mOutput ) ) : eastl::string{};
    }

    static auto ToAnswer( const platform::ProgramResult &result ) -> GitAnswer {
        return { .mIsDone = result.IsSuccess(), .mText = ToEastl( Trim( result.mOutput ) ) };
    }

    static auto DoGit( const GitStatus &status, Arguments arguments, std::string input = {} ) -> GitAnswer {
        return ToAnswer( RunGit( status, { .mArguments = std::move( arguments ), .mInput = std::move( input ) } ) );
    }

    template<typename Range>
    static auto JoinPaths( const Range &paths ) -> std::string {
        std::string joined{};

        for ( const auto &path: paths ) {
            joined.append( path.data(), path.size() );
            joined += '\0';
        }

        return joined;
    }

    auto GitStatus::HasConflicts() const -> bool {
        return eastl::any_of( mFiles.begin(), mFiles.end(), []( const GitFile &file ) { return file.mState == GitFileState::eConflict; } );
    }

    auto GitStatus::ShowsOlderVersion() const -> bool {
        return mState == GitState::eReady && mBranch.empty() && mOperation == GitOperation::eNone;
    }

    auto FindGitInstallation() -> GitInstallation {
        const auto program{ GetGitProgram() };

        if ( program.empty() ) {
            return {};
        }

        return {
            .mHasGit = true,
            .mHasLargeFiles = platform::RunProgram( { .mArguments = { program, "lfs", "version" } } ).IsSuccess(),
        };
    }

    // X is the staged state and Y the one on the disk, both compared with what comes before them:
    // https://git-scm.com/docs/git-status#_changed_tracked_entries
    static auto GetFileState( const char staged, const char disk ) -> eastl::optional<GitFileState> {
        if ( staged == 'A' ) {
            return disk == 'D' ? eastl::optional<GitFileState>{} : GitFileState::eNew;
        }

        return staged == 'D' || disk == 'D' ? GitFileState::eDeleted : GitFileState::eChanged;
    }

    static auto AddFile( GitStatus &status, const std::string_view path, const GitFileState state ) -> void {
        // The key that lets assistants into this editor is nobody else's business, whatever the project ignores.
        if ( state == GitFileState::eNew && path.ends_with( kSecretFile ) ) {
            return;
        }

        // Taken out of the index but still there: that file comes twice, as deleted and as new.
        if ( !status.mFiles.empty() && state == GitFileState::eNew ) {
            const auto same{ eastl::find_if( status.mFiles.begin(), status.mFiles.end(),
                [path]( const GitFile &file ) { return file.mState == GitFileState::eDeleted && ToStandard( file.mPath ) == path; } ) };

            if ( same != status.mFiles.end() ) {
                same->mState = GitFileState::eChanged;
                return;
            }
        }

        status.mFiles.push_back( { .mPath = ToEastl( path ), .mState = state } );
    }

    // https://git-scm.com/docs/git-status#_porcelain_format_version_2
    static auto ReadStatusEntry( GitStatus &status, std::string_view entry ) -> void {
        static constexpr usize kChangedFields{ 6 };   // Between the state and the path.
        static constexpr usize kConflictFields{ 8 };

        const auto kind{ TakePart( entry, ' ' ) };

        if ( kind == "#" ) {
            const auto name{ TakePart( entry, ' ' ) };

            if ( name == "branch.oid" ) {
                status.mCommit = entry.starts_with( '(' ) ? eastl::string{} : ToEastl( entry );
            }
            else if ( name == "branch.head" ) {
                status.mBranch = entry == kDetached ? eastl::string{} : ToEastl( entry );
            }
            else if ( name == "branch.upstream" ) {
                status.mUpstream = ToEastl( entry );
            }
            else if ( name == "branch.ab" ) {
                status.mToPush = ReadNumber<u64>( TakePart( entry, ' ' ).substr( 1 ) );
                status.mToPull = ReadNumber<u64>( entry.substr( 1 ) );
            }

            return;
        }

        if ( kind == "?" ) {
            AddFile( status, entry, GitFileState::eNew );
            return;
        }

        if ( kind != "1" && kind != "u" ) {
            return;
        }

        const auto states{ TakePart( entry, ' ' ) };

        for ( usize field{}; field < ( kind == "u" ? kConflictFields : kChangedFields ); ++field ) {
            ( void )TakePart( entry, ' ' );
        }

        if ( kind == "u" ) {
            AddFile( status, entry, GitFileState::eConflict );
        }
        else if ( const auto state{ GetFileState( states.front(), states.back() ) } ) {
            AddFile( status, entry, *state );
        }
    }

    static auto ReadBranches( GitStatus &status ) -> void {
        const auto addNew{ [&status]( const std::string_view branch ) -> void {
            if ( auto name{ ToEastl( branch ) }; eastl::find( status.mBranches.begin(), status.mBranches.end(), name ) == status.mBranches.end() ) {
                status.mBranches.push_back( eastl::move( name ) );
            }
        } };

        const auto local{ ReadGit( status.mRoot, { "for-each-ref", "--format=%(refname:lstrip=2)", "refs/heads" } ) };
        ForEachPart( { local.data(), local.size() }, '\n', addNew );

        // One that only the server has shows without the server's name; git makes a local one of it once it is picked.
        const auto remote{ ReadGit( status.mRoot, { "for-each-ref", "--format=%(refname:lstrip=3)", "refs/remotes" } ) };
        ForEachPart( { remote.data(), remote.size() }, '\n', [&addNew]( const std::string_view branch ) -> void {
            if ( branch != "HEAD" ) {
                addNew( branch );
            }
        } );

        const auto remotes{ ReadGit( status.mRoot, { "remote" } ) };
        ForEachPart( { remotes.data(), remotes.size() }, '\n', [&status]( const std::string_view name ) -> void {
            status.mRemotes.push_back( ToEastl( name ) );
        } );
    }

    static auto CountUnpushed( const GitStatus &status ) -> u64 {
        const auto count{ ReadGit( status.mRoot, { "rev-list", "--count", "HEAD", "--not", "--remotes" } ) };
        return ReadNumber<u64>( { count.data(), count.size() } );
    }

    auto ReadGitStatus( const std::filesystem::path &project, const GitStatus *last ) -> GitStatus {
        GitStatus status{ .mProject = project };

        if ( GetGitProgram().empty() ) {
            status.mState = GitState::eNotInstalled;
            return status;
        }

        // In English, to tell a folder without a repository from one that git refuses.
        const auto places{ platform::RunProgram( {
            .mArguments = { GetGitProgram(), "-C", ToText( project ), "rev-parse", "--show-toplevel", "--absolute-git-dir", "--show-prefix" },
            .mVariables = { { "LC_ALL", "C" } },
        } ) };

        if ( !places.IsSuccess() ) {
            const bool isMissing{ places.mOutput.find( kNoRepository ) != std::string::npos };
            status.mState = isMissing ? GitState::eNoRepository : GitState::eUnreadable;
            status.mProblem = isMissing ? eastl::string{} : ToEastl( Trim( places.mOutput ) );
            return status;
        }

        std::string_view lines{ places.mOutput };
        status.mRoot = ToPath( Trim( TakePart( lines, '\n' ) ) );
        status.mGitFolder = ToPath( Trim( TakePart( lines, '\n' ) ) );
        status.mPrefix = ToEastl( Trim( TakePart( lines, '\n' ) ) );

        const auto list{ RunGit( project, {
            .mArguments = { "status", "--porcelain=v2", "--branch", "-z", "--untracked-files=all", "--no-renames", "--", "." },
            .mIsData = true,
        } ) };

        if ( !list.IsSuccess() ) {
            status.mState = GitState::eUnreadable;
            return status;
        }

        ForEachPart( list.mOutput, '\0', [&status]( const std::string_view entry ) { ReadStatusEntry( status, entry ); } );
        eastl::sort( status.mFiles.begin(), status.mFiles.end(), []( const GitFile &left, const GitFile &right ) {
            const bool isLeftFirst{ left.mState == GitFileState::eConflict };
            const bool isRightFirst{ right.mState == GitFileState::eConflict };
            return isLeftFirst != isRightFirst ? isLeftFirst : left.mPath < right.mPath;
        } );

        std::error_code error{};

        if ( std::filesystem::exists( status.mGitFolder / "MERGE_HEAD", error ) ) {
            status.mOperation = GitOperation::eMerge;
        }
        else if ( std::filesystem::exists( status.mGitFolder / "rebase-merge", error ) || std::filesystem::exists( status.mGitFolder / "rebase-apply", error ) ) {
            status.mOperation = GitOperation::eRebase;
        }

        if ( const auto fetched{ std::filesystem::last_write_time( status.mGitFolder / "FETCH_HEAD", error ) }; !error ) {
            status.mLastFetch = fetched;
        }

        if ( last && last->mState == GitState::eReady && last->mCommit == status.mCommit && last->mBranch == status.mBranch ) {
            status.mBranches = last->mBranches;
            status.mRemotes = last->mRemotes;
            status.mUserName = last->mUserName;
            status.mUserEmail = last->mUserEmail;
            status.mPreviousBranch = last->mPreviousBranch;
        }
        else {
            ReadBranches( status );
            status.mUserName = ReadGit( project, { "config", "user.name" } );
            status.mUserEmail = ReadGit( project, { "config", "user.email" } );

            if ( status.mBranch.empty() ) {
                const auto previous{ ReadGit( project, { "rev-parse", "--abbrev-ref", "@{-1}" } ) };
                const bool isBranch{ eastl::find( status.mBranches.begin(), status.mBranches.end(), previous ) != status.mBranches.end() };
                status.mPreviousBranch = isBranch || status.mBranches.empty() ? previous : status.mBranches.front();
            }
        }

        if ( status.mUpstream.empty() && !status.mRemotes.empty() && !status.mCommit.empty() ) {
            status.mToPush = CountUnpushed( status );
        }

        status.mState = GitState::eReady;
        return status;
    }

    auto ReadGitHistory( const GitStatus &status, const u32 count ) -> eastl::vector<GitCommit> {
        if ( status.mCommit.empty() ) {
            return {};
        }

        Arguments arguments{ "log", kHistoryFormat, "-n", std::to_string( count ), "HEAD" };

        if ( !status.mPrefix.empty() ) {
            arguments.insert( arguments.end(), { "--", ToStandard( status.mPrefix ) } );
        }

        const auto log{ RunGit( status, { .mArguments = eastl::move( arguments ), .mIsData = true } ) };
        const auto local{ status.mRemotes.empty() ? eastl::string{}
                                                  : ReadGit( status.mRoot, { "rev-list", "-n", std::to_string( count ), "HEAD", "--not", "--remotes" } ) };
        eastl::vector<GitCommit> commits{};

        ForEachPart( log.mOutput, kEnd, [&commits, &local]( std::string_view entry ) -> void {
            GitCommit commit{ .mID = ToEastl( Trim( TakePart( entry, kPart ) ) ) };

            if ( commit.mID.empty() ) {
                return;
            }

            auto parents{ TakePart( entry, kPart ) };
            commit.mParent = ToEastl( TakePart( parents, ' ' ) );
            commit.mAuthor = ToEastl( TakePart( entry, kPart ) );
            commit.mEmail = ToEastl( TakePart( entry, kPart ) );
            commit.mTime = ReadNumber<i64>( TakePart( entry, kPart ) );
            commit.mTitle = ToEastl( TakePart( entry, kPart ) );
            commit.mText = ToEastl( Trim( entry ) );
            commit.mIsLocal = local.find( commit.mID ) != eastl::string::npos;
            commits.push_back( eastl::move( commit ) );
        } );

        return commits;
    }

    auto GetEmptyGitRevision( const GitStatus &status ) -> eastl::string {
        return ReadGit( status.mRoot, { "hash-object", "-t", "tree", "--stdin" } );
    }

    auto ReadGitCommitFiles( const GitStatus &status, const GitCommit &commit ) -> eastl::vector<GitFile> {
        const auto before{ commit.mParent.empty() ? GetEmptyGitRevision( status ) : commit.mParent };
        const auto list{ RunGit( status, {
            .mArguments = { "diff", "--name-status", "--no-renames", "-z", ToStandard( before ), ToStandard( commit.mID ), "--", status.mPrefix.empty() ? "." : ToStandard( status.mPrefix ) },
            .mIsData = true,
        } ) };

        eastl::vector<GitFile> files{};
        std::string_view entries{ list.mOutput };

        while ( !entries.empty() ) {
            const auto state{ TakePart( entries, '\0' ) };
            const auto path{ TakePart( entries, '\0' ) };
            files.push_back( {
                .mPath = ToEastl( path ),
                .mState = state == "A" ? GitFileState::eNew : state == "D" ? GitFileState::eDeleted : GitFileState::eChanged,
            } );
        }

        return files;
    }

    auto ReadGitFile( const GitStatus &status, const eastl::string_view revision, const eastl::string_view path ) -> eastl::optional<std::string> {
        // With the filters, a file from Git LFS comes as itself and not as the note that stands in for it.
        auto file{ RunGit( status, {
            .mArguments = { "cat-file", "--filters", ToStandard( revision ) + ":" + ToStandard( path ) },
            .mIsData = true,
        } ) };

        return file.IsSuccess() ? eastl::optional<std::string>{ eastl::move( file.mOutput ) } : eastl::nullopt;
    }

    auto ReadGitLines( const GitStatus &status, const eastl::string_view before, const eastl::string_view after, const eastl::string_view path ) -> std::string {
        Arguments arguments{ "diff", "--no-color", "--no-ext-diff", "--no-textconv", "--no-renames", ToStandard( before ) };

        if ( !after.empty() ) {
            arguments.push_back( ToStandard( after ) );
        }

        arguments.insert( arguments.end(), { "--", ToStandard( path ) } );
        return RunGit( status, { .mArguments = eastl::move( arguments ), .mIsData = true } ).mOutput;
    }

    auto WriteGitIgnore( const std::filesystem::path &project ) -> void {
        const auto path{ project / ".gitignore" };
        std::string text{};

        {
            std::ifstream file{ path, std::ios::binary };
            text.assign( std::istreambuf_iterator<char>{ file }, {} );
        }

        const auto hasLine{ [&text]( const std::string_view wanted ) -> bool {
            bool isFound{};
            ForEachPart( text, '\n', [&]( const std::string_view line ) { isFound |= Trim( line ) == wanted; } );
            return isFound;
        } };

        std::string added{};

        for ( const auto line: kIgnored ) {
            if ( !hasLine( line ) ) {
                added += std::string{ line } + '\n';
            }
        }

        if ( added.empty() ) {
            return;
        }

        if ( !text.empty() && text.back() != '\n' ) {
            added.insert( added.begin(), '\n' );
        }

        std::ofstream{ path, std::ios::binary | std::ios::app } << added;
    }

    static auto WriteLargeFileRules( const std::filesystem::path &project ) -> void {
        const auto path{ project / ".gitattributes" };

        if ( std::filesystem::exists( path ) ) {
            return;
        }

        std::ofstream file{ path, std::ios::binary };

        for ( const auto extension: kLargeFiles ) {
            // The same files have their endings in capitals as well.
            file << "*.";

            for ( const auto letter: extension ) {
                if ( letter >= 'a' && letter <= 'z' ) {
                    file << '[' << letter << static_cast<char>( letter - 'a' + 'A' ) << ']';
                }
                else {
                    file << letter;
                }
            }

            file << kLargeFileFilter;
        }
    }

    auto CreateGitRepository( const std::filesystem::path &project, const GitCreation &creation ) -> GitAnswer {
        // The user's own name for first branches counts.
        Arguments arguments{ "init", "-q" };

        if ( ReadGit( project, { "config", "init.defaultBranch" } ).empty() ) {
            arguments.insert( arguments.begin(), { "-c", "init.defaultBranch=" + std::string{ kFirstBranch } } );
        }

        if ( auto answer{ ToAnswer( RunGit( project, { .mArguments = eastl::move( arguments ) } ) ) }; !answer.mIsDone ) {
            return answer;
        }

        WriteGitIgnore( project );

        if ( creation.mKeepsLargeFiles ) {
            if ( auto answer{ ToAnswer( RunGit( project, { .mArguments = { "lfs", "install", "--local" } } ) ) }; !answer.mIsDone ) {
                return answer;
            }

            WriteLargeFileRules( project );
        }

        // Without a name there can't be a commit; the panel asks for it then.
        const bool hasUser{ !ReadGit( project, { "config", "user.name" } ).empty() && !ReadGit( project, { "config", "user.email" } ).empty() };

        if ( !creation.mCommits || !hasUser ) {
            return { .mIsDone = true };
        }

        if ( auto answer{ ToAnswer( RunGit( project, { .mArguments = { "add", "-A" } } ) ) }; !answer.mIsDone ) {
            return answer;
        }

        return ToAnswer( RunGit( project, { .mArguments = { "commit", "-q", "-m", std::string{ kFirstCommit } } } ) );
    }

    // Unlike `git add` it doesn't mind files that are gone already.
    static auto StageFiles( const GitStatus &status, const std::string &paths ) -> GitAnswer {
        return DoGit( status, { "update-index", "--add", "--remove", "-z", "--stdin" }, paths );
    }

    auto CommitGitFiles( const GitStatus &status, const eastl::span<const eastl::string> paths, const eastl::string_view message ) -> GitAnswer {
        const auto list{ JoinPaths( paths ) };

        if ( auto answer{ StageFiles( status, list ) }; !answer.mIsDone ) {
            return answer;
        }

        // A merge is committed as a whole.
        if ( status.mOperation == GitOperation::eMerge ) {
            return DoGit( status, { "commit", "-q", "-m", ToStandard( message ) } );
        }

        return DoGit( status, { "commit", "-q", "--only", "-m", ToStandard( message ), "--pathspec-from-file=-", "--pathspec-file-nul" }, list );
    }

    auto FetchGit( const GitStatus &status ) -> GitAnswer {
        return DoGit( status, { "fetch", "-q", "--all", "--prune" } );
    }

    // While a rebase runs, git's own words for the two sides are the other way around:
    // https://git-scm.com/docs/git-checkout#Documentation/git-checkout.txt---theirs
    static auto GetSideArgument( const GitOperation operation, const GitSide side ) -> std::string {
        return ( side == GitSide::eMine ) == ( operation != GitOperation::eRebase ) ? "--ours" : "--theirs";
    }

    static auto KeepDocumentsReadable( const GitStatus &now ) -> void {
        for ( const auto &file: now.mFiles ) {
            if ( file.mState == GitFileState::eConflict && ToStandard( file.mPath ).find( kDocumentExtension ) != std::string::npos ) {
                ( void )DoGit( now, { "checkout", GetSideArgument( now.mOperation, GitSide::eMine ), "--", ToStandard( file.mPath ) } );
            }
        }
    }

    auto PullGit( const GitStatus &status ) -> GitAnswer {
        Arguments arguments{ "pull", "-q", "--no-edit" };

        // Without the user's own choice git asks for one as soon as both sides have commits.
        if ( ReadGit( status.mRoot, { "config", "pull.rebase" } ).empty() && ReadGit( status.mRoot, { "config", "pull.ff" } ).empty() ) {
            arguments.emplace_back( "--no-rebase" );
        }

        if ( status.mUpstream.empty() && !status.mRemotes.empty() ) {
            arguments.insert( arguments.end(), { ToStandard( status.mRemotes.front() ), ToStandard( status.mBranch ) } );
        }

        auto answer{ DoGit( status, eastl::move( arguments ) ) };

        // With conflicts it isn't over, but nothing went wrong either: the status says what is left to decide.
        if ( !answer.mIsDone ) {
            const auto now{ ReadGitStatus( status.mProject, &status ) };
            KeepDocumentsReadable( now );
            answer.mIsDone = now.HasConflicts() && !status.HasConflicts();
        }

        return answer;
    }

    auto PushGit( const GitStatus &status ) -> GitAnswer {
        if ( !status.mUpstream.empty() || status.mRemotes.empty() ) {
            return DoGit( status, { "push", "-q" } );
        }

        return DoGit( status, { "push", "-q", "-u", ToStandard( status.mRemotes.front() ), "HEAD" } );
    }

    auto ConnectGit( const GitStatus &status, const eastl::string_view address ) -> GitAnswer {
        if ( auto answer{ DoGit( status, { "remote", "add", "origin", ToStandard( address ) } ) }; !answer.mIsDone ) {
            return answer;
        }

        // An address that doesn't answer is taken back, so that another one can be tried.
        auto answer{ DoGit( status, { "fetch", "-q", "origin" } ) };

        if ( !answer.mIsDone ) {
            ( void )DoGit( status, { "remote", "remove", "origin" } );
        }

        return answer;
    }

    auto SetGitUser( const GitStatus &status, const eastl::string_view name, const eastl::string_view email ) -> GitAnswer {
        if ( auto answer{ DoGit( status, { "config", "user.name", ToStandard( name ) } ) }; !answer.mIsDone ) {
            return answer;
        }

        return DoGit( status, { "config", "user.email", ToStandard( email ) } );
    }

    auto SwitchGitBranch( const GitStatus &status, const eastl::string_view branch ) -> GitAnswer {
        return DoGit( status, { "switch", "-q", ToStandard( branch ) } );
    }

    auto CreateGitBranch( const GitStatus &status, const eastl::string_view branch, const eastl::string_view commit ) -> GitAnswer {
        Arguments arguments{ "switch", "-q", "--no-track", "-c", ToStandard( branch ) };

        if ( !commit.empty() ) {
            arguments.push_back( ToStandard( commit ) );
        }

        return DoGit( status, eastl::move( arguments ) );
    }

    auto ShowGitCommit( const GitStatus &status, const eastl::string_view commit ) -> GitAnswer {
        return DoGit( status, { "switch", "-q", "--detach", ToStandard( commit ) } );
    }

    auto UndoGitChanges( const GitStatus &status, const eastl::span<const GitFile> files ) -> GitAnswer {
        std::vector<eastl::string> added{};
        std::vector<eastl::string> known{};

        // Everything is in the trash before git touches the first file.
        for ( const auto &file: files ) {
            const auto path{ status.mRoot / ToPath( ToStandard( file.mPath ) ) };
            const bool isNew{ file.mState == GitFileState::eNew };

            if ( file.mState != GitFileState::eDeleted && std::filesystem::exists( path ) ) {
                const auto trash{ MakeTrashPath( status.mProject, path ) };

                if ( isNew ) {
                    MoveItem( path, trash );
                }
                else {
                    std::filesystem::create_directories( trash.parent_path() );
                    std::filesystem::copy_file( path, trash );
                }
            }

            ( isNew ? added : known ).push_back( file.mPath );
        }

        if ( !added.empty() ) {
            // Only those that were staged are known to git.
            if ( auto answer{ DoGit( status, { "update-index", "--force-remove", "-z", "--stdin" }, JoinPaths( added ) ) }; !answer.mIsDone ) {
                return answer;
            }
        }

        if ( known.empty() ) {
            return { .mIsDone = true };
        }

        return DoGit( status, { "restore", "--source=HEAD", "--staged", "--worktree", "--pathspec-from-file=-", "--pathspec-file-nul" }, JoinPaths( known ) );
    }

    auto SolveGitConflict( const GitStatus &status, const eastl::string_view path, const eastl::optional<GitSide> side ) -> GitAnswer {
        const auto file{ ToStandard( path ) };

        // That side has deleted the file when there is nothing to check out.
        if ( side && !DoGit( status, { "checkout", GetSideArgument( status.mOperation, *side ), "--", file } ).mIsDone ) {
            return DoGit( status, { "rm", "-q", "-f", "--", file } );
        }

        return StageFiles( status, file + '\0' );
    }

    auto FinishGitMerge( const GitStatus &status ) -> GitAnswer {
        return status.mOperation == GitOperation::eRebase ? DoGit( status, { "rebase", "--continue" } ) : DoGit( status, { "commit", "-q", "--no-edit", "--cleanup=strip" } );
    }

    auto AbortGitMerge( const GitStatus &status ) -> GitAnswer {
        return DoGit( status, { status.mOperation == GitOperation::eRebase ? "rebase" : "merge", "--abort" } );
    }

}// namespace mikoto::editor
