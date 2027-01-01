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
#include <filesystem>

#include <Assets/Prefab.hh>
#include <Core/Exception.hh>
#include <Filesystem/File.hh>
#include <Filesystem/FileService.hh>
#include <Logging/Logger.hh>
#include <Scene/PrefabLinks.hh>
#include <Scene/SkyUpgrade.hh>
#include <Scene/World.hh>

namespace mikoto::asset {

    Prefab::Prefab( eastl::string_view name, bool compressOnSave )
        : mName{ name },
          mCompressionEnabled{ compressOnSave } {
    }

    auto Prefab::SetName( eastl::string_view name ) -> void {
        mName = name;

        if ( HasContents() ) {
            mData.mArchive.mDocument["Scene"] = std::string{ name.data(), name.size() };
        }
    }

    auto Prefab::SetCompressionEnabled( bool enabled ) -> void {
        mCompressionEnabled = enabled;
    }

    auto Prefab::Capture( const scene::World &source, const scene::Actor &root, const bool keepsLink ) -> void {
        auto archive{ source.CaptureHierarchy( root, keepsLink ) };
        archive.mDocument["Scene"] = mName.c_str();
        mData.mArchive = eastl::move( archive );
    }

    auto Prefab::SetContents( scene::ActorArchive archive ) -> void {
        archive.mDocument["Scene"] = std::string{ mName.data(), mName.size() };
        archive.RebuildMetadata();
        mData.mArchive = eastl::move( archive );
    }

    auto Prefab::Instantiate( scene::World &destination, const PrefabInstantiateDescription &description ) const -> scene::Actor * {
        return destination.InstantiateHierarchy( mData.mArchive, description.mParent, description.mRootTransform, description.mActorIDs );
    }

    auto Prefab::Clear() -> void {
        mData = {};
    }

    auto Prefab::GetName() const -> eastl::string_view {
        return mName;
    }

    auto Prefab::HasContents() const -> bool {
        return mData.mArchive.mActorCount != 0;
    }

    auto Prefab::GetLinkedPrefabs() const -> std::vector<filesystem::Path> {
        std::vector<filesystem::Path> prefabs{};
        const yaml::Node &document{ mData.mArchive.mDocument };

        for ( const auto &object: document["Objects"] ) {
            for ( const auto &prefab: scene::FindLinkedPrefabs( object ) ) {
                prefabs.push_back( prefab );
            }
        }

        return prefabs;
    }

    auto Prefab::GetActorCount() const -> core::usize {
        return mData.mArchive.mActorCount;
    }

    auto Prefab::IsCompressionEnabled() const -> bool {
        return mCompressionEnabled;
    }

    auto Prefab::GetSavePath( const filesystem::Path &filename ) const -> filesystem::Path {
        if ( filename.IsEmpty() ) {
            MKT_THROW_INVALID_ARGUMENT( "Cannot save a prefab to an empty path." );
        }

        auto native{ filename.GetPathTyped<std::filesystem::path>() };

        if ( filename.GetNormalizedExtension() == "zst" ) {
            native.replace_extension();
        }

        native.replace_extension( ".mktprefab" );

        if ( mCompressionEnabled ) {
            native += ".zst";
        }

        return filesystem::Path{ native };
    }

    auto Prefab::Serialize( const filesystem::Path &filename ) const -> void {
        Serialize( filesystem::FileService::Get()->CreateNewFile( GetSavePath( filename ) ) );
    }

    auto Prefab::Serialize( filesystem::FileHandle file ) const -> void {
        if ( file.IsEmpty() || !HasContents() ) {
            MKT_THROW_INVALID_ARGUMENT( "Select a destination and capture a prefab hierarchy before saving." );
        }

        const auto target{ GetSavePath( file->GetPath() ) };

        if ( target != file->GetPath() ) {
            Serialize( target );
            return;
        }

        yaml::Emitter emitter{};
        emitter << mData.mArchive.GetStorageDocument( target, true );

        if ( !emitter.good() ) {
            MKT_THROW_RUNTIME_ERROR( "Could not encode the prefab archive." );
        }

        file->Write( emitter.c_str(), mCompressionEnabled ? filesystem::FileCompression::eZstd : filesystem::FileCompression::eNone );
        // Saving establishes the source link for subsequent in-memory instantiations.
        mData.mArchive.mSourcePath = target.ToAbsolute();
        scene::PrefabFiles::Get().Forget( target );
        mData.mArchive.mRevision = scene::PrefabFiles::Get().Load( target )->mRevision;
    }

    auto Prefab::Deserialize( const filesystem::Path &filename ) -> void {
        if ( !filename.Exists() ) {
            MKT_THROW_INVALID_ARGUMENT( "Prefab file does not exist." );
        }

        // Its instances follow the file, unless an old editor wrote it with several roots.
        const auto source{ filename.ToAbsolute() };
        Deserialize( filesystem::FileHandle::New( source ) );

        try {
            const auto prefab{ scene::PrefabFiles::Get().Load( source ) };
            mData.mArchive.mDocument.reset( scene::MakePrefabDocument( *prefab ) );
            mData.mArchive.mRevision = prefab->mRevision;
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_WARN( "Instances of {} won't follow it: {}", source.GetC_Str(), error.what() );
        }
    }

    auto Prefab::Deserialize( filesystem::FileHandle file ) -> void {
        if ( file.IsEmpty() ) {
            MKT_THROW_INVALID_ARGUMENT( "No prefab file selected." );
        }

        constexpr core::usize kMaximumPrefabBytes{ 1024ull * 1024 * 1024 };
        scene::ActorArchive archive{};
        archive.mDocument = core::YamlParser::Parse( file->GetDecodedContents( kMaximumPrefabBytes ) );
        archive.mSourcePath = file->GetPath().ToAbsolute();
        scene::ExpandPrefabs( archive.mDocument, archive.mSourcePath );

        if ( archive.mDocument["RelativeAssetPaths"].as<bool>( false ) ) {
            scene::World::ConvertSceneAssetPaths( archive.mDocument, archive.mSourcePath, false );
            archive.mDocument["RelativeAssetPaths"] = false;
        }

        scene::UpgradeSky( archive.mDocument, false );
        archive.RebuildMetadata();
        eastl::string name{ archive.mDocument["Scene"].as<std::string>( "Prefab" ).c_str() };
        mData.mArchive = eastl::move( archive );
        mName = eastl::move( name );
        mCompressionEnabled = file->GetCompression() == filesystem::FileCompression::eZstd;
    }

    Prefab::~Prefab() = default;

}// namespace mikoto::asset
