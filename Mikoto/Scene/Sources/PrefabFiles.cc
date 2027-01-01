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
#include <system_error>

#include <EASTL/span.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Filesystem/File.hh>

#include <Memory/HeapAllocator.hh>

#include <Scene/Actor.hh>
#include <Scene/ActorArchive.hh>
#include <Scene/Component.hh>
#include <Scene/PrefabFiles.hh>
#include <Scene/PrefabLinks.hh>
#include <Scene/SkyUpgrade.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    using namespace mikoto::core;

    namespace fs = std::filesystem;

    static constexpr usize kMostPrefabBytes{ 1024ull * 1024 * 1024 };

    MKT_NODISCARD static auto GetWriteTime( const fs::path &file ) -> fs::file_time_type {
        std::error_code error{};
        const auto time{ fs::last_write_time( file, error ) };
        return error ? fs::file_time_type::min() : time;
    }

    auto PrefabFiles::Get() -> PrefabFiles & {
        static PrefabFiles sFiles{};
        return sFiles;
    }

    auto PrefabFiles::GetKey( const filesystem::Path &path ) -> fs::path {
        std::error_code error{};
        const auto file{ fs::weakly_canonical( path.GetPathTyped<fs::path>(), error ) };
        return error ? fs::absolute( path.GetPathTyped<fs::path>() ).lexically_normal() : file;
    }

    auto PrefabFiles::Load( const filesystem::Path &path ) -> PrefabFileHandle {
        const std::scoped_lock lock{ mMutex };
        return LoadLocked( GetKey( path ) );
    }

    auto PrefabFiles::Find( const filesystem::Path &path, const u32 revision ) -> PrefabFileHandle {
        const std::scoped_lock lock{ mMutex };
        const auto key{ GetKey( path ) };

        if ( const auto entry{ mEntries.find( key ) }; entry != mEntries.end() ) {
            const auto &readings{ entry->second.mReadings };
            const auto found{ std::find_if( readings.begin(), readings.end(), [revision]( const PrefabFileHandle &prefab ) { return prefab->mRevision == revision; } ) };

            if ( found != readings.end() ) {
                return *found;
            }
        }

        return LoadLocked( key );
    }

    auto PrefabFiles::LoadLocked( const fs::path &file ) -> PrefabFileHandle {
        if ( const auto entry{ mEntries.find( file ) }; entry != mEntries.end() && entry->second.mLatest ) {
            return entry->second.mLatest;
        }

        if ( std::find( mOpen.begin(), mOpen.end(), file ) != mOpen.end() ) {
            throw std::runtime_error{ "The prefab " + file.string() + " is a part of itself." };
        }

        mOpen.push_back( file );
        std::shared_ptr<PrefabFile> prefab{};

        // Before it is read, so that a change meanwhile isn't missed.
        const auto written{ GetWriteTime( file ) };

        try {
            prefab = Read( file );
        } catch ( ... ) {
            mOpen.pop_back();
            throw;
        }

        mOpen.pop_back();
        prefab->mRevision = ++mRevision;

        auto &entry{ mEntries[file] };
        entry.mLatest = prefab;
        entry.mReadings.push_back( prefab );
        entry.mParts.clear();

        for ( const auto &part: prefab->mParts ) {
            entry.mParts.push_back( { .mFile = part, .mWritten = part == file ? written : GetWriteTime( part ) } );
        }

        return prefab;
    }

    auto PrefabFiles::Read( const fs::path &file ) -> std::shared_ptr<PrefabFile> {
        MKT_BEGIN_PROFILER();
        const memory::AllocationScope memoryOwner{ "Scene/Documents" };

        if ( !fs::is_regular_file( file ) ) {
            throw std::runtime_error{ "The prefab " + file.string() + " doesn't exist." };
        }

        auto prefab{ std::make_shared<PrefabFile>() };
        prefab->mPath = filesystem::Path{ file };

        auto document{ YamlParser::Parse( filesystem::FileHandle::New( prefab->mPath )->GetDecodedContents( kMostPrefabBytes ) ) };

        if ( document["RelativeAssetPaths"].as<bool>( false ) ) {
            World::ConvertSceneAssetPaths( document, prefab->mPath, false );
        }

        ExpandPrefabs( document, prefab->mPath );
        UpgradeSky( document, false );

        ActorArchive archive{};
        archive.mDocument.reset( document );
        archive.RebuildMetadata();

        if ( document["Objects"].size() != 1 ) {
            throw std::runtime_error{ "The prefab " + file.string() + " has several roots. Save it again first." };
        }

        prefab->mName = document["Scene"].as<std::string>( "Prefab" );
        prefab->mRoot.reset( document["Objects"][0] );
        prefab->mRootID = archive.mRootActorID;
        prefab->mMaterials = GetMaterialFiles( document, prefab->mPath );
        prefab->mParts.push_back( file );

        for ( const auto &part: FindLinkedPrefabs( prefab->mRoot ) ) {
            try {
                const auto inside{ LoadLocked( GetKey( part ) ) };
                prefab->mParts.insert( prefab->mParts.end(), inside->mParts.begin(), inside->mParts.end() );
            } catch ( const std::exception & ) {
                // It may come later, and is looked for then.
                prefab->mParts.push_back( GetKey( part ) );
            }
        }

        return prefab;
    }

    auto PrefabFiles::GetAsWritten( const PrefabFileHandle &prefab ) -> PrefabFileHandle {
        const std::scoped_lock lock{ mMutex };

        if ( const auto found{ mAsWritten.find( prefab.get() ) }; found != mAsWritten.end() ) {
            return found->second;
        }

        MKT_BEGIN_PROFILER();
        ActorArchive archive{};
        archive.mDocument.reset( MakePrefabDocument( *prefab ) );
        archive.mSourcePath = prefab->mPath;
        archive.mRevision = prefab->mRevision;

        auto world{ WorldHandle::New( "Prefab" ) };
        const auto *root{ world->InstantiateHierarchy( archive ) };
        const u64 rootID{ root->GetComponent<TagComponent>().GetGuid() };
        const auto cell{ world->CaptureCell( eastl::span<const u64>{ &rootID, 1 } ) };

        ActorIds fileIds{};

        for ( const auto &actor: root->GetComponent<PrefabInstanceComponent>().GetActors() ) {
            fileIds.emplace( actor.mActor, actor.mFile );
        }

        auto result{ std::make_shared<PrefabFile>( *prefab ) };
        result->mMaterials = GetMaterialFiles( cell, prefab->mPath );
        result->mRoot.reset( yaml::Clone( cell.mDocument["Objects"][0] ) );
        MapPrefabActors( result->mRoot, fileIds );
        result->mRoot.remove( "PrefabInstanceComponent" );

        if ( const auto link{ std::as_const( prefab->mRoot )["PrefabInstanceComponent"] } ) {
            result->mRoot["PrefabInstanceComponent"] = yaml::Clone( link );
        }

        mAsWritten.emplace( prefab.get(), result );
        return result;
    }

    auto PrefabFiles::ForgetChanged() -> bool {
        const std::scoped_lock lock{ mMutex };
        bool hasForgotten{};

        for ( auto &[file, entry]: mEntries ) {
            const bool isOld{ std::any_of( entry.mParts.begin(), entry.mParts.end(), []( const Part &part ) { return GetWriteTime( part.mFile ) != part.mWritten; } ) };

            if ( entry.mLatest && isOld ) {
                entry.mLatest.reset();
                hasForgotten = true;
            }
        }

        return hasForgotten;
    }

    auto PrefabFiles::Forget( const filesystem::Path &path ) -> void {
        const std::scoped_lock lock{ mMutex };
        const auto key{ GetKey( path ) };

        for ( auto &[file, entry]: mEntries ) {
            if ( std::any_of( entry.mParts.begin(), entry.mParts.end(), [&key]( const Part &part ) { return part.mFile == key; } ) ) {
                entry.mLatest.reset();
            }
        }
    }

    auto PrefabFiles::Contains( const filesystem::Path &whole, const filesystem::Path &part ) -> bool {
        const std::scoped_lock lock{ mMutex };
        const auto key{ GetKey( part ) };

        try {
            const auto prefab{ LoadLocked( GetKey( whole ) ) };
            return std::find( prefab->mParts.begin(), prefab->mParts.end(), key ) != prefab->mParts.end();
        } catch ( const std::exception & ) {
            return false;
        }
    }
}// namespace mikoto::scene
