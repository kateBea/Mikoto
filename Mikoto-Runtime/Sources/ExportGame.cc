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
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

#include <Core/Exception.hh>
#include <Core/Types.hh>

#include <Filesystem/Archive.hh>
#include <Filesystem/CacheDirectories.hh>
#include <Filesystem/FileSystem.hh>

#include <Project/ExportCheck.hh>

#include <Renderer/Core/GameShaders.hh>
#include <Renderer/Core/ShaderLibrary.hh>

#include <Scripting/Behaviour/ProjectScripts.hh>

#include <Shaders/ShaderCompiler.hh>

#include <Application/AndroidKey.hh>
#include <Application/AndroidPackage.hh>
#include <Application/ExportGame.hh>
#include <Application/GameIcon.hh>
#include <Application/GamePack.hh>
#include <Application/PackageGame.hh>
#include <Application/WindowsProgram.hh>

namespace mikoto::runtime {

    namespace fs = std::filesystem;
    using namespace core;
    using project::ExportIssueKind;
    using project::ExportKind;
    using project::ExportStep;
    using project::ExportSystem;

    static constexpr core::cstr kGameFolder{ "Game" };
    static constexpr core::cstr kIconFile{ "icon.png" };
    static constexpr core::cstr kUnfinishedExtension{ ".unfinished" };
    static constexpr u64 kProgressUnit{ 1024 * 1024 };

    static auto ToText( const fs::path &path ) -> eastl::string {
        const auto text{ path.generic_u8string() };
        return { reinterpret_cast<const char *>( text.data() ), text.size() };
    }

    static auto FromText( const eastl::string &text ) -> fs::path {
        return fs::u8path( text.begin(), text.end() );
    }

    // ---------------------------------------------------------------- What is wrong

    static auto DescribeIssue( const project::ExportIssue &issue ) -> eastl::string {
        const auto file{ ToText( issue.mFile.GetPathTyped<fs::path>() ) };
        const auto user{ ToText( issue.mUser.GetPathTyped<fs::path>().filename() ) };

        switch ( issue.mKind ) {
            case ExportIssueKind::eNoFirstScene:
                return file.empty() ? "The game has no first scene. Save a scene in the editor first." : string::Format( "The first scene isn't in the project: {}", file );
            case ExportIssueKind::eUnreadableFile:
                return string::Format( "{} can't be read: {}", file, issue.mDetail );
            case ExportIssueKind::eOutsideFile:
                return string::Format( "{} isn't in the project, and {} uses it. Import it first.", file, user );
            case ExportIssueKind::eUnbuiltScripts:
                return "The C# scripts aren't built. Open the project in the editor once, or build them there.";
            case ExportIssueKind::eBrokenScript:
                return string::Format( "A script doesn't compile:\n{}", issue.mDetail );
            case ExportIssueKind::eNeededFile:
            case ExportIssueKind::eMissingFile:
                return string::Format( "{} is missing, and {} uses it.", file, user );
            case ExportIssueKind::eNativeScripts:
                return string::Format( "The C++ scripts won't run on {}: they are compiled for this system only.", issue.mDetail );
            case ExportIssueKind::eManagedScripts:
                return string::Format( "The C# scripts won't run on {}: there is no .NET in the game. Luau scripts run everywhere.", issue.mDetail );
            case ExportIssueKind::eUnusedScene:
                return string::Format( "No scene or script opens {}.", file );
        }

        return file;
    }

    static auto Check( const project::Project &project, const project::ExportCheckInput &input, const project::ExportListener &listener ) -> void {
        const auto report{ project::CheckExport( input ) };
        eastl::string errors{};

        for ( const auto &issue: report.mIssues ) {
            const auto text{ DescribeIssue( issue ) };

            if ( issue.IsError() ) {
                errors += errors.empty() ? text : "\n" + text;
            }
            else {
                std::cout << text.c_str() << '\n';
            }
        }

        if ( !errors.empty() ) {
            MKT_THROW_RUNTIME_ERROR( errors );
        }

        listener( { .mStep = ExportStep::eScripts, .mDone = report.mScriptCount, .mTotal = report.mScriptCount } );
    }

    // ---------------------------------------------------------------- Folders

    // Whether it is a game that this made, so that a new one may replace it.
    static auto IsGame( const fs::path &folder ) -> bool {
        return fs::is_regular_file( folder / "game.yaml" ) && fs::is_directory( folder / "Resources" ) && fs::is_directory( folder / kGameFolder );
    }

    // A folder for a new game; one that was stopped halfway makes room.
    static auto StartFolder( const fs::path &folder ) -> void {
        const auto mark{ folder / "unfinished" };

        if ( fs::exists( folder ) && !fs::is_empty( folder ) ) {
            if ( !fs::is_regular_file( mark ) ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "{} has other files in it.", ToText( folder ) ) );
            }

            fs::remove_all( folder );
        }

        fs::create_directories( folder );
        std::ofstream{ mark } << "Mikoto was making a game here. The folder can go.\n";
    }

    static auto FinishFolder( const fs::path &folder, const fs::path &finished ) -> void {
        if ( fs::exists( finished ) ) {
            if ( !fs::is_empty( finished ) && !IsGame( finished ) ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "{} has other files in it.", ToText( finished ) ) );
            }

            std::error_code error{};
            fs::remove_all( finished, error );

            if ( error ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "{} can't be replaced. Maybe the game still runs.", ToText( finished ) ) );
            }
        }

        fs::rename( folder, finished );
        fs::remove( finished / "unfinished" );
    }

    static auto GetSize( const fs::path &folder ) -> u64 {
        u64 size{};

        for ( const auto &entry: fs::recursive_directory_iterator{ folder } ) {
            size += entry.is_regular_file() ? entry.file_size() : 0;
        }

        return size;
    }

    // ---------------------------------------------------------------- For one system

    // Files that desktops of Linux show as a program. One in a folder can't name its icon or its program by where they
    // are, so the script puts one with the right places into the menu.
    // https://specifications.freedesktop.org/desktop-entry-spec/latest/
    static auto WriteDesktopFiles( const fs::path &folder, const eastl::string &name, const eastl::string &program, const bool hasIcon ) -> void {
        // The name as it is shown, and as the script has to write it.
        eastl::string shown{};
        eastl::string written{};

        for ( const auto character: name ) {
            if ( character == '\n' || character == '\r' || character == '\\' ) {
                continue;
            }

            shown += character;
            written += character == '$' || character == '`' ? "\\" : "";
            written += character;
        }

        // The name of the program has none of the characters that mean something here ( project::MakeProgramName ).
        static constexpr core::cstr kEntry{ R"desktop([Desktop Entry]
Type=Application
Name={}
Exec=sh -c "exec \\"\\$(dirname \\"\\$1\\")/\\$2\\"" sh %k "{}"
Terminal=false
Categories=Game;
)desktop" };
        static constexpr core::cstr kScript{ R"script(#!/bin/sh
# Puts the game into the menu of the desktop. Run it again after moving the folder.
set -e
here=$(cd "$(dirname "$0")" && pwd)
menu="${{XDG_DATA_HOME:-$HOME/.local/share}}/applications"
mkdir -p "$menu"
cat > "$menu/{0}.desktop" <<END
[Desktop Entry]
Type=Application
Name={1}
Exec="$here/{0}"
Path=$here
{2}Terminal=false
Categories=Game;
END
echo "{0} is in the menu now."
)script" };

        const auto entry{ string::Format( fmt::runtime( kEntry ), shown, program ) };
        std::ofstream{ folder / FromText( program + ".desktop" ), std::ios::binary } << entry.c_str();

        const auto script{ string::Format( fmt::runtime( kScript ), program, written, hasIcon ? "Icon=$here/icon.png\n" : "" ) };
        const auto file{ folder / "add-to-menu.sh" };
        std::ofstream{ file, std::ios::binary } << script.c_str();

        std::error_code error{};
        fs::permissions( file, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec, fs::perm_options::add, error );
    }

    // ---------------------------------------------------------------- For phones

    // Where AndroidStart.cc looks for the game.
    static constexpr core::cstr kPackInPackage{ "assets/game.pack" };
    static constexpr core::cstr kLibrariesInPackage{ "lib/arm64-v8a/" };
    static constexpr core::cstr kClassesFile{ "classes.dex" };

    static auto LoadPhoneKey( const filesystem::Path &file ) -> AndroidKey {
        if ( file.IsEmpty() ) {
            return AndroidKey::GetTestKey( filesystem::GetSettingsDirectory() );
        }

        // A command line can be read by others on the computer.
        const auto *password{ std::getenv( kAndroidPasswordVariable ) };

        if ( !password ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "The game is signed with {}, and its password isn't in {}.", file.GetPath(), kAndroidPasswordVariable ) );
        }

        return AndroidKey::Load( file.GetPathTyped<fs::path>(), password );
    }

    // What starts on the phone, and what it loads.
    static auto CollectPhonePrograms( const project::ExportPlayer &player ) -> std::vector<AndroidPackageFile> {
        const auto folder{ player.mProgram.parent_path() };
        std::vector<AndroidPackageFile> files{ { .mName = kClassesFile, .mFile = folder / kClassesFile } };

        if ( !fs::is_regular_file( folder / kClassesFile ) ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "The player for Android isn't complete: {} is missing. Build it again.", ToText( folder / kClassesFile ) ) );
        }

        for ( const auto &entry: fs::directory_iterator{ folder } ) {
            if ( entry.is_regular_file() && entry.path().extension() == ".so" ) {
                files.push_back( { .mName = kLibrariesInPackage + entry.path().filename().string(), .mFile = entry.path() } );
            }
        }

        // The same files give the same package.
        std::ranges::sort( files, {}, &AndroidPackageFile::mName );
        return files;
    }

    class GameExporter {
    public:
        GameExporter( const project::Project &project, const ExportRequest &request, const project::ExportListener &listener )
            : mProject{ project },
              mSettings{ project.GetExportSettings() },
              mRequest{ request },
              mListener{ listener },
              mName{ project::GetExportName( project ) },
              mProgram{ project::MakeProgramName( mName ) },
              mFolder{ request.mFolder.empty() ? project::GetExportFolder( project ).GetPathTyped<fs::path>() : request.mFolder } {
        }

        auto Run() -> void {
            CollectSystems();
            CheckProject();
            PreparePhone();

            if ( !mSettings.mIcon.IsEmpty() ) {
                mIcon = ReadIcon( mSettings.mIcon.GetPathTyped<fs::path>() );
            }

            for ( const auto &[system, player]: mTargets ) {
                StartFolder( GetFolder( system ) );
            }

            StageFiles();

            for ( const auto &target: mTargets ) {
                CopyShaders( target );
            }

            for ( const auto &target: mTargets ) {
                Finish( target );
            }
        }

    private:
        struct Target {
            ExportSystem mSystem{};
            project::ExportPlayer mPlayer{};
        };

    private:
        auto GetFolder( const ExportSystem system ) const -> fs::path {
            return mFolder / FromText( project::GetExportFileName( mProject, system ) + kUnfinishedExtension );
        }

        auto CollectSystems() -> void {
            for ( u32 index{}; index < project::kExportSystemCount; ++index ) {
                const auto system{ static_cast<ExportSystem>( index ) };
                const bool isWanted{ mRequest.mSystems.empty() ? mSettings.IsFor( system ) : eastl::find( mRequest.mSystems.begin(), mRequest.mSystems.end(), system ) != mRequest.mSystems.end() };

                if ( !isWanted ) {
                    continue;
                }

                const bool isHost{ system == project::GetHostSystem() };
                auto player{ isHost ? mRequest.mPlayer : project::FindExportPlayer( mRequest.mPlayerFolders[index], system ) };

                if ( !player.IsValid() ) {
                    player = project::FindNearPlayer( mRequest.mPlayer, system );
                }

                if ( !player.IsValid() ) {
                    MKT_THROW_RUNTIME_ERROR( string::Format( "A game for {0} needs a finished player of Mikoto for {0}. Unpack the release for it and say where: --player {1}=FOLDER", project::GetExportSystemTitle( system ),
                        project::GetExportSystemName( system ) ) );
                }

                if ( !isHost && !project::IsSameEngine( mRequest.mPlayer.mResources, player.mResources ) ) {
                    std::cout << "The player for " << project::GetExportSystemTitle( system ) << " belongs to another version of Mikoto. The game may look or work differently there.\n";
                }

                mTargets.push_back( { .mSystem = system, .mPlayer = eastl::move( player ) } );
            }

            if ( mTargets.empty() ) {
                MKT_THROW_RUNTIME_ERROR( "No system is chosen to export for." );
            }
        }

        auto CheckProject() -> void {
            mListener( { .mStep = ExportStep::eScripts } );

            // Nothing may be built here, but the check has to know where the scripts are.
            const auto folder{ mProject.GetLocation().GetPathTyped<fs::path>().parent_path() };
            scripting::ProjectScripts::SetProject( filesystem::Path{ folder }, mProject.GetAssetsDirectory(), mProject.GetCacheDirectory() );

            auto input{ project::ExportCheckInput::Make( mProject ) };
            input.mFolder = filesystem::Path{ mFolder };

            for ( u32 index{}; index < project::kExportSystemCount; ++index ) {
                const auto system{ static_cast<ExportSystem>( index ) };
                input.mSettings.SetFor( system, IsFor( system ) );
            }

            Check( mProject, input, mListener );
        }

        MKT_NODISCARD auto IsFor( const ExportSystem system ) const -> bool {
            return eastl::any_of( mTargets.begin(), mTargets.end(), [system]( const Target &target ) { return target.mSystem == system; } );
        }

        // What could go wrong with it is known before the long work starts.
        auto PreparePhone() -> void {
            if ( !IsFor( ExportSystem::eAndroid ) ) {
                return;
            }

            if ( mSettings.mKind == ExportKind::eServer ) {
                MKT_THROW_RUNTIME_ERROR( "Phones run no servers. Export a game for Android." );
            }

            mPhoneId = mSettings.mAndroidId.empty() ? project::MakeAndroidId( mName ) : mSettings.mAndroidId;

            if ( !project::IsAndroidId( mPhoneId ) ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "{} isn't an ID that Android takes. It is like com.studio.game: words of letters and digits with points between them.", mPhoneId ) );
            }

            mPhoneKey = LoadPhoneKey( mSettings.mAndroidKey );
        }

        // Made once, then copied: a game's files are the same for every computer. Phones read other textures.
        auto StageFiles() -> void {
            GameDescription description{
                .mFirstScene = project::GetFirstScene( mProject ).GetPathTyped<fs::path>(),
                .mName = mName,
                .mTextureQuality = mSettings.mTextureQuality,
                .mLeftOut = { fs::weakly_canonical( mFolder ) },
            };

            for ( const auto &scene: mSettings.mLeftOut ) {
                const auto file{ fs::weakly_canonical( scene.GetPathTyped<fs::path>() ) };
                description.mLeftOut.push_back( file );

                // What was made for it: cells of a large world, and where characters can go.
                for ( const auto *made: { ".cells", ".navigation" } ) {
                    description.mLeftOut.push_back( fs::path{ file } += made );
                }
            }

            fs::path finished{};

            for ( const auto &[system, player]: mTargets ) {
                const auto folder{ GetFolder( system ) };

                if ( system == ExportSystem::eAndroid ) {
                    description.mTextureBlocks = asset::TextureBlocks::ePhone;
                    StageGame( mProject, description, folder, mListener );
                }
                else if ( finished.empty() ) {
                    StageGame( mProject, description, folder, mListener );
                    finished = folder;
                }
                else {
                    fs::copy( finished / kGameFolder, folder / kGameFolder, fs::copy_options::recursive );
                }
            }
        }

        // A phone has no shader compiler, so its game brings all of them.
        auto WritePhoneShaders( const fs::path &folder ) -> void {
            std::vector<fs::path> found{};
            const auto cache{ mProject.GetCacheDirectory().GetPathTyped<fs::path>() };

            for ( auto it{ fs::recursive_directory_iterator{ mProject.GetAssetsDirectory().GetPathTyped<fs::path>() } }; it != fs::recursive_directory_iterator{}; ++it ) {
                if ( it->is_directory() && project::IsLeftBehind( it->path(), cache ) ) {
                    it.disable_recursion_pending();
                }
                else if ( it->is_regular_file() && it->path().extension() == ".slang" ) {
                    found.push_back( it->path() );
                }
            }

            std::ranges::sort( found );
            eastl::vector<filesystem::Path> files{};

            for ( const auto &file: found ) {
                files.emplace_back( file );
            }

            // They are known by their places in the project, which are the same in the game.
            filesystem::CacheDirectories::SetProject( mProject.GetLocation().GetDirectory(), mProject.GetCacheDirectory() );
            shaders::ShaderCompiler compiler{ shaders::MakeEngineCompilerDescription() };
            compiler.Initialize();

            const auto problems{ renderer::WriteGameShaders( renderer::rhi::GraphicsAPI::eOpenGLES, compiler, files, folder, [this]( const u32 done, const u32 total ) {
                mListener( { .mStep = ExportStep::eShaders, .mDone = done, .mTotal = total } );
            } ) };
            compiler.Shutdown();

            for ( const auto &[file, message]: problems ) {
                std::cout << "The game for phones does without " << ToText( file.GetPathTyped<fs::path>().filename() ).c_str() << ": " << message.c_str() << '\n';
            }
        }

        auto CopyShaders( const Target &target ) -> void {
            using renderer::rhi::GraphicsAPI;

            if ( target.mSystem == ExportSystem::eAndroid ) {
                StageEngineFiles( target.mPlayer, GetFolder( target.mSystem ) );
                WritePhoneShaders( GetFolder( target.mSystem ) );
                return;
            }

            const auto count{ static_cast<u32>( mTargets.size() ) };
            const auto index{ static_cast<u32>( &target - mTargets.data() ) };
            mListener( { .mStep = ExportStep::eShaders, .mDone = index, .mTotal = count } );

            // The player first: it is known then which shaders it has.
            const auto folder{ GetFolder( target.mSystem ) };
            const auto program{ StagePlayer( target.mPlayer, folder, mProgram, mSettings.mKind != ExportKind::eServer ) };

            if ( target.mSystem == ExportSystem::eWindows ) {
                DescribeWindowsProgram( program, { .mName = mName, .mVersion = mSettings.mVersion, .mFile = ToText( program.filename() ), .mIcon = mIcon } );
            }
            else {
                WriteDesktopFiles( folder, mName, mProgram, !mIcon.empty() );
            }

            if ( mSettings.mKind != ExportKind::eServer ) {
                // Textures were made for the game's folder.
                filesystem::CacheDirectories::SetProject( mProject.GetLocation().GetDirectory(), mProject.GetCacheDirectory() );

                const auto wanted{ mProject.GetGraphicsApi() };
                const bool isD3D12{ wanted && *wanted == GraphicsAPI::eD3D12 && target.mSystem == ExportSystem::eWindows };
                const auto shaders{ renderer::ShaderLibrary::CopyFinished( isD3D12 ? GraphicsAPI::eD3D12 : GraphicsAPI::eVulkan, folder ) };

                if ( shaders == 0 ) {
                    std::cout << "No compiled shader on this computer fits the game, so it compiles them when it is first started.\n";
                }
            }

            mListener( { .mStep = ExportStep::eShaders, .mDone = index + 1, .mTotal = count } );
        }

        // One file that the phone installs: the player, and the game as a file in it.
        auto FinishPhone( const Target &target ) -> void {
            static constexpr u32 kIconPixels{ 256 };

            const auto folder{ GetFolder( target.mSystem ) };
            const auto package{ fs::path{ folder }.replace_extension() += ".apk" };
            const auto unfinished{ fs::path{ folder } += ".apk" };
            const auto pack{ fs::path{ folder } += ".pack" };
            mListener( { .mStep = ExportStep::eAndroid } );

            WriteManifest( folder, mProject.GetLocation().GetPathTyped<fs::path>(), GetNetworkStart(), {}, project::GetOrientationName( mSettings.mOrientation ) );
            fs::remove( folder / "unfinished" );
            WriteGamePack( folder, pack );

            AndroidApp app{
                .mId = mPhoneId.c_str(),
                .mName = mName.c_str(),
                .mVersion = mSettings.mVersion.c_str(),
                .mVersionCode = MakeVersionCode( { mSettings.mVersion.data(), mSettings.mVersion.size() } ),
                .mOrientation = mSettings.mOrientation,
            };

            if ( !mIcon.empty() ) {
                // The sizes go from large to small.
                const auto fitting{ eastl::find_if( mIcon.begin(), mIcon.end(), []( const IconPicture &picture ) { return picture.mSize <= kIconPixels; } ) };
                const auto png{ MakePng( fitting != mIcon.end() ? *fitting : mIcon.back() ) };
                app.mIcon.assign( png.begin(), png.end() );
            }

            auto files{ CollectPhonePrograms( target.mPlayer ) };
            files.push_back( { .mName = kPackInPackage, .mFile = pack } );
            u64 bytes{};

            for ( const auto &file: files ) {
                bytes += fs::file_size( file.mFile );
            }

            const auto total{ static_cast<u32>( bytes / kProgressUnit + 1 ) };
            u32 last{};
            WriteAndroidPackage( app, files, *mPhoneKey, unfinished, [&]( const u64 written ) {
                if ( const auto done{ std::min( static_cast<u32>( written / kProgressUnit ), total ) }; done != last ) {
                    last = done;
                    mListener( { .mStep = ExportStep::eAndroid, .mDone = done, .mTotal = total } );
                }
            } );

            fs::remove( pack );
            fs::remove_all( folder );
            fs::rename( unfinished, package );
            mListener( { .mStep = ExportStep::eAndroid, .mDone = 1, .mTotal = 1 } );
        }

        MKT_NODISCARD auto GetNetworkStart() const -> NetworkStart {
            NetworkStart start{ .mPort = mRequest.mPort };
            start.mRole = mSettings.mKind == ExportKind::eServer ? multiplayer::NetworkRole::eServer : mSettings.mKind == ExportKind::eHost ? multiplayer::NetworkRole::eHost : multiplayer::NetworkRole::eOffline;
            return start;
        }

        auto Finish( const Target &target ) -> void {
            if ( target.mSystem == ExportSystem::eAndroid ) {
                FinishPhone( target );
                return;
            }

            const auto step{ project::GetExportStep( target.mSystem ) };
            const auto folder{ GetFolder( target.mSystem ) };
            const auto finished{ fs::path{ folder }.replace_extension() };
            mListener( { .mStep = step } );

            if ( !mIcon.empty() ) {
                const auto png{ MakePng( mIcon.front() ) };
                std::ofstream{ folder / kIconFile, std::ios::binary }.write( reinterpret_cast<const char *>( png.data() ), static_cast<std::streamsize>( png.size() ) );
            }

            WriteManifest( folder, mProject.GetLocation().GetPathTyped<fs::path>(), GetNetworkStart(), mIcon.empty() ? "" : kIconFile );
            FinishFolder( folder, finished );

            if ( mSettings.mIsPacked ) {
                const bool isWindows{ target.mSystem == ExportSystem::eWindows };
                const auto total{ static_cast<u32>( GetSize( finished ) / kProgressUnit + 1 ) };
                u32 last{};
                const auto tell{ [&]( const u64 bytes ) {
                    if ( const auto done{ std::min( static_cast<u32>( bytes / kProgressUnit ), total ) }; done != last ) {
                        last = done;
                        mListener( { .mStep = step, .mDone = done, .mTotal = total } );
                    }

                    return true;
                } };

                filesystem::WriteArchive( finished, mProgram.c_str(), fs::path{ finished } += isWindows ? ".zip" : ".tar.gz",
                    isWindows ? filesystem::ArchiveKind::eZip : filesystem::ArchiveKind::eTarGz, tell );
            }

            mListener( { .mStep = step, .mDone = 1, .mTotal = 1 } );
        }

    private:
        const project::Project &mProject;
        const project::ExportSettings &mSettings;
        const ExportRequest &mRequest;
        const project::ExportListener &mListener;

        eastl::string mName{};
        eastl::string mProgram{};
        fs::path mFolder{};
        eastl::vector<IconPicture> mIcon{};
        eastl::vector<Target> mTargets{};

        eastl::string mPhoneId{};
        std::optional<AndroidKey> mPhoneKey{};
    };

    auto ExportGame( const project::Project &project, const ExportRequest &request, const project::ExportListener &listener ) -> void {
        GameExporter{ project, request, listener }.Run();
    }
}// namespace mikoto::runtime
