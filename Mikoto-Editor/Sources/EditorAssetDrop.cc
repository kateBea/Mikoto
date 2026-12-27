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
#include <Application/SceneUndo.hh>
#include <Application/StarterWorld.hh>

#include <Assets/AssetRegistryService.hh>
#include <Assets/ImageProcessing.hh>
#include <Assets/Impostor.hh>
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
#include <Layers/EditorLayer.hh>

#include <Layers/EditorWidgets.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::platform;
    using namespace mikoto::renderer;
    using namespace mikoto::renderer::rhi;

    auto EditorAssetDrop::HandleContentDropped( const ContentDroppedEvent &event ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mContext.mEditorState->mRuntimeActive ) {
            return;
        }

        // Projects and scenes can open from the launcher and take priority over asset imports.
        if ( OpenDroppedWorkspace( event ) || !mContext.mEditorState->HasWorkspace() ) {
            return;
        }

        auto &upload{ mContext.mEditorState->mUploadContext };
        upload.mUploadOnGoing = true;

        for ( const auto &content: event.GetContents() ) {
            MKT_CORE_LOGGER_DEBUG( "User dropped {}", content.c_str() );
            upload.mDroppedPaths.emplace_back( content );
        }
    }

    auto EditorAssetDrop::OpenDroppedWorkspace( const ContentDroppedEvent &event ) -> bool {
        MKT_BEGIN_PROFILER();

        for ( const auto &content: event.GetContents() ) {
            const filesystem::Path path{ content };
            const auto type{ filesystem::InferFileTypeFromPath( path ) };

            if ( type == filesystem::FileType::eMikoto_Project ) {
                mContext.mWorkspace->OpenProject( path );
                return true;
            }

            if ( type == filesystem::FileType::eMikoto_Scene ) {
                mContext.mWorkspace->OpenScene( path );
                return true;
            }
        }

        return false;
    }

    static auto DrawCopyProgress( asset::AssetCopyProgress &copy ) -> void {
        static constexpr f64 kGigabyte{ 1024.0 * 1024.0 * 1024.0 };

        ImGui::TextWrapped( "%s", MKT_LOC( "asset_import_copying" ).c_str() );

        const auto total{ static_cast<f64>( copy.mTotal.load() ) };
        const auto copied{ static_cast<f64>( copy.mCopied.load() ) };
        const auto text{ string::Format( fmt::runtime( MKT_LOC( "asset_import_copied" ).c_str() ), copied / kGigabyte, total / kGigabyte ) };

        // Negative fractions move: the files are still being looked for.
        ImGui::ProgressBar( total > 0.0 ? static_cast<float>( copied / total ) : -static_cast<float>( ImGui::GetTime() ), { -1.0f, 0.0f }, total > 0.0 ? text.c_str() : "" );

        const bool isCancelled{ copy.mIsCancelled };
        ImGui::BeginDisabled( isCancelled );

        if ( ImGui::Button( string::Format( "{}###CancelCopy", MKT_LOC( isCancelled ? "editor_status_cancelling_task" : "editor_status_cancel_task" ) ).c_str() ) ) {
            copy.mIsCancelled = true;
        }

        ImGui::EndDisabled();
    }

    auto EditorAssetDrop::HandleUploadAsset() -> void {
        auto &upload{ mContext.mEditorState->mUploadContext };

        if ( !upload.mUploadOnGoing ) {
            return;
        }

        const auto popupTitle{ imgui::widget::LocalizedLabel( "asset_import_title", "AssetImport" ) };

        if ( !upload.mPopupOpened ) {
            upload.mSettings = {};
            upload.mProjectAssets = mContext.mProject ? mContext.mProject->GetAssetsDirectory() : filesystem::Path{};
            upload.mMakeProjectLocal = !upload.mProjectAssets.IsEmpty();
            upload.mLocalPrepared = false;
            upload.mPreparation.reset();
            upload.mSelectedPath = 0;
            upload.mError.clear();

            if ( upload.mDroppedPaths.size() == 1 && asset::IsFileModel( upload.mDroppedPaths.front() ) ) {
                try {
                    upload.mSettings = asset::ImportConfiguration::Load( upload.mDroppedPaths.front() );
                } catch ( const std::exception &error ) {
                    upload.mError = error.what();
                }
            }

            InspectModels( upload );
            ImGui::OpenPopup( popupTitle.c_str() );
            upload.mPopupOpened = true;
        }

        bool importPrepared{};
        if ( auto preparation{ upload.mPreparation } ) {
            const std::lock_guard lock{ preparation->mMutex };
            if ( preparation->mReady ) {
                const bool isCancelled{ preparation->mCopy.mIsCancelled };
                upload.mError = isCancelled ? eastl::string{} : preparation->mError;
                if ( !isCancelled && upload.mError.empty() ) {
                    upload.mDroppedPaths = eastl::move( preparation->mPaths );
                    upload.mLocalPrepared = true;
                    importPrepared = true;
                }
                upload.mPreparation.reset();
            }
        }

        const auto *viewport{ ImGui::GetMainViewport() };
        const float unit{ ImGui::GetFontSize() };
        const float maximumWidth{ std::max( 1.0f, viewport->WorkSize.x - unit * 2.0f ) };
        const float maximumHeight{ std::max( 1.0f, viewport->WorkSize.y - unit * 2.0f ) };
        ImGui::SetNextWindowViewport( viewport->ID );
        ImGui::SetNextWindowPos( viewport->GetWorkCenter(), ImGuiCond_Appearing, { 0.5f, 0.5f } );
        ImGui::SetNextWindowSize( { std::min( unit * 40.0f, maximumWidth ), std::min( unit * 34.0f, maximumHeight ) }, ImGuiCond_Appearing );
        ImGui::SetNextWindowSizeConstraints( { std::min( unit * 36.0f, maximumWidth ), std::min( unit * 26.0f, maximumHeight ) },
            { maximumWidth, maximumHeight } );
        const PopupStyle popupStyle{};
        bool open{ true };

        if ( ImGui::BeginPopupModal( popupTitle.c_str(), upload.mPreparation ? nullptr : &open, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking ) ) {
            const bool preparing{ upload.mPreparation != nullptr };
            auto action{ importPrepared ? AssetImportDialogAction::eImport : AssetImportDialogAction::eNone };

            if ( preparing ) {
                DrawCopyProgress( upload.mPreparation->mCopy );
            }
            else if ( !importPrepared ) {
                action = DrawAssetImportContents( upload, mContext.mEditorState->mActiveScene != nullptr );
            }

            if ( action == AssetImportDialogAction::eImport ) {
                try {
                    ImportDroppedAssets();
                    if ( !upload.mPreparation ) {
                        upload.mUploadOnGoing = false;
                        ImGui::CloseCurrentPopup();
                    }
                } catch ( const std::exception &error ) {
                    upload.mError = error.what();
                }
            }

            if ( !preparing && ( action == AssetImportDialogAction::eCancel || !open ) ) {
                upload.mUploadOnGoing = false;
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }
        else if ( !open ) {
            upload.mUploadOnGoing = false;
        }

        if ( !upload.mUploadOnGoing ) {
            upload.mDroppedPaths.clear();
            upload.mSelectedPath = 0;
            upload.mPopupOpened = false;
        }
    }

    auto EditorAssetDrop::ImportDroppedAssets() -> void {
        MKT_BEGIN_PROFILER();
        auto &upload{ mContext.mEditorState->mUploadContext };
        auto &settings{ upload.mSettings };
        // Validate every input before scheduling. Cancel never creates scene entities.
        for ( const auto &path: upload.mDroppedPaths ) {
            if ( !path.Exists() || ( !asset::IsFileModel( path ) && !asset::IsFileImage( path ) && !asset::IsFileAudio( path ) ) ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "Unsupported import: {}", path.GetC_Str() ) );
            }
        }

        if ( upload.mMakeProjectLocal && !upload.mLocalPrepared ) {
            auto preparation{ eastl::make_shared<AssetImportPreparation>() };
            const auto paths{ upload.mDroppedPaths };
            const auto assetsDirectory{ upload.mProjectAssets };
            threading::TaskService::Get()->ExecuteWorkerTask( [preparation, paths, assetsDirectory] {
                eastl::vector<filesystem::Path> localPaths{};
                eastl::string error{};
                try {
                    for ( const auto &path: paths ) {
                        const auto type{ asset::IsFileModel( path ) ? asset::AssetType::eModel :
                            asset::IsFileAudio( path ) ? asset::AssetType::eAudio : asset::AssetType::eTexture };
                        localPaths.push_back( asset::MakeAssetProjectLocal( path, assetsDirectory, type, {}, &preparation->mCopy ) );
                    }
                } catch ( const std::exception &exception ) {
                    error = exception.what();
                }
                const std::lock_guard lock{ preparation->mMutex };
                preparation->mPaths = eastl::move( localPaths );
                preparation->mError = eastl::move( error );
                preparation->mReady = true;
            } );
            upload.mPreparation = eastl::move( preparation );
            return;
        }

        while ( !upload.mDroppedPaths.empty() ) {
            const auto path{ upload.mDroppedPaths.front() };

            if ( asset::IsFileModel( path ) ) {
                auto *assets{ asset::AssetRegistryService::GetPtr() };
                const auto reference{ asset::AssetRef<asset::Model>{ path } };
                // Reuse resident geometry unless the chosen import policy changed.
                if ( settings != asset::ImportConfiguration::Load( path ) ) {
                    settings.Save( path );
                    assets->ReloadModel( reference );
                }

                if ( settings.mImpostor.mBakesOnImport && !asset::Impostor::IsCurrent( path ) ) {
                    mContext.mEditorState->mImpostorQueue.push_back( assets->Load<asset::Model>( reference ) );
                }

                ( void )PushActor( *mContext.mEditorState, { .mName = eastl::string{ path.GetStem() }, .mModelAsset = reference } );
            }
            else if ( asset::IsFileAudio( path ) ) {
                asset::AssetRegistryService::Get()->Load<asset::AudioClip>( asset::AssetRef<asset::AudioClip>{ path } );
            }
            else {
                asset::AssetRegistryService::Get()->Load<asset::Texture>( asset::AssetRef<asset::Texture>{ path }, renderer::rhi::TextureDimension::eTexture2D );
            }

            upload.mDroppedPaths.erase( upload.mDroppedPaths.begin() );
        }
    }
}// namespace mikoto::editor
