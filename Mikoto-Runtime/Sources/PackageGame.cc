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
#include <fstream>
#include <iostream>

#include <EASTL/algorithm.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Exception.hh>
#include <Core/YamlParser.hh>

#include <Assets/TextureCook.hh>
#include <Assets/Utility.hh>

#include <Filesystem/CacheDirectories.hh>
#include <Filesystem/File.hh>
#include <Filesystem/SavedPath.hh>

#include <Project/ExportCheck.hh>

#include <Scene/World.hh>

#include <Scripting/Behaviour/ProjectScripts.hh>

#include <Application/PackageGame.hh>
#include <Application/WindowsProgram.hh>

namespace mikoto::runtime {
    namespace fs = std::filesystem;
    using namespace core;

    static constexpr const char* kEditorResources{ "Editor" };
    static constexpr const char* kGameFolder{ "Game" };

    struct PackagePaths {
        fs::path mSource{};
        fs::path mOutput{};
        fs::path mCache{};
        fs::path mStartup{};
    };

    struct PackagedScene {
        fs::path mDestination{};
        yaml::Node mDocument{};
        filesystem::FileCompression mCompression{ filesystem::FileCompression::eNone };
    };

    MKT_NODISCARD static auto Utf8( const fs::path& path ) -> eastl::string {
        const auto bytes{ path.generic_u8string() };
        return { reinterpret_cast<const char*>( bytes.data() ), bytes.size() };
    }

    MKT_NODISCARD static auto IsInside( const fs::path& path, const fs::path& root ) -> bool {
        const auto relative{ fs::relative( path, root ) };
        return !relative.empty() && !relative.is_absolute() && *relative.begin() != "..";
    }

    MKT_NODISCARD static auto ReadYaml( const fs::path& path, filesystem::FileCompression* compression = nullptr ) -> yaml::Node {
        const auto file{ filesystem::FileHandle::New( filesystem::Path{ path } ) };

        if ( compression ) {
            *compression = file->GetCompression();
        }

        constexpr core::usize kMaximumDocumentBytes{ 1024ull * 1024 * 1024 };
        return core::YamlParser::Parse( file->GetDecodedContents( kMaximumDocumentBytes ) );
    }

    static auto WriteYaml( const fs::path& path, const yaml::Node& document,
        filesystem::FileCompression compression = filesystem::FileCompression::eNone ) -> void {
        auto file{ filesystem::FileHandle::New( filesystem::Path{ path }, true ) };
        const auto contents{ core::YamlParser::Write( document ) };
        file->Write( eastl::string_view{ contents.data(), contents.size() }, compression );
    }

    // The game's cache, always beside its files.
    MKT_NODISCARD static auto GetGameCache( const PackagePaths& paths ) -> fs::path {
        const auto name{ filesystem::CacheDirectories::kCacheFolder };
        return paths.mOutput / kGameFolder / std::string{ name.data(), name.size() };
    }

    // Where a file of the project or of its cache is in the game. The cache of a demo isn't in the demo's folder.
    MKT_NODISCARD static auto GetGamePath( const fs::path& file, const PackagePaths& paths ) -> fs::path {
        return IsInside( file, paths.mCache ) ? GetGameCache( paths ) / fs::relative( file, paths.mCache ) :
                                                paths.mOutput / kGameFolder / fs::relative( file, paths.mSource );
    }

    // What a packaged file at destination calls an asset: its place in the game, or in the engine.
    MKT_NODISCARD static auto RelocateAsset( const fs::path& asset, const PackagePaths& paths, const fs::path& destination ) -> std::string {
        if ( IsInside( asset, paths.mSource ) || IsInside( asset, paths.mCache ) ) {
            return filesystem::MakeSavedPath( GetGamePath( asset, paths ), destination.parent_path() );
        }

        if ( auto engine{ filesystem::MakeEnginePath( asset ) }; !engine.empty() ) {
            return engine;
        }

        MKT_THROW_RUNTIME_ERROR( string::Format( "Import this external asset into the project before shipping: {}", Utf8( asset ) ) );
    }

    static auto RewriteSceneAssets( yaml::Node node, const PackagePaths& paths, const fs::path& destination,
        core::usize& visited, core::u32 depth = 0 ) -> void {
        constexpr core::u32 kMaximumDepth{ 256 };
        // Match the scene loader budget, including large instancing scenes.
        constexpr core::usize kMaximumNodes{ 16000000 };

        if ( depth > kMaximumDepth || ++visited > kMaximumNodes ) {
            MKT_THROW_RUNTIME_ERROR( "Scene document is too deeply nested or too large." );
        }

        if ( node.IsSequence() ) {
            for ( auto child: node ) {
                RewriteSceneAssets( child, paths, destination, visited, depth + 1 );
            }
        }
        else if ( node.IsMap() ) {
            for ( auto entry: node ) {
                const auto& key{ entry.first.Scalar() };

                if ( !scene::World::IsAssetPathKey( key.c_str() ) ) {
                    RewriteSceneAssets( entry.second, paths, destination, visited, depth + 1 );
                    continue;
                }

                if ( !entry.second.IsScalar() || entry.second.Scalar().empty() ) {
                    continue;
                }

                const auto asset{ fs::weakly_canonical( fs::u8path( entry.second.Scalar() ) ) };
                node[key] = RelocateAsset( asset, paths, destination );
            }
        }
    }

    static auto Tell( const project::ExportListener& listener, const project::ExportStep step, const core::u32 done, const core::u32 total ) -> void {
        if ( listener ) {
            listener( { .mStep = step, .mDone = done, .mTotal = total } );
        }
    }

    MKT_NODISCARD static auto IsLeftOut( const GameDescription& description, const fs::path& path ) -> bool {
        return eastl::find( description.mLeftOut.begin(), description.mLeftOut.end(), path ) != description.mLeftOut.end();
    }

    static auto CollectProjectFiles( const PackagePaths& paths, const GameDescription& description, eastl::vector<fs::path>& files,
        eastl::vector<PackagedScene>& scenes ) -> void {
        for ( auto it{ fs::recursive_directory_iterator{ paths.mSource } }; it != fs::recursive_directory_iterator{}; ++it ) {
            if ( it->is_symlink() ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "Package input contains a symbolic link: {}", Utf8( it->path() ) ) );
            }

            if ( it->is_directory() ) {
                if ( project::IsLeftBehind( it->path(), paths.mCache ) || IsLeftOut( description, it->path() ) ) {
                    it.disable_recursion_pending();
                }

                continue;
            }

            if ( !it->is_regular_file() || IsLeftOut( description, it->path() ) ) {
                continue;
            }

            files.push_back( it->path() );

            if ( filesystem::InferFileTypeFromPath( filesystem::Path{ it->path() } ) != filesystem::FileType::eMikoto_Scene &&
                 filesystem::InferFileTypeFromPath( filesystem::Path{ it->path() } ) != filesystem::FileType::eMikoto_Prefab && it->path().extension() != ".mktmtl" &&
                 it->path().extension() != ".mktcell" && it->path() != paths.mStartup ) {
                continue;
            }

            filesystem::FileCompression compression{};
            auto document{ ReadYaml( it->path(), &compression ) };
            scene::World::ConvertSceneAssetPaths( document, filesystem::Path{ it->path() }, false );

            const auto destination{ GetGamePath( it->path(), paths ) };
            core::usize visited{};
            RewriteSceneAssets( document, paths, destination, visited );

            scenes.push_back( PackagedScene{
                .mDestination = destination,
                .mDocument = document,
                .mCompression = compression,
            } );
        }
    }

    // The cached things a game can't do without: images extracted from models, which materials name, and the built scripts.
    static auto CollectCached( const PackagePaths& paths, const filesystem::CacheKind kind, eastl::vector<fs::path>& files ) -> void {
        const auto name{ filesystem::CacheDirectories::GetKindName( kind ) };
        const auto folder{ paths.mCache / std::string{ name.data(), name.size() } };

        if ( !fs::is_directory( folder ) ) {
            return;
        }

        for ( const auto& entry: fs::recursive_directory_iterator{ folder } ) {
            if ( entry.is_regular_file() ) {
                files.push_back( entry.path() );
            }
        }
    }

    // A game can't build its scripts, so it would start without them and say nothing.
    static auto RequireScripts( const PackagePaths& paths, const fs::path& assets ) -> void {
        using scripting::ProjectScripts;

        ProjectScripts::SetProject( filesystem::Path{ paths.mSource }, filesystem::Path{ assets }, filesystem::Path{ paths.mCache } );
        const auto project{ ProjectScripts::GetCSharpProject() };

        if ( project.Exists() && !ProjectScripts::GetCSharpAssembly( project ).Exists() ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "The C# scripts aren't built: {} is missing. Open the project in the editor once, or build them there.",
                ProjectScripts::GetCSharpAssembly( project ).GetC_Str() ) );
        }
    }

    /** A picture of the game and what the game uses it as. */
    struct PackagedTexture {
        fs::path mFile{};
        asset::TextureKind mKind{};
    };

    // Nothing says what a picture is for but the materials and models that use it. The editor has cached each as what
    // it was loaded as, so its cache is the list.
    MKT_NODISCARD static auto CollectTextures( const PackagePaths& paths, const eastl::vector<fs::path>& files ) -> eastl::vector<PackagedTexture> {
        filesystem::CacheDirectories::SetProject( filesystem::Path{ paths.mSource }, filesystem::Path{ paths.mCache } );
        eastl::vector<PackagedTexture> textures{};
        core::usize unknown{};

        for ( const auto& file: files ) {
            const filesystem::Path path{ file };

            if ( !asset::IsFileImage( filesystem::InferFileTypeFromPath( path ) ) || file.extension() == ".ktx2" ) {
                continue;
            }

            const auto known{ textures.size() };

            for ( core::u32 kind{}; kind < core::as<core::u32>( asset::TextureKind::eData ); ++kind ) {
                if ( asset::IsTextureCooked( path, core::as<asset::TextureKind>( kind ) ) ) {
                    textures.push_back( { .mFile = GetGamePath( file, paths ), .mKind = core::as<asset::TextureKind>( kind ) } );
                }
            }

            unknown += textures.size() == known ? 1 : 0;
        }

        if ( unknown > 0 ) {
            std::cout << unknown << " pictures were never loaded in the editor on this computer. The game prepares them when it first needs them.\n";
        }

        return textures;
    }

    // The best quality takes a while and is worth it once: players get the result, not the work.
    static auto CookTextures( const PackagePaths& paths, const eastl::vector<PackagedTexture>& textures, const GameDescription& description,
        const project::ExportListener& listener ) -> void {
        filesystem::CacheDirectories::SetProject( filesystem::Path{ paths.mOutput / kGameFolder }, filesystem::Path{ GetGameCache( paths ) } );

        const auto count{ core::as<core::u32>( textures.size() ) };

        for ( core::u32 index{}; index < count; ++index ) {
            const auto& [file, kind]{ textures[index] };
            Tell( listener, project::ExportStep::eTextures, index, count );

            try {
                asset::RefineTextureImage( filesystem::Path{ file }, kind, description.mTextureQuality, description.mTextureBlocks );
            } catch ( const std::exception& error ) {
                std::cout << Utf8( file ).c_str() << ": " << error.what() << '\n';
            }
        }

        Tell( listener, project::ExportStep::eTextures, count, count );
    }

    // Only a sealed cache is the game's own ( CacheDirectories::GetProjectCache ).
    static auto SealCache( const PackagePaths& paths ) -> void {
        const auto cache{ GetGameCache( paths ) };
        const auto seal{ filesystem::CacheDirectories::kSealFile };

        fs::create_directories( cache );
        std::ofstream{ cache / std::string{ seal.data(), seal.size() } } << "Made for the files of this game.\n";
    }

    auto StagePlayer( const project::ExportPlayer& player, const fs::path& folder, const eastl::string& name, const bool hasWindow ) -> fs::path {
        // The program's own extension: the system that runs this may be another one.
        const auto program{ folder / fs::u8path( name.c_str() ) += player.mProgram.extension() };
        fs::create_directories( folder );
        fs::copy_file( player.mProgram, program );

        // A player that was unpacked on Windows has lost it.
        std::error_code error{};
        fs::permissions( program, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec, fs::perm_options::add, error );

        if ( hasWindow ) {
            MarkAsWindowed( program );
        }

        // Native plugins are deliberately staged beside the executable by CMake.
        for ( const auto& entry: fs::directory_iterator{ player.mProgram.parent_path() } ) {
            const auto extension{ entry.path().extension() };
            const auto file{ Utf8( entry.path().filename() ) };
            const bool library{ extension == ".dll" || extension == ".dylib" || file.find( ".so" ) != eastl::string::npos };

            if ( entry.is_regular_file() && library ) {
                fs::copy_file( entry.path(), folder / entry.path().filename() );
            }
        }

        StageEngineFiles( player, folder );
        return program;
    }

    auto StageEngineFiles( const project::ExportPlayer& player, const fs::path& folder ) -> void {
        fs::create_directories( folder / "Resources" );

        // Runtime DLLs and their redistribution notices travel together.
        const auto licenses{ player.mProgram.parent_path() / "Licenses" };

        if ( fs::is_directory( licenses ) ) {
            fs::copy( licenses, folder / "Licenses", fs::copy_options::recursive );
        }

        for ( const auto& entry: fs::directory_iterator{ player.mResources } ) {
            // A game needs the engine's resources, never the editor's.
            if ( entry.path().filename() != kEditorResources ) {
                fs::copy( entry.path(), folder / "Resources" / entry.path().filename(), fs::copy_options::recursive );
            }
        }
    }

    auto StageGame( const project::Project& project, const GameDescription& description, const fs::path& folder, const project::ExportListener& listener ) -> void {
        const auto projectFile{ fs::canonical( project.GetLocation().GetPathTyped<fs::path>() ) };
        const PackagePaths paths{
            .mSource = projectFile.parent_path(),
            .mOutput = fs::weakly_canonical( folder ),
            .mCache = fs::weakly_canonical( project.GetCacheDirectory().GetPathTyped<fs::path>() ),
            .mStartup = fs::canonical( description.mFirstScene ),
        };
        const auto assets{ fs::canonical( project.GetAssetsDirectory().GetPathTyped<fs::path>() ) };

        if ( !IsInside( paths.mStartup, paths.mSource ) || !IsInside( assets, paths.mSource ) ) {
            MKT_THROW_RUNTIME_ERROR( "Move the startup scene and Assets directory inside the project before shipping." );
        }

        RequireScripts( paths, assets );

        // Validate and rewrite references before creating any output. Keep model
        // sidecars and script imports by preserving the project's relative layout.
        eastl::vector<fs::path> files{};
        eastl::vector<PackagedScene> scenes{};
        CollectProjectFiles( paths, description, files, scenes );
        CollectCached( paths, filesystem::CacheKind::eEmbedded, files );
        CollectCached( paths, filesystem::CacheKind::eScripts, files );

        auto document{ ReadYaml( projectFile ) };
        document["Scene"] = Utf8( fs::relative( paths.mStartup, paths.mSource ) ).c_str();
        document["Assets"] = Utf8( fs::relative( assets, paths.mSource ) ).c_str();

        if ( !description.mName.empty() ) {
            document["Project"] = description.mName.c_str();
        }

        // It names folders of whoever made the game.
        document.remove( "Export" );

        fs::create_directories( paths.mOutput / kGameFolder );

        for ( const auto& file: files ) {
            const auto target{ GetGamePath( file, paths ) };
            fs::create_directories( target.parent_path() );
            fs::copy_file( file, target );
        }

        const auto sceneCount{ core::as<core::u32>( scenes.size() ) };

        for ( core::u32 index{}; index < sceneCount; ++index ) {
            Tell( listener, project::ExportStep::eScenes, index, sceneCount );
            WriteYaml( scenes[index].mDestination, scenes[index].mDocument, scenes[index].mCompression );
        }

        Tell( listener, project::ExportStep::eScenes, sceneCount, sceneCount );
        WriteYaml( paths.mOutput / kGameFolder / projectFile.filename(), document );
        SealCache( paths );

        if ( project.GetCompressTextures() ) {
            CookTextures( paths, CollectTextures( paths, files ), description, listener );
        }
    }

    auto WriteManifest( const fs::path& folder, const fs::path& projectFile, const NetworkStart& start, const eastl::string& icon,
        const eastl::string& orientation ) -> void {
        yaml::Node manifest{};
        manifest["Project"] = Utf8( fs::path{ kGameFolder } / projectFile.filename() ).c_str();

        if ( !icon.empty() ) {
            manifest["Icon"] = icon.c_str();
        }

        if ( !orientation.empty() ) {
            manifest["Orientation"] = orientation.c_str();
        }

        if ( start.mRole != multiplayer::NetworkRole::eOffline ) {
            manifest["Network"] = WriteNetworkStart( start );
        }

        WriteYaml( folder / "game.yaml", manifest );
    }

    auto PackageGame( const project::Project& project, const project::ExportPlayer& player, const fs::path& destination, const NetworkStart& start,
        const project::ExportListener& listener ) -> void {
        const auto folder{ fs::weakly_canonical( destination ) };
        const auto projectFile{ project.GetLocation().GetPathTyped<fs::path>() };

        if ( fs::exists( folder ) || IsInside( folder, fs::canonical( projectFile ).parent_path() ) || IsInside( folder, fs::canonical( player.mResources ) ) ) {
            MKT_THROW_RUNTIME_ERROR( "Choose a new package directory outside the project and engine Resources directories." );
        }

        StageGame( project, { .mFirstScene = project.GetScenePath().GetPathTyped<fs::path>() }, folder, listener );
        StagePlayer( player, folder, Utf8( player.mProgram.stem() ), start.mRole != multiplayer::NetworkRole::eServer );
        WriteManifest( folder, projectFile, start );
    }
}// namespace mikoto::runtime
