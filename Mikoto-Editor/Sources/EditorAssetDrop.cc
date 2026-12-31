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
#include <EASTL/iterator.h>
#include <EASTL/utility.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/compatibility.hpp>

#include <Theme/PopupStyle.hh>

#include <Animation/AnimationWorld.hh>

#include <Application/EditorFolders.hh>
#include <Application/FileDropDialog.hh>
#include <Application/ModelImport.hh>
#include <Application/ProjectCreationDialog.hh>
#include <Application/ScenePlacement.hh>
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

#include <Diagnostics/MemoryOwners.hh>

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

#include <Panels/ContentBrowserPanel.hh>
#include <Panels/PreferencesPanel.hh>
#include <Panels/ViewportPanel.hh>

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

        // One thing after the other.
        if ( mContext.mEditorState->mUploadContext.mUploadOnGoing || ( mDrop && mDrop->mCopy ) ) {
            return;
        }

        auto drop{ MakeFileDrop( event ) };

        // The scene viewer has no project that files could be copied to.
        if ( !mContext.mProject ) {
            StartImport( drop );
            return;
        }

        const auto answer{ mContext.mEditorState->mFileDropAnswer };

        if ( answer == FileDropAnswer::eImport && HasImportableFiles( drop ) ) {
            StartImport( drop );
            return;
        }

        mDrop = eastl::move( drop );
        MeasureFileDrop( *mDrop );

        if ( answer == FileDropAnswer::eCopy ) {
            StartCopy();
        }
    }

    // The folder of Assets that such files usually go to.
    static auto GetUsualFolder( const filesystem::Path &assets, const filesystem::Path &file ) -> filesystem::Path {
        const cstr folder{ asset::IsFileModel( file ) ? "Models" :
            asset::IsFileImage( file ) ? "Textures" :
            asset::IsFileAudio( file ) ? "Audio" :
            asset::IsFileVideo( file ) ? "Videos" :
            asset::IsFileFont( file ) ? "Fonts" : nullptr };
        return folder ? filesystem::Path{ assets.GetPathTyped<std::filesystem::path>() / folder } : assets;
    }

    // The panel at a point of the desktop. ImGui's own search only looks where it last saw the mouse, and it sees none
    // of its moves while files are dragged from another program.
    static auto FindPanelAt( const float2 &position ) -> const ImGuiWindow * {
        const auto &windows{ ImGui::GetCurrentContext()->Windows };

        for ( int index{ windows.Size - 1 }; index >= 0; --index ) {
            const auto *window{ windows[index] };
            const bool isShown{ window->WasActive && !window->Hidden && ( window->Flags & ImGuiWindowFlags_NoMouseInputs ) == 0 };

            if ( isShown && window->OuterRectClipped.Contains( { position.x, position.y } ) ) {
                return window->RootWindow;
            }
        }

        return nullptr;
    }

    auto EditorAssetDrop::MakeFileDrop( const ContentDroppedEvent &event ) const -> FileDrop {
        FileDrop drop{};

        for ( const auto &content: event.GetContents() ) {
            drop.mFiles.emplace_back( content );
        }

        const auto &position{ event.GetPosition() };
        const auto *panel{ FindPanelAt( position ) };
        const auto isOver{ [panel]( const eastl::string_view name ) { return panel && ImGui::FindWindowByName( name.data() ) == panel; } };
        const auto *viewport{ mContext.mPanelRegistry.Get<ViewportPanel>() };

        if ( isOver( viewport->GetHeaderName() ) || isOver( ViewportPanel::kMaximizedWindow ) ) {
            drop.mPlace = viewport->FindPlaceAt( position );
        }

        if ( mContext.mProject ) {
            const auto assets{ mContext.mProject->GetAssetsDirectory() };
            const auto *browser{ mContext.mPanelRegistry.Get<ContentBrowserPanel>() };
            const auto &current{ browser->GetCurrentDirectory() };
            const auto usual{ GetUsualFolder( assets, drop.mFiles.front() ) };
            const auto isInAssets{ IsInsideFolder( current.GetPathTyped<std::filesystem::path>(), assets.GetPathTyped<std::filesystem::path>() ) };
            drop.mProject = assets.GetDirectory();
            drop.mFolders.push_back( usual );

            // The folder that is open in the Content Browser comes first, unless nobody has gone anywhere yet.
            if ( current != usual && !current.IsEmpty() ) {
                drop.mFolders.insert( isInAssets || isOver( browser->GetHeaderName() ) ? drop.mFolders.begin() : drop.mFolders.end(), current );
            }

            if ( assets != usual && assets != current ) {
                drop.mFolders.push_back( assets );
            }
        }

        return drop;
    }

    auto EditorAssetDrop::StartCopy() -> void {
        auto &drop{ *mDrop };
        drop.mError.clear();
        drop.mCopy = eastl::make_shared<AssetImportPreparation>();

        threading::TaskService::Get()->ExecuteWorkerTask( [copy = drop.mCopy, size = drop.mSize, files = drop.mFiles, project = drop.mProject, folder = drop.mFolders[drop.mFolder]] {
            eastl::vector<filesystem::Path> copies{};
            eastl::string error{};

            try {
                // Measured again: the window may not have waited for it, and the drive may have filled up.
                FileDrop drop{ .mFiles = files, .mProject = project, .mSize = eastl::make_shared<FileDropSize>() };
                drop.mSize->mFreeBytes = filesystem::GetFreeDriveSpace( project );

                for ( const auto &file: files ) {
                    drop.mSize->mBytes += asset::GetAssetCopyBytes( file );
                }

                if ( const auto missing{ GetMissingBytes( drop ) }; missing != 0 ) {
                    MKT_THROW_RUNTIME_ERROR( string::Format( fmt::runtime( MKT_LOC( "file_drop_no_space" ).c_str() ), FormatMemory( missing ).c_str() ) );
                }

                copy->mCopy.mTotal = drop.mSize->mBytes;

                for ( const auto &file: files ) {
                    copies.push_back( asset::CopyAssetInto( file, folder, copy->mCopy ) );
                    CopyModelNotices( file, copies.back() );
                }
            } catch ( const std::exception &exception ) {
                error = exception.what();
            }

            const std::lock_guard lock{ copy->mMutex };
            copy->mPaths = eastl::move( copies );
            copy->mError = eastl::move( error );
            copy->mReady = true;
        } );
    }

    auto EditorAssetDrop::FinishCopy() -> void {
        auto &drop{ *mDrop };
        const auto copy{ drop.mCopy };
        const std::lock_guard lock{ copy->mMutex };

        if ( !copy->mReady ) {
            return;
        }

        drop.mCopy.reset();

        // What was finished before a file failed stays.
        if ( !copy->mPaths.empty() ) {
            mContext.mPanelRegistry.Get<ContentBrowserPanel>()->Show( copy->mPaths.front() );
        }

        if ( copy->mError.empty() || copy->mCopy.mIsCancelled ) {
            mDrop.reset();
            return;
        }

        drop.mError = copy->mError;
    }

    auto EditorAssetDrop::StartImport( const FileDrop &drop ) -> void {
        auto &upload{ mContext.mEditorState->mUploadContext };
        eastl::copy_if( drop.mFiles.begin(), drop.mFiles.end(), eastl::back_inserter( upload.mDroppedPaths ), IsImportable );

        if ( upload.mDroppedPaths.empty() ) {
            return;
        }

        upload.mUploadOnGoing = true;
        upload.mDropPlace = drop.mPlace;
        upload.mPlace = drop.mPlace ? ImportPlace::eDrop : ImportPlace::eView;

        // Several pictures are more likely the textures of something.
        upload.mPlacesPictures = drop.mPlace && upload.mDroppedPaths.size() == 1;
    }

    auto EditorAssetDrop::ImportAgain( const filesystem::Path &model ) -> void {
        auto &upload{ mContext.mEditorState->mUploadContext };

        if ( upload.mUploadOnGoing ) {
            return;
        }

        upload.mDroppedPaths = { model };
        upload.mUploadOnGoing = true;
        upload.mIsReimport = true;
    }

    auto EditorAssetDrop::GetImportPlace() const -> double3 {
        const auto &upload{ mContext.mEditorState->mUploadContext };

        switch ( upload.mPlace ) {
            case ImportPlace::eDrop:
                return upload.mDropPlace.value_or( double3{} );
            case ImportPlace::eView:
                return mContext.mPanelRegistry.Get<ViewportPanel>()->FindPlaceInView();
            default:
                return {};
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

    auto EditorAssetDrop::DrawFileDrop() -> void {
        static constexpr f32 kWidth{ 30.0f }; // In font sizes.

        if ( mDrop && mDrop->mCopy ) {
            FinishCopy();
        }

        const auto title{ ( mDrop ? GetFileDropTitle( *mDrop ) : eastl::string{} ) + "###FileDrop" };

        if ( mDrop && !ImGui::IsPopupOpen( title.c_str() ) ) {
            ImGui::OpenPopup( title.c_str() );
        }

        if ( !mDrop && !ImGui::IsPopupOpen( title.c_str() ) ) {
            return;
        }

        const auto *viewport{ ImGui::GetMainViewport() };
        ImGui::SetNextWindowViewport( viewport->ID );
        ImGui::SetNextWindowPos( viewport->GetWorkCenter(), ImGuiCond_Always, { 0.5f, 0.5f } );
        ImGui::SetNextWindowSize( { ImGui::GetFontSize() * kWidth, 0.0f } );
        const PopupStyle style{};
        bool isOpen{ true };

        if ( !imgui::widget::BeginDialog( title.c_str(), mDrop && mDrop->mCopy ? nullptr : &isOpen, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking ) ) {
            if ( !isOpen ) {
                mDrop.reset();
            }

            return;
        }

        if ( mDrop && mDrop->mCopy ) {
            DrawCopyProgress( mDrop->mCopy->mCopy );
        }
        else if ( mDrop ) {
            const auto action{ DrawFileDropContents( *mDrop ) };

            const bool isDecided{ action == FileDropAction::eCopy || action == FileDropAction::eImport };

            if ( isDecided && mDrop->mIsRemembered ) {
                mContext.mEditorState->mFileDropAnswer = action == FileDropAction::eCopy ? FileDropAnswer::eCopy : FileDropAnswer::eImport;
                mContext.mPanelRegistry.Get<PreferencesPanel>()->SaveChanges();
            }

            if ( action == FileDropAction::eCopy ) {
                StartCopy();
            }
            else if ( action == FileDropAction::eImport ) {
                StartImport( *mDrop );
                mDrop.reset();
            }
            else if ( action == FileDropAction::eCancel || !isOpen ) {
                mDrop.reset();
            }
        }

        if ( !mDrop ) {
            ImGui::CloseCurrentPopup();
        }

        imgui::widget::EndDialog();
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
            upload.mMakeProjectLocal = !upload.mProjectAssets.IsEmpty() && !upload.mIsReimport;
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

        if ( imgui::widget::BeginDialog( popupTitle.c_str(), upload.mPreparation ? nullptr : &open, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking ) ) {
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

            imgui::widget::EndDialog();
        }
        else if ( !open ) {
            upload.mUploadOnGoing = false;
        }

        if ( !upload.mUploadOnGoing ) {
            upload.mDroppedPaths.clear();
            upload.mSelectedPath = 0;
            upload.mPopupOpened = false;
            upload.mIsReimport = false;
        }
    }

    auto EditorAssetDrop::ImportDroppedAssets() -> void {
        MKT_BEGIN_PROFILER();
        auto &upload{ mContext.mEditorState->mUploadContext };
        auto &settings{ upload.mSettings };
        // Validate every input before scheduling. Cancel never creates scene entities.
        for ( const auto &path: upload.mDroppedPaths ) {
            if ( !path.Exists() || !IsImportable( path ) ) {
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
                            asset::IsFileAudio( path ) ? asset::AssetType::eAudio :
                            asset::IsFileVideo( path ) ? asset::AssetType::eVideo : asset::AssetType::eTexture };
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

        eastl::vector<filesystem::Path> placed{};

        for ( const auto &path: upload.mDroppedPaths ) {
            if ( asset::IsFileModel( path ) ) {
                auto *assets{ asset::AssetRegistryService::GetPtr() };
                const auto reference{ asset::AssetRef<asset::Model>{ path } };
                // Reuse resident geometry unless the chosen import policy changed.
                if ( settings != asset::ImportConfiguration::Load( path ) ) {
                    settings.Save( path );
                    assets->ReloadModel( reference );
                    ++mContext.mEditorState->mImportSettingsRevision;
                }

                if ( settings.mImpostor.mBakesOnImport && !asset::Impostor::IsCurrent( path ) ) {
                    mContext.mEditorState->mImpostorQueue.push_back( assets->Load<asset::Model>( reference ) );
                }

                if ( !upload.mIsReimport ) {
                    placed.push_back( path );
                }
            }
            else if ( asset::IsFileImage( path ) && !upload.mPlacesPictures ) {
                asset::AssetRegistryService::Get()->Load<asset::Texture>( asset::AssetRef<asset::Texture>{ path }, renderer::rhi::TextureDimension::eTexture2D );
            }
            else {
                placed.push_back( path );
            }
        }

        upload.mDroppedPaths.clear();

        if ( !placed.empty() ) {
            mContext.mScenePlacer->Place( placed, GetImportPlace() );
        }
    }
}// namespace mikoto::editor
