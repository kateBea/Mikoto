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

#include <mutex>

#include <EASTL/utility.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Service.hh>
#include <Core/Profiler.hh>

#include <Filesystem/FileSystem.hh>
#include <Filesystem/FileService.hh>

#include <Animation/AnimationWorld.hh>

#include <Scene/Components/AudioRuntime.hh>
#include <Scene/SceneManager.hh>
#include <Scene/SpriteSheet.hh>
#include <Scene/Systems/SceneSystems.hh>

namespace mikoto::scene {

    auto SceneManager::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        // Before any world exists: every world installs the registered systems.
        RegisterSceneSystems();
        mScenes.reserve( 10 );

        mIsInitialized = true;
    }

    auto SceneManager::Shutdown() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mIsInitialized ) {
            return;
        }

        mScenes.clear();
        mRetiredScenes.clear();

        // Sheets are kept for all worlds, and hold textures of the GPU Device, which goes after this.
        SpriteSheet::Clear();

        UnregisterSceneSystems();

        mIsInitialized = false;
    }

    auto SceneManager::LoadFromDisk() -> World* {
        MKT_BEGIN_PROFILER();
        // File filters
        const std::initializer_list<filesystem::FileDialogPair> filters{
            { "Mikoto Scene", "mktscn,mktscn.zst" },
            { "Mikoto Project", "mktprj" }
        };

        const filesystem::Path savePath{ OpenFileDialog( filters ) };
        return Load( savePath );
    }

    auto SceneManager::Load( const filesystem::Path& path ) -> World* {
        MKT_BEGIN_PROFILER();

        if ( path.IsEmpty() ) {
            return nullptr;
        }

        auto deserialized{ mSerializer.Deserialize( path ) };

        if ( deserialized.IsEmpty() ) {
            return nullptr;
        }

        const eastl::string name{ deserialized.As<World>()->GetName() };
        return Register( name, eastl::move( deserialized ) );
    }

    auto SceneManager::Save( const World* scene, const filesystem::Path& path ) -> void {
        MKT_BEGIN_PROFILER();
        mSerializer.Serialize( scene, path );
    }

    auto SceneManager::SaveToDisk( const World* scene ) -> void {
        MKT_BEGIN_PROFILER();
        const bool compressed{ scene->IsCompressionEnabled() };
        const std::initializer_list<filesystem::FileDialogPair> filters{
            { "Mikoto Scene", compressed ? "mktscn.zst" : "mktscn" }
        };

        const filesystem::Path savePath{ SaveFileDialog( compressed ? "Scene.mktscn.zst" : "Scene.mktscn", filters ) };

        if ( !savePath.IsEmpty() ) {
            Save( scene, savePath );
        }
    }

    auto SceneManager::CreateScene( eastl::string_view name, bool compressOnSave ) -> World* {
        MKT_BEGIN_PROFILER();
        return Register( name, WorldHandle::New( name, compressOnSave ) );
    }

    auto SceneManager::GetByName( const eastl::string_view name ) -> World* {
        MKT_BEGIN_PROFILER();
        return mScenes.at( name.data() ).GetPtr();
    }

    auto SceneManager::Unload( World* scene ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !scene ) {
            return;
        }

        std::lock_guard lock{ mSceneRegisterMutex };

        for ( auto it{ mScenes.begin() }; it != mScenes.end(); ++it ) {
            if ( it->second.GetPtr() != scene ) {
                continue;
            }

            scene->SetState( WorldState::eIdle );
            // A pending import may keep this scene alive briefly. It must no
            // longer animate or play audio while awaiting main-thread cleanup.
            for ( auto [entity, component]: scene->GetRegistry().view<AnimatorComponent>().each() ) {
                if ( auto* animator{ scene->GetAnimation().Find( component.GetAnimatorID() ) } ) {
                    animator->SetSuspended( true );
                }
            }

            for ( auto [entity, voice]: scene->GetRegistry().view<AudioVoice>().each() ) {
                if ( auto source{ voice.GetSource() } ) {
                    source->Stop();
                }
            }

            mRetiredScenes.push_back( eastl::move( it->second ) );
            mScenes.erase( it );
            return;
        }
    }

    auto SceneManager::CollectRetiredScenes() -> void {
        MKT_BEGIN_PROFILER();
        std::lock_guard lock{ mSceneRegisterMutex };

        for ( auto it{ mRetiredScenes.begin() }; it != mRetiredScenes.end(); ) {
            if ( ( *it )->GetRefCount() == 1 ) {
                it = mRetiredScenes.erase( it );
            }
            else {
                ++it;
            }
        }
    }

    auto SceneManager::Register( const eastl::string_view name, WorldHandle scene ) -> World* {
        MKT_BEGIN_PROFILER();
        std::lock_guard lock{ mSceneRegisterMutex };

        // Loading a saved scene while its source is still open must not discard the newly loaded scene.
        eastl::string uniqueName{ name };

        for ( core::u32 suffix = 1; mScenes.contains( uniqueName ); ++suffix ) {
            uniqueName = string::Format( "{} ({})", name, suffix );
        }
        // Only the manager key is unique; preserve the name stored in the scene.

        const auto [it, success]{
            mScenes.try_emplace( uniqueName, eastl::move( scene ) )
        };

        if ( success ) {
            return it->second.GetPtr();
        }

        return nullptr;
    }
}// namespace Mikoto
