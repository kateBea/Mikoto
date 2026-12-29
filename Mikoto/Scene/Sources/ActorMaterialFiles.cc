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

#include <filesystem>
#include <functional>
#include <string>

#include <EASTL/string_view.h>

#include <Assets/AssetRegistryService.hh>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Filesystem/File.hh>
#include <Filesystem/FileService.hh>

#include <Material/Utility.hh>

#include <Scene/ActorMaterialFiles.hh>
#include <Scene/Component.hh>

namespace mikoto::scene {

    ActorMaterialFiles::ActorMaterialFiles( const filesystem::Path &sceneFile, bool copyMaterials )
        : mSceneFile{ sceneFile },
          mCopyMaterials{ copyMaterials } {
    }

    ActorMaterialFiles::ActorMaterialFiles( eastl::vector<material::MaterialHandle> &materials )
        : mCapturedMaterials{ &materials } {
    }

    auto ActorMaterialFiles::SetRetainedMaterials( const eastl::vector<material::MaterialHandle> *materials ) -> void {
        mRetainedMaterials = materials;
    }

    auto ActorMaterialFiles::SetSharedMaterialAssets( bool enabled ) -> void {
        mShareMaterialAssets = enabled;
    }

    auto ActorMaterialFiles::Save( const material::MaterialHandle &material ) -> filesystem::Path {
        if ( const auto found{ mSaved.find( material.GetPtr() ) }; found != mSaved.end() ) {
            return found->second;
        }

        if ( mCapturedMaterials ) {
            const filesystem::Path path{ string::Format( "{}{}", kRetainedPrefix, mCapturedMaterials->size() ) };
            mCapturedMaterials->push_back( material );
            mSaved.emplace( material.GetPtr(), path );
            return path;
        }

        auto source{ mCopyMaterials ? material::CloneMaterial( *material ) : material };
        const auto path{ mCopyMaterials ? CreatePath() : material::GetMaterialSavePath( *source, mSceneFile ) };
        std::filesystem::create_directories( path.GetDirectory().GetPathTyped<std::filesystem::path>() );
        source->Serialize( path );
        mSaved.emplace( material.GetPtr(), path );
        return path;
    }

    auto ActorMaterialFiles::Load( const yaml::Node &reference ) -> material::MaterialHandle {
        const filesystem::Path path{ reference["MaterialPath"].as<std::string>().c_str() };
        const std::string_view text{ path.GetC_Str() };

        if ( text.starts_with( kRetainedPrefix ) ) {
            const auto index{ std::stoull( std::string{ text.substr( kRetainedPrefix.size() ) } ) };

            if ( !mRetainedMaterials || index >= mRetainedMaterials->size() ) {
                MKT_THROW_RUNTIME_ERROR( "Missing retained prefab material." );
            }

            return ( *mRetainedMaterials )[index];
        }

        const eastl::string key{ path.ToAbsolute().GetC_Str() };

        if ( const auto found{ mLoaded.find( key ) }; found != mLoaded.end() ) {
            return found->second;
        }

        material::MaterialHandle material{};

        if ( mShareMaterialAssets ) {
            // Prefab instances share file-backed material assets through the normal
            // registry cache. World replacement keeps its existing snapshot policy.
            const auto materialAsset{ asset::AssetRegistryService::Get()->LoadNow<asset::Material>( path ).Get() };

            if ( !materialAsset ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot load the prefab material asset." );
            }

            material = materialAsset->GetResource();
        }
        else {
            material = material::LoadMaterial( filesystem::FileHandle::New( path ) );
        }

        mLoaded.emplace( key, material );
        return material;
    }

    auto ActorMaterialFiles::ImportLegacy( const yaml::Node &data, const char *type ) -> material::MaterialHandle {
        // Migrate the old envelope unchanged; only the material interprets its properties.
        yaml::Node root{};

        if ( data["Version"] && data["Material"] ) {
            root = yaml::Clone( data );
        }
        else {
            root["Version"] = material::kMaterialFileVersion;
            root["Type"] = type;
            root["Name"] = data["Name"].as<std::string>( type );
            root["Material"] = yaml::Clone( data );
        }

        const auto path{ CreatePath() };
        yaml::Emitter emitter{};
        emitter << root;

        if ( !emitter.good() ) {
            MKT_THROW_RUNTIME_ERROR( "Could not migrate embedded scene material." );
        }

        filesystem::FileHandle file{ filesystem::FileService::Get()->CreateNewFile( path ) };

        if ( file.IsEmpty() ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot open migrated scene material for writing." );
        }

        file->Write( emitter.c_str() );
        return material::LoadMaterial( file );
    }

    auto ActorMaterialFiles::CreatePath() const -> filesystem::Path {
        const auto directory{ material::GetMaterialAssetDirectory( mSceneFile ).GetPathTyped<std::filesystem::path>() };
        std::filesystem::create_directories( directory );
        // Prefab/Play copies need stable names on repeated saves, with distinct
        // owner identities now that their files share a directory.
        if ( mCopyMaterials ) {
            const auto absolute{ mSceneFile.ToAbsolute().GetPathTyped<std::filesystem::path>() };
            const auto relative{ absolute.lexically_relative( directory.parent_path() ) };
            const auto identity{ std::hash<std::filesystem::path>{}( relative.empty() ? absolute : relative ) };
            const auto name{ string::Format( "Material_{}_{}.mktmtl", identity, mSaved.size() ) };
            return filesystem::Path{ directory / name.c_str() };
        }
        for ( ;; ) {
            const auto name{ string::Format( "{}.mktmtl", core::as<core::u64>( math::random::Guid{} ) ) };
            const filesystem::Path path{ directory / name.c_str() };
            if ( !path.Exists() ) {
                return path;
            }
        }
    }
}// namespace mikoto::scene
