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

#include <Scene/World.hh>

#include <Scripting/Behaviour/ProjectScripts.hh>

#include <Application/PackageGame.hh>

namespace mikoto::runtime {
    namespace fs = std::filesystem;
    using namespace core;

    static constexpr const char* kEditorResources{ "Editor" };
    static constexpr const char* kGameFolder{ "Game" };

    struct PackagePaths {
        fs::path mSource{};
        fs::path mOutput{};
        fs::path mResources{};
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

    // What building the C# scripts leaves beside their project; a game needs only the result, from the cache.
    MKT_NODISCARD static auto IsBuildFolder( const fs::path& folder ) -> bool {
        const auto name{ folder.filename() };

        if ( name != "obj" && name != "bin" ) {
            return false;
        }

        const fs::directory_iterator beside{ folder.parent_path() };
        return std::any_of( fs::begin( beside ), fs::end( beside ), []( const auto& entry ) { return entry.path().extension() == ".csproj"; } );
    }

    static auto CollectProjectFiles( const PackagePaths& paths, eastl::vector<fs::path>& files,
        eastl::vector<PackagedScene>& scenes ) -> void {
        for ( auto it{ fs::recursive_directory_iterator{ paths.mSource } }; it != fs::recursive_directory_iterator{}; ++it ) {
            const auto name{ it->path().filename() };

            if ( it->is_symlink() ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "Package input contains a symbolic link: {}", Utf8( it->path() ) ) );
            }

            if ( it->is_directory() ) {
                if ( name == ".git" || name == ".idea" || name == ".vs" || filesystem::CacheDirectories::IsReserved( name ) ||
                     IsBuildFolder( it->path() ) ||
                     fs::weakly_canonical( it->path() ) == paths.mCache ) {
                    it.disable_recursion_pending();
                }

                continue;
            }

            if ( !it->is_regular_file() ) {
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
    static auto CookTextures( const PackagePaths& paths, const eastl::vector<PackagedTexture>& textures ) -> void {
        filesystem::CacheDirectories::SetProject( filesystem::Path{ paths.mOutput / kGameFolder }, filesystem::Path{ GetGameCache( paths ) } );

        for ( core::usize index{}; index < textures.size(); ++index ) {
            const auto& [file, kind]{ textures[index] };
            std::cout << "\rTextures: " << index + 1 << " of " << textures.size() << std::flush;

            try {
                asset::RefineTextureImage( filesystem::Path{ file }, kind, asset::EncodeQuality::eBest );
            } catch ( const std::exception& error ) {
                std::cout << "\n" << Utf8( file ).c_str() << ": " << error.what() << '\n';
            }
        }

        std::cout << ( textures.empty() ? "" : "\n" );
    }

    // Only a sealed cache is the game's own ( CacheDirectories::GetProjectCache ).
    static auto SealCache( const PackagePaths& paths ) -> void {
        const auto cache{ GetGameCache( paths ) };
        const auto seal{ filesystem::CacheDirectories::kSealFile };

        fs::create_directories( cache );
        std::ofstream{ cache / std::string{ seal.data(), seal.size() } } << "Made for the files of this game.\n";
    }

    // Windows opens a console for a program that is marked to have one, and a game has a window. The mark is a number in
    // the program's header: https://learn.microsoft.com/windows/win32/debug/pe-format
    static auto MarkAsWindowed( const fs::path& program ) -> void {
        static constexpr std::streamoff kHeaderPlace{ 0x3C };
        static constexpr std::streamoff kSubsystemPlace{ 4 + 20 + 68 }; // the signature, the file header, and into the optional one
        static constexpr core::u32 kSignature{ 0x00004550 };
        static constexpr core::u16 kConsole{ 3 };
        static constexpr core::u16 kWindowed{ 2 };

        std::fstream file{ program, std::ios::binary | std::ios::in | std::ios::out };
        const auto read{ [&file]( const std::streamoff place, auto value ) {
            file.seekg( place );
            file.read( reinterpret_cast<char*>( &value ), sizeof( value ) );
            return file ? value : decltype( value ){};
        } };
        const std::streamoff header{ read( kHeaderPlace, core::u32{} ) };

        if ( read( header, core::u32{} ) != kSignature || read( header + kSubsystemPlace, core::u16{} ) != kConsole ) {
            return;
        }

        file.seekp( header + kSubsystemPlace );
        file.write( reinterpret_cast<const char*>( &kWindowed ), sizeof( kWindowed ) );
    }

    static auto StageRuntime( const fs::path& executable, const PackagePaths& paths, const bool hasWindow ) -> void {
        const auto program{ paths.mOutput / executable.filename() };
        fs::copy_file( executable, program );

        if ( hasWindow ) {
            MarkAsWindowed( program );
        }

        // Native plugins are deliberately staged beside the executable by CMake.
        for ( const auto& entry: fs::directory_iterator{ executable.parent_path() } ) {
            const auto extension{ entry.path().extension() };
            const auto name{ Utf8( entry.path().filename() ) };
            const bool library{ extension == ".dll" || extension == ".dylib" || name.find( ".so" ) != eastl::string::npos };

            if ( entry.is_regular_file() && library ) {
                fs::copy_file( entry.path(), paths.mOutput / entry.path().filename() );
            }
        }
        // Runtime DLLs and their redistribution notices travel together.
        const auto licenses{ executable.parent_path() / "Licenses" };

        if ( fs::is_directory( licenses ) ) {
            fs::copy( licenses, paths.mOutput / "Licenses", fs::copy_options::recursive );
        }

        for ( const auto& entry: fs::directory_iterator{ paths.mResources } ) {
            // A game needs the engine's resources, never the editor's.
            if ( entry.path().filename() != kEditorResources ) {
                fs::copy( entry.path(), paths.mOutput / "Resources" / entry.path().filename(), fs::copy_options::recursive );
            }
        }
    }

    auto PackageGame( const project::Project& project, const fs::path& executable,
        const fs::path& resources, const fs::path& destination, const NetworkStart& start ) -> void {
        const auto projectFile{ fs::canonical( project.GetLocation().GetPathTyped<fs::path>() ) };
        const PackagePaths paths{
            .mSource = projectFile.parent_path(),
            .mOutput = fs::weakly_canonical( destination ),
            .mResources = fs::canonical( resources ),
            .mCache = fs::weakly_canonical( project.GetCacheDirectory().GetPathTyped<fs::path>() ),
            .mStartup = fs::canonical( project.GetScenePath().GetPathTyped<fs::path>() )
        };

        if ( fs::exists( paths.mOutput ) || IsInside( paths.mOutput, paths.mSource ) || IsInside( paths.mOutput, paths.mResources ) ) {
            MKT_THROW_RUNTIME_ERROR( "Choose a new package directory outside the project and engine Resources directories." );
        }

        const auto assets{ fs::canonical( project.GetAssetsDirectory().GetPathTyped<fs::path>() ) };

        if ( !IsInside( paths.mStartup, paths.mSource ) || !IsInside( assets, paths.mSource ) ) {
            MKT_THROW_RUNTIME_ERROR( "Move the startup scene and Assets directory inside the project before shipping." );
        }

        RequireScripts( paths, assets );

        // Validate and rewrite references before creating any output. Keep model
        // sidecars and script imports by preserving the project's relative layout.
        eastl::vector<fs::path> files{};
        eastl::vector<PackagedScene> scenes{};
        CollectProjectFiles( paths, files, scenes );
        CollectCached( paths, filesystem::CacheKind::eEmbedded, files );
        CollectCached( paths, filesystem::CacheKind::eScripts, files );

        auto document{ ReadYaml( projectFile ) };
        document["Scene"] = Utf8( fs::relative( paths.mStartup, paths.mSource ) ).c_str();
        document["Assets"] = Utf8( fs::relative( assets, paths.mSource ) ).c_str();

        fs::create_directories( paths.mOutput / kGameFolder );
        fs::create_directories( paths.mOutput / "Resources" );
        StageRuntime( executable, paths, start.mRole != multiplayer::NetworkRole::eServer );

        for ( const auto& file: files ) {
            const auto target{ GetGamePath( file, paths ) };
            fs::create_directories( target.parent_path() );
            fs::copy_file( file, target );
        }

        for ( const auto& scene: scenes ) {
            WriteYaml( scene.mDestination, scene.mDocument, scene.mCompression );
        }

        WriteYaml( paths.mOutput / kGameFolder / projectFile.filename(), document );
        SealCache( paths );

        if ( project.GetCompressTextures() ) {
            CookTextures( paths, CollectTextures( paths, files ) );
        }

        yaml::Node manifest{};
        manifest["Project"] = Utf8( fs::path{ kGameFolder } / projectFile.filename() ).c_str();

        if ( start.mRole != multiplayer::NetworkRole::eOffline ) {
            manifest["Network"] = WriteNetworkStart( start );
        }

        WriteYaml( paths.mOutput / "game.yaml", manifest );
    }
}// namespace mikoto::runtime
