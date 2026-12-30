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
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <vector>
#include <set>

#include <assimp/DefaultIOSystem.h>
#include <assimp/Importer.hpp>
#include <assimp/material.h>
#include <assimp/scene.h>
#include <fastgltf/core.hpp>
#include <nlohmann/json.hpp>

#include <Assets/Utility.hh>
#include <Core/Exception.hh>
#include <Logging/Logger.hh>

namespace mikoto::asset {

    static auto DependencyKey( const std::filesystem::path &path ) -> eastl::string {
        auto text{ path.generic_u8string() };
        std::replace( text.begin(), text.end(), u8'\\', u8'/' );
        const auto normalized{ std::filesystem::path{ text }.lexically_normal().generic_u8string() };
        return eastl::string{ reinterpret_cast<const char *>( normalized.data() ), normalized.size() };
    }

    AssetDependencyResolver::AssetDependencyResolver( const filesystem::Path &source )
        : mSource{ source.ToAbsolute() } {
        const auto sidecar{ mSource.GetPathTyped<std::filesystem::path>().concat( ".mktdeps" ) };
        if ( std::ifstream stream{ sidecar }; stream ) {
            // Not in braces: GCC takes those for a list with the document in it.
            const auto document = nlohmann::json::parse( stream );
            for ( const auto &[reference, local]: document.at( "Files" ).items() ) {
                const auto relative{ std::filesystem::u8path( local.get<std::string>() ) };
                mRemappedFiles.emplace( DependencyKey( std::filesystem::u8path( reference ) ),
                    filesystem::Path{ mSource.GetDirectory().GetPathTyped<std::filesystem::path>() / relative } );
            }
        }
    }

    auto AssetDependencyResolver::GetPath( const filesystem::Path &reference ) const -> filesystem::Path {
        const auto native{ reference.GetPathTyped<std::filesystem::path>() };
        if ( const auto found{ mRemappedFiles.find( DependencyKey( native ) ) }; found != mRemappedFiles.end() ) {
            return found->second;
        }
        const auto directory{ mSource.GetDirectory().GetPathTyped<std::filesystem::path>() };
        const filesystem::Path resolved{ ( native.is_absolute() ? native : directory / native ).lexically_normal() };
        if ( resolved.IsFile() ) {
            return resolved;
        }
        // Match the existing Assimp texture fallback for exports carrying an
        // obsolete workstation path. Never search unrelated folders recursively.
        const filesystem::Path beside{ directory / native.filename() };
        return beside.IsFile() ? beside : resolved;
    }

    class DependencyTrackingIO final : public Assimp::IOSystem {
    public:
        DependencyTrackingIO( const filesystem::Path &source, std::set<std::filesystem::path> &files );

        auto getOsSeparator() const -> char override;
        auto Exists( const char *path ) const -> bool override;
        auto Close( Assimp::IOStream *stream ) -> void override;
        auto Open( const char *path, const char *mode ) -> Assimp::IOStream * override;

    private:
        Assimp::DefaultIOSystem mDefault{};
        AssetDependencyResolver mResolver;
        std::set<std::filesystem::path> &mFiles;
    };

    DependencyTrackingIO::DependencyTrackingIO( const filesystem::Path &source, std::set<std::filesystem::path> &files )
        : mResolver{ source },
          mFiles{ files } {
    }

    auto DependencyTrackingIO::getOsSeparator() const -> char {
        return mDefault.getOsSeparator();
    }

    auto DependencyTrackingIO::Close( Assimp::IOStream *stream ) -> void {
        mDefault.Close( stream );
    }

    auto DependencyTrackingIO::Exists( const char *path ) const -> bool {
        return mResolver.GetPath( filesystem::Path{ path } ).IsFile();
    }

    auto DependencyTrackingIO::Open( const char *path, const char *mode ) -> Assimp::IOStream * {
        const auto resolved{ mResolver.GetPath( filesystem::Path{ path } ) };
        auto *stream{ mDefault.Open( resolved.GetC_Str(), mode ) };
        if ( stream ) {
            mFiles.insert( std::filesystem::weakly_canonical( resolved.GetPathTyped<std::filesystem::path>() ) );
        }
        return stream;
    }

    static auto AddDependency( std::set<std::filesystem::path> &files, const filesystem::Path &path ) -> void {
        if ( !path.IsFile() ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Asset dependency is missing: {}", path.GetC_Str() ) );
        }
        files.insert( std::filesystem::canonical( path.GetPathTyped<std::filesystem::path>() ) );
    }

    // A model without one of its textures is still worth importing.
    static auto AddTexture( std::set<std::filesystem::path> &files, const filesystem::Path &path ) -> void {
        if ( !path.IsFile() ) {
            MKT_CORE_LOGGER_WARN( "Texture is missing: {}", path.GetC_Str() );
            return;
        }

        AddDependency( files, path );
    }

    auto GetAssetDependencies( const filesystem::Path &path ) -> eastl::vector<filesystem::Path> {
        if ( !path.IsFile() ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Asset source is missing: {}", path.GetC_Str() ) );
        }
        std::set<std::filesystem::path> files{};
        const auto &extension{ path.GetNormalizedExtension() };
        const AssetDependencyResolver resolver{ path };
        if ( extension == "gltf" || extension == "glb" ) {
            // Leave external payloads as URIs: discovery needs references, not
            // decoded geometry. Data URIs and GLB buffer views are self-contained.
            // https://fastgltf.readthedocs.io/latest/options.html
            fastgltf::Parser parser{ static_cast<fastgltf::Extensions>( ~core::u64{} ) };
            auto data{ fastgltf::GltfDataBuffer::FromPath( path.GetPathTyped<std::filesystem::path>() ) };
            if ( data.error() != fastgltf::Error::None ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot read glTF dependencies." );
            }
            auto document{ parser.loadGltf( data.get(), path.GetDirectory().GetPathTyped<std::filesystem::path>() ) };
            if ( document.error() != fastgltf::Error::None ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "glTF dependency scan: {}", fastgltf::getErrorMessage( document.error() ) ) );
            }
            for ( const auto &buffer: document->buffers ) {
                if ( const auto *source{ std::get_if<fastgltf::sources::URI>( &buffer.data ) } ) {
                    if ( !source->uri->isLocalPath() ) {
                        MKT_THROW_RUNTIME_ERROR( "The buffers of a glTF file have to be on this computer." );
                    }

                    AddDependency( files, resolver.GetPath( filesystem::Path{ source->uri->fspath() } ) );
                }
            }
            for ( const auto &image: document->images ) {
                if ( const auto *source{ std::get_if<fastgltf::sources::URI>( &image.data ) }; source && source->uri->isLocalPath() ) {
                    AddTexture( files, resolver.GetPath( filesystem::Path{ source->uri->fspath() } ) );
                }
            }
        }
        else if ( IsFileModel( path ) || extension == "dae" || extension == "bvh" ) {
            // Track parser IO as well as textures: OBJ material libraries and
            // similar sidecars are dependencies even though they are not images.
            // https://github.com/assimp/assimp/blob/master/include/assimp/IOSystem.hpp
            Assimp::Importer parser{};
            parser.SetIOHandler( new DependencyTrackingIO{ path, files } );
            const auto *scene{ parser.ReadFile( path.ToAbsolute().GetC_Str(), 0 ) };
            if ( !scene ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "Asset dependency scan: {}", parser.GetErrorString() ) );
            }
            for ( core::u32 material{}; material < scene->mNumMaterials; ++material ) {
                for ( int type{ aiTextureType_NONE + 1 }; type <= AI_TEXTURE_TYPE_MAX; ++type ) {
                    const auto textureType{ static_cast<aiTextureType>( type ) };
                    const auto &source{ *scene->mMaterials[material] };
                    for ( core::u32 index{}; index < source.GetTextureCount( textureType ); ++index ) {
                        aiString reference{};
                        if ( source.GetTexture( textureType, index, &reference ) == AI_SUCCESS && !scene->GetEmbeddedTexture( reference.C_Str() ) ) {
                            AddTexture( files, resolver.GetPath( filesystem::Path{ reference.C_Str() } ) );
                        }
                    }
                }
            }
        }
        files.erase( std::filesystem::canonical( path.GetPathTyped<std::filesystem::path>() ) );
        eastl::vector<filesystem::Path> dependencies{};
        dependencies.reserve( files.size() );
        for ( const auto &file: files ) {
            dependencies.emplace_back( file );
        }
        return dependencies;
    }

    static auto IsInsideAssetDirectory( const std::filesystem::path &path, const std::filesystem::path &directory ) -> bool {
        const auto relative{ path.lexically_relative( directory ) };
        return !relative.empty() && !relative.is_absolute() && *relative.begin() != "..";
    }

    static auto GetAssetTypeDirectory( AssetType type ) -> const char * {
        switch ( type ) {
            case AssetType::eModel:
                return "Models";
            case AssetType::eAnimation:
                return "Animations";
            case AssetType::eAudio:
                return "Audio";
            case AssetType::eTexture:
                return "Textures";
            case AssetType::eFont:
                return "Fonts";
            case AssetType::eVideo:
                return "Videos";
            default:
                MKT_THROW_INVALID_ARGUMENT( "Unsupported project-local asset category." );
        }
    }

    static auto RewriteLocalGltfReferences( const std::filesystem::path &source, const std::filesystem::path &destination,
        const std::map<std::filesystem::path, std::filesystem::path> &copies ) -> void {
        const filesystem::File file{ filesystem::Path{ source } };
        const auto &bytes{ file.GetContentsString() };
        constexpr core::usize kGlbHeaderBytes{ 12 };
        constexpr core::usize kGlbChunkHeaderBytes{ 8 };
        constexpr core::u32 kGlbJsonChunk{ 0x4e4f534a };
        const bool binary{ filesystem::Path{ source }.GetNormalizedExtension() == "glb" };
        core::u32 jsonLength{};
        if ( binary ) {
            if ( bytes.size() < kGlbHeaderBytes + kGlbChunkHeaderBytes ) {
                MKT_THROW_RUNTIME_ERROR( "Truncated GLB header." );
            }
            std::memcpy( &jsonLength, bytes.data() + kGlbHeaderBytes, sizeof( jsonLength ) );
            if ( jsonLength > bytes.size() - kGlbHeaderBytes - kGlbChunkHeaderBytes ) {
                MKT_THROW_RUNTIME_ERROR( "Truncated GLB JSON chunk." );
            }
        }
        const auto offset{ binary ? kGlbHeaderBytes + kGlbChunkHeaderBytes : 0 };
        auto document = nlohmann::json::parse( bytes.data() + offset, bytes.data() + ( binary ? offset + jsonLength : bytes.size() ) );
        const AssetDependencyResolver resolver{ filesystem::Path{ source } };
        for ( const char *group: { "buffers", "images" } ) {
            if ( !document.contains( group ) ) {
                continue;
            }
            for ( auto &entry: document[group] ) {
                if ( !entry.contains( "uri" ) ) {
                    continue;
                }
                const fastgltf::URI uri{ entry["uri"].get<std::string>() };
                if ( !uri.isLocalPath() ) {
                    continue;
                }
                const auto referenced{ resolver.GetPath( filesystem::Path{ uri.fspath() } ) };
                if ( !referenced.IsFile() ) {
                    continue;
                }
                const auto original{ std::filesystem::canonical( referenced.GetPathTyped<std::filesystem::path>() ) };
                const auto relative{ copies.at( original ).lexically_relative( destination.parent_path() ) };
                const auto uriPath{ DependencyKey( relative ) };
                entry["uri"] = fastgltf::encodePercents( std::string_view{ uriPath.data(), uriPath.size() } );
            }
        }
        auto json{ document.dump() };
        std::ofstream output{ destination, std::ios::binary | std::ios::trunc };
        if ( binary ) {
            while ( json.size() % 4 != 0 ) {
                json.push_back( ' ' );
            }
            const auto tail{ bytes.size() - offset - jsonLength };
            const core::u32 length{ static_cast<core::u32>( offset + json.size() + tail ) };
            const core::u32 chunkLength{ static_cast<core::u32>( json.size() ) };
            output.write( bytes.data(), 8 );
            output.write( reinterpret_cast<const char *>( &length ), sizeof( length ) );
            output.write( reinterpret_cast<const char *>( &chunkLength ), sizeof( chunkLength ) );
            output.write( reinterpret_cast<const char *>( &kGlbJsonChunk ), sizeof( kGlbJsonChunk ) );
            output.write( json.data(), json.size() );
            output.write( bytes.data() + offset + jsonLength, tail );
        }
        else {
            output << json;
        }
        if ( !output ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot write project-local glTF references." );
        }
    }

    // Where the file goes inside the folder of its copy. Without a common root the files come from several drives.
    static auto GetCopyPath( const std::vector<std::filesystem::path> &files, const core::usize index, const std::filesystem::path &root ) -> std::filesystem::path {
        return root.empty() ? std::filesystem::path{ "Files" } / std::to_string( index ) / files[index].filename() : files[index].lexically_relative( root );
    }

    // Whether @p bundle holds a copy of @p files as they are now. Copies keep the time of their file; the first file's
    // references may have been written anew, so its size says nothing.
    static auto IsCopyCurrent( const std::vector<std::filesystem::path> &files, const std::filesystem::path &root, const std::filesystem::path &bundle ) -> bool {
        for ( core::usize index{}; index < files.size(); ++index ) {
            const auto copy{ bundle / GetCopyPath( files, index, root ) };
            std::error_code error{};

            if ( !std::filesystem::is_regular_file( copy, error ) ||
                 std::filesystem::last_write_time( copy, error ) != std::filesystem::last_write_time( files[index], error ) ||
                 ( index != 0 && std::filesystem::file_size( copy, error ) != std::filesystem::file_size( files[index], error ) ) || error ) {
                return false;
            }
        }

        return true;
    }

    // In blocks, so that a file of many gigabytes shows how far it is and can be stopped.
    static auto CopyWithProgress( const std::filesystem::path &source, const std::filesystem::path &target, AssetCopyProgress &progress ) -> void {
        static constexpr core::usize kBlockBytes{ 8 * 1024 * 1024 };

        std::ifstream input{ source, std::ios::binary };
        std::ofstream output{ target, std::ios::binary | std::ios::trunc };
        std::vector<char> block( kBlockBytes );

        while ( input && output ) {
            if ( progress.mIsCancelled ) {
                MKT_THROW_RUNTIME_ERROR( "The copy was cancelled." );
            }

            input.read( block.data(), static_cast<std::streamsize>( block.size() ) );
            output.write( block.data(), input.gcount() );
            progress.mCopied += static_cast<core::u64>( input.gcount() );
        }

        output.close();

        if ( !input.eof() || !output ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot copy '{}' into the project.", filesystem::Path{ source }.GetC_Str() ) );
        }
    }

    // What is copied for an asset: itself first, then what it needs. Without a common root the files come from several drives.
    struct AssetFiles {
        std::vector<std::filesystem::path> mFiles{};
        std::filesystem::path mRoot{};
    };

    static auto CollectAssetFiles( const filesystem::Path &path ) -> AssetFiles {
        const auto source{ std::filesystem::canonical( path.GetPathTyped<std::filesystem::path>() ) };
        AssetFiles found{ .mFiles = { source }, .mRoot = source.parent_path() };

        for ( const auto &dependency: GetAssetDependencies( path ) ) {
            found.mFiles.push_back( dependency.GetPathTyped<std::filesystem::path>() );
        }

        // Copy only the dependency closure, never the source's entire parent
        // folder (which may be Desktop or contain the destination project itself).
        for ( const auto &file: found.mFiles ) {
            while ( !found.mRoot.empty() && !IsInsideAssetDirectory( file, found.mRoot ) ) {
                const auto parent{ found.mRoot.parent_path() };
                found.mRoot = parent == found.mRoot ? std::filesystem::path{} : parent;
            }
        }

        return found;
    }

    static auto CopyAssetFiles( const filesystem::Path &path, const AssetFiles &found, const std::filesystem::path &bundle, AssetCopyProgress *progress ) -> filesystem::Path;

    auto MakeAssetProjectLocal( const filesystem::Path &path, const filesystem::Path &assetsDirectory, AssetType type, eastl::string_view name, AssetCopyProgress *progress ) -> filesystem::Path {
        if ( assetsDirectory.IsEmpty() ) {
            MKT_THROW_INVALID_ARGUMENT( "Project-local imports require an Assets directory." );
        }
        const auto found{ CollectAssetFiles( path ) };
        const auto &source{ found.mFiles.front() };
        const auto assets{ std::filesystem::weakly_canonical( assetsDirectory.GetPathTyped<std::filesystem::path>() ) };
        if ( std::ranges::all_of( found.mFiles, [&]( const auto &file ) { return IsInsideAssetDirectory( file, assets ); } ) ) {
            return filesystem::Path{ source };
        }
        const auto category{ assets / GetAssetTypeDirectory( type ) };
        std::filesystem::create_directories( category );
        const auto folder{ name.empty() ? source.stem() : filesystem::Path{ name }.GetPathTyped<std::filesystem::path>() };
        auto bundle{ category / folder };
        for ( core::u32 suffix{ 1 }; !std::filesystem::create_directory( bundle ); ++suffix ) {
            if ( IsCopyCurrent( found.mFiles, found.mRoot, bundle ) ) {
                return filesystem::Path{ bundle / GetCopyPath( found.mFiles, 0, found.mRoot ) };
            }
            bundle = category / folder;
            bundle += "_" + std::to_string( suffix );
        }
        if ( progress != nullptr ) {
            for ( const auto &file: found.mFiles ) {
                progress->mTotal += std::filesystem::file_size( file );
            }
        }
        return CopyAssetFiles( path, found, bundle, progress );
    }

    // Copies into the new folder @p bundle, which goes again if that fails.
    static auto CopyAssetFiles( const filesystem::Path &path, const AssetFiles &found, const std::filesystem::path &bundle, AssetCopyProgress *progress ) -> filesystem::Path {
        const auto &files{ found.mFiles };
        const auto &root{ found.mRoot };
        const auto &source{ files.front() };
        try {
            std::map<std::filesystem::path, std::filesystem::path> copies{};
            for ( core::usize index{}; index < files.size(); ++index ) {
                const auto target{ bundle / GetCopyPath( files, index, root ) };
                std::filesystem::create_directories( target.parent_path() );
                if ( progress != nullptr ) {
                    CopyWithProgress( files[index], target, *progress );
                }
                else {
                    std::filesystem::copy_file( files[index], target );
                }
                copies.emplace( files[index], target );
            }
            const auto destination{ copies.at( source ) };
            if ( files.size() > 1 && ( path.GetNormalizedExtension() == "gltf" || path.GetNormalizedExtension() == "glb" ) ) {
                RewriteLocalGltfReferences( source, destination, copies );
            }
            if ( ( IsFileModel( path ) && path.GetNormalizedExtension() != "gltf" && path.GetNormalizedExtension() != "glb" ) ||
                 path.GetNormalizedExtension() == "dae" || path.GetNormalizedExtension() == "bvh" ) {
                // Binary FBX cannot be rewritten safely. Store authored references beside
                // the copied source; the Assimp import resolver prefers these local files.
                nlohmann::json remappings{ { "Files", nlohmann::json::object() } };
                for ( const auto &[original, copied]: copies ) {
                    const auto local{ std::string{ DependencyKey( copied.lexically_relative( destination.parent_path() ) ).c_str() } };
                    remappings["Files"][std::string{ DependencyKey( original ).c_str() }] = local;
                    const auto relative{ original.lexically_relative( source.parent_path() ) };
                    if ( !relative.empty() ) {
                        remappings["Files"][std::string{ DependencyKey( relative ).c_str() }] = local;
                    }
                }
                if ( std::ifstream previous{ std::filesystem::path{ source }.concat( ".mktdeps" ) }; previous ) {
                    const AssetDependencyResolver resolver{ path };
                    const auto prior = nlohmann::json::parse( previous );
                    for ( const auto &[reference, unused]: prior.at( "Files" ).items() ) {
                        const auto referenced{ resolver.GetPath( filesystem::Path{ reference.c_str() } ) };
                        if ( !referenced.IsFile() ) {
                            continue;
                        }
                        const auto resolved{ std::filesystem::canonical( referenced.GetPathTyped<std::filesystem::path>() ) };
                        if ( const auto found{ copies.find( resolved ) }; found != copies.end() ) {
                            remappings["Files"][reference] = std::string{ DependencyKey( found->second.lexically_relative( destination.parent_path() ) ).c_str() };
                        }
                    }
                }
                std::ofstream sidecar{ std::filesystem::path{ destination }.concat( ".mktdeps" ) };
                sidecar << remappings.dump( 2 );
                if ( !sidecar ) {
                    MKT_THROW_RUNTIME_ERROR( "Cannot write project-local dependency mappings." );
                }
            }
            for ( const auto &[original, copied]: copies ) {
                // Without it the next import only makes another copy.
                std::error_code error{};
                std::filesystem::last_write_time( copied, std::filesystem::last_write_time( original ), error );
            }
            return filesystem::Path{ destination };
        } catch ( ... ) {
            std::error_code cleanupError{};
            std::filesystem::remove_all( bundle, cleanupError );
            throw;
        }
    }

    // The first name in @p folder that nothing has yet.
    static auto GetFreeName( const std::filesystem::path &folder, const std::filesystem::path &name ) -> std::filesystem::path {
        auto target{ folder / name };

        for ( core::u32 suffix{ 1 }; std::filesystem::exists( target ); ++suffix ) {
            target = folder / name.stem();
            target += "_" + std::to_string( suffix );
            target += name.extension();
        }

        return target;
    }

    static auto CopyFolder( const std::filesystem::path &source, const std::filesystem::path &folder, AssetCopyProgress &progress ) -> filesystem::Path {
        if ( IsInsideAssetDirectory( folder / ".", source ) ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "'{}' can't be copied into itself.", filesystem::Path{ source }.GetC_Str() ) );
        }

        const auto target{ GetFreeName( folder, source.filename() ) };

        try {
            std::filesystem::create_directories( target );

            for ( const auto &entry: std::filesystem::recursive_directory_iterator{ source, std::filesystem::directory_options::skip_permission_denied } ) {
                const auto copy{ target / entry.path().lexically_relative( source ) };

                if ( entry.is_directory() ) {
                    std::filesystem::create_directories( copy );
                }
                else if ( entry.is_regular_file() ) {
                    CopyWithProgress( entry.path(), copy, progress );
                }
            }
        } catch ( ... ) {
            std::error_code cleanupError{};
            std::filesystem::remove_all( target, cleanupError );
            throw;
        }

        return filesystem::Path{ target };
    }

    auto GetAssetCopyBytes( const filesystem::Path &path ) -> core::u64 {
        const auto source{ path.GetPathTyped<std::filesystem::path>() };
        core::u64 bytes{};

        if ( std::filesystem::is_directory( source ) ) {
            for ( const auto &entry: std::filesystem::recursive_directory_iterator{ source, std::filesystem::directory_options::skip_permission_denied } ) {
                bytes += entry.is_regular_file() ? entry.file_size() : 0;
            }

            return bytes;
        }

        for ( const auto &file: CollectAssetFiles( path ).mFiles ) {
            bytes += std::filesystem::file_size( file );
        }

        return bytes;
    }

    auto CopyAssetInto( const filesystem::Path &path, const filesystem::Path &folder, AssetCopyProgress &progress ) -> filesystem::Path {
        // Exporters often call the model "scene"; its folder then says what it is.
        static constexpr std::string_view kGenericStem{ "scene" };

        const auto target{ std::filesystem::weakly_canonical( folder.GetPathTyped<std::filesystem::path>() ) };
        const auto source{ std::filesystem::canonical( path.GetPathTyped<std::filesystem::path>() ) };

        if ( source.parent_path() == target ) {
            return filesystem::Path{ source };
        }

        std::filesystem::create_directories( target );

        if ( std::filesystem::is_directory( source ) ) {
            return CopyFolder( source, target, progress );
        }

        const auto found{ CollectAssetFiles( path ) };

        if ( found.mFiles.size() == 1 ) {
            const auto copy{ GetFreeName( target, source.filename() ) };

            try {
                CopyWithProgress( source, copy, progress );
            } catch ( ... ) {
                std::error_code cleanupError{};
                std::filesystem::remove( copy, cleanupError );
                throw;
            }

            return filesystem::Path{ copy };
        }

        const auto bundle{ GetFreeName( target, source.stem() == kGenericStem ? source.parent_path().filename() : source.stem() ) };
        std::filesystem::create_directories( bundle );
        return CopyAssetFiles( path, found, bundle, &progress );
    }
}
