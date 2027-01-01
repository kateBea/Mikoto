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
#include <array>
#include <cmath>
#include <exception>
#include <filesystem>
#include <limits>
#include <memory>
#include <ranges>
#include <utility>

#include <ankerl/unordered_dense.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <SDL3/SDL_filesystem.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/hash_map.h>
#include <EASTL/utility.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/compatibility.hpp>

#include <Theme/PopupStyle.hh>

#include <Animation/AnimationWorld.hh>

#include <Application/ProjectCreationDialog.hh>
#include <Application/StarterWorld.hh>

#include <Assets/AssetRegistryService.hh>
#include <Assets/ImageProcessing.hh>
#include <Assets/Utility.hh>

#include <Core/Core.hh>
#include <Core/CVar.hh>
#include <Core/DateTime.hh>
#include <Engine/Engine.hh>
#include <Core/Exception.hh>
#include <Text/LocalizationService.hh>
#include <Core/Profiler.hh>

#include <Filesystem/File.hh>
#include <Filesystem/FileService.hh>
#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Logging/Logger.hh>

#include <Material/SkyboxMaterial.hh>
#include <Material/SurfaceMaterial.hh>
#include <Material/VolumeMaterial.hh>

#include <Math/Math.hh>

#include <Physics/PhysicSystem.hh>

#include <Platform/ActionManager.hh>
#include <Platform/CoreEvents.hh>
#include <Platform/InputSystem.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Gui/CanvasInput.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Utility.hh>

#include <Scene/Component.hh>
#include <Threading/TaskService.hh>

#include <Scene/World.hh>
#include <Scene/SceneManager.hh>

#if defined( MIKOTO_EDITOR_TRACY_VIEWER )
#endif
#include <Application/RenderOutputViews.hh>
#include <Application/EditorState.hh>
#include <Application/RendererTools.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::platform;
    using namespace mikoto::renderer;
    using namespace mikoto::renderer::rhi;

    auto EditorState::GetPrefab( PrefabModelType model ) -> asset::ModelHandle {
        MKT_BEGIN_PROFILER();
        const auto prefab{ mPrefabs.find( model ) };
        return prefab != mPrefabs.end() ? prefab->second.mRequest.GetIfReady() : asset::ModelHandle{};
    }

    auto EditorState::LoadPrefabNow( PrefabModelType model ) -> asset::ModelHandle {
        MKT_BEGIN_PROFILER();

        if ( auto resident{ GetPrefab( model ) } ) {
            return resident;
        }

        const auto prefab{ mPrefabs.find( model ) };
        return prefab != mPrefabs.end() ? asset::AssetRegistryService::Get()->LoadNow<asset::Model>( prefab->second.mReference.GetPath() ).Get() : asset::ModelHandle{};
    }

    auto EditorState::GetPrefabReference( PrefabModelType model ) const -> asset::AssetRef<asset::Model> {
        return mPrefabs.at( model ).mReference;
    }

    auto EditorState::UpdatePrefabs() -> void {
        for ( auto &[type, prefab]: mPrefabs ) {
            // Import-policy changes invalidate requests; acquire the replacement entry.
            if ( prefab.mRequest.GetState() != asset::AssetState::eUnloaded ) {
                continue;
            }

            // Basic types get priorityzed
            const bool primitive{
                type == PrefabModelType::eCube ||
                type == PrefabModelType::eSphere ||
                type == PrefabModelType::eCylinder ||
                type == PrefabModelType::eCone
            };

            const auto priority{ primitive ? asset::LoadPriority::eCritical : asset::LoadPriority::eBackground };
            prefab.mRequest = asset::AssetRegistryService::Get()->Load<asset::Model>( prefab.mReference, asset::ModelLoadDescription{ .mPriority = priority } );
        }
    }

    auto EditorState::SelectEntity( scene::Actor *entity ) -> void {
        MKT_BEGIN_PROFILER();
        mSelectedEntityIDs.clear();
        mSelectedEntity = entity;
        mSelectedEntityID = 0;

        BumpRevision();
        mTransformEditRejected = false;

        if ( mEditorRenderer ) {
            GetPicking( *mEditorRenderer ).CancelPick();
        }

        ValidateSelection();

        if ( mSelectedEntity ) {
            mSelectedEntityID = mSelectedEntity->GetComponent<scene::TagComponent>().GetGuid();

            if ( mSelectedEntity->HasComponent<scene::LandscapeComponent>() ) {
                SetCurrentTerrain( *mSelectedEntity );
            }

            if ( mSelectedEntity->HasComponent<scene::TilemapComponent>() ) {
                mCurrentTilemapID = mSelectedEntityID;
            }

            // An element is picked in one canvas only.
            if ( mSelectedEntity->HasComponent<scene::CanvasComponent>() && mCurrentCanvasID != mSelectedEntityID ) {
                mCurrentCanvasID = mSelectedEntityID;
                mCanvasElement = renderer::kInvalidCanvasElement;
            }
        }

        if ( mSelectedEntityID ) {
            mSelectedEntityIDs.push_back( mSelectedEntityID );
        }
    }

    auto EditorState::SetCurrentTerrain( const scene::Actor &terrain ) -> void {
        mCurrentTerrainID = terrain.GetComponent<scene::TagComponent>().GetGuid();
    }

    auto EditorState::GetCurrentTerrain() const -> scene::Actor * {
        if ( !mActiveScene ) {
            return nullptr;
        }

        if ( auto *terrain{ mActiveScene->FindByID( mCurrentTerrainID ) }; terrain && terrain->HasComponent<scene::LandscapeComponent>() ) {
            return terrain;
        }

        // The registry goes from the newest to the oldest.
        scene::Actor *first{};

        for ( auto [entity, landscape, tag]: mActiveScene->GetRegistry().view<scene::LandscapeComponent, scene::TagComponent>().each() ) {
            first = mActiveScene->FindByID( tag.GetGuid() );
        }

        return first;
    }

    // The actor with this ID while it has such a component, or else the scene's first one.
    template<typename Component>
    static auto FindCurrent( scene::World *world, const core::u64 id ) -> scene::Actor * {
        if ( !world ) {
            return nullptr;
        }

        if ( auto *current{ world->FindByID( id ) }; current && current->HasComponent<Component>() ) {
            return current;
        }

        // The registry goes from the newest to the oldest.
        core::u64 first{};

        for ( const auto [entity, component, tag]: world->GetRegistry().view<Component, scene::TagComponent>().each() ) {
            first = tag.GetGuid();
        }

        return first ? world->FindByID( first ) : nullptr;
    }

    auto EditorState::GetCurrentTilemap() const -> scene::Actor * {
        return FindCurrent<scene::TilemapComponent>( mActiveScene, mCurrentTilemapID );
    }

    auto EditorState::GetCurrentCanvas() const -> scene::Actor * {
        return FindCurrent<scene::CanvasComponent>( mActiveScene, mCurrentCanvasID );
    }

    auto EditorState::SelectEntities( const eastl::vector<core::u64> &ids, bool append ) -> void {
        auto selection{ append ? mSelectedEntityIDs : eastl::vector<core::u64>{} };
        ankerl::unordered_dense::set<core::u64> selected{ selection.begin(), selection.end() };

        for ( const auto id: ids ) {
            if ( mActiveScene && mActiveScene->FindByID( id ) && selected.insert( id ).second ) {
                selection.push_back( id );
            }
        }

        SelectEntity( selection.empty() ? nullptr : mActiveScene->FindByID( selection.front() ) );

        mSelectedEntityIDs = eastl::move( selection );
    }

    auto EditorState::SelectAll() -> void {
        if ( !mActiveScene ) {
            return;
        }

        eastl::vector<core::u64> ids{};
        ids.reserve( mActiveScene->GetActors().size() );

        for ( const auto &entry: mActiveScene->GetActors() ) {
            if ( !mOpenPrefab.mSurroundings.contains( entry.first ) ) {
                ids.push_back( entry.first );
            }
        }

        SelectEntities( ids );
    }

    auto EditorState::GetFocusedUndo() -> UndoHistory & {
        return mFocusedUndo ? *mFocusedUndo : mUndo;
    }

    auto EditorState::HasWorkspace() const -> bool {
        MKT_BEGIN_PROFILER();
        return mHasProject || mViewerMode;
    }

    auto EditorState::ValidateSelection() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mSelectedEntity ) {
            return;
        }

        // After initial ownership validation the GUID is known. Avoid scanning
        // the whole scene every update; compare pointers without dereferencing
        // the selected entity, which may already have been destroyed.
        if ( mActiveScene && mSelectedEntityID && mActiveScene->FindByID( mSelectedEntityID ) == mSelectedEntity ) {
            return;
        }

        bool exists = false;

        if ( mActiveScene ) {
            for ( const auto &[id, entity]: mActiveScene->GetActors() ) {
                if ( entity.get() == mSelectedEntity && ( mSelectedEntityID == 0 || id == mSelectedEntityID ) ) {
                    exists = true;
                    break;
                }
            }
        }

        // Compare ownership before dereferencing a pointer whose entity may have been destroyed.
        if ( !exists ) {
            mSelectedEntity = nullptr;
            mSelectedEntityID = 0;
            BumpRevision();

            if ( mEditorRenderer ) {
                GetPicking( *mEditorRenderer ).CancelPick();
            }
        }
    }

    auto EditorState::RefreshSelection() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mActiveScene ) {
            return;
        }

        eastl::erase_if( mSelectedEntityIDs, [this]( core::u64 id ) {
            return !mActiveScene->FindByID( id );
        } );

        if ( !mSelectedEntity && !mSelectedEntityIDs.empty() ) {
            mSelectedEntityID = mSelectedEntityIDs.front();
            mSelectedEntity = mActiveScene->FindByID( mSelectedEntityID );
        }
    }

    auto CollectActorTree( const scene::World &world, core::u64 root ) -> eastl::vector<core::u64> {
        eastl::vector<core::u64> ids{ root };

        // The list is its own queue: each actor adds its children behind it.
        for ( core::usize index{}; index < ids.size(); ++index ) {
            if ( const auto *actor{ world.FindByID( ids[index] ) } ) {
                for ( const auto child: actor->GetComponent<scene::RelationComponent>().GetChildren() ) {
                    ids.push_back( child );
                }
            }
        }

        return ids;
    }
}// namespace mikoto::editor
