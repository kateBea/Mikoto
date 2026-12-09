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

#include <cstdio>
#include <cstring>
#include <filesystem>

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <Animation/AnimationSystem.hh>
#include <Assets/AnimationFactory.hh>
#include <Assets/AssetRegistryService.hh>
#include <Filesystem/FileSystem.hh>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/IconsFontAwesome6.h>
#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/Utility.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Threading/TaskService.hh>

#include <Application/AssetImportDialog.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/AnimationAssignment.hh>
#include <Layers/EditorLayer.hh>
#include <Panels/AssetsBrowser.hh>

namespace mikoto::editor {

    static auto GetBrowserAnimator( EditorState &state ) -> animation::Animator * {
        return state.mActiveScene ? GetActorAnimator( *state.mActiveScene, state.mSelectedEntityID ) : nullptr;
    }

    AnimationsBrowserPanel::AnimationsBrowserPanel( const AnimationsBrowserPanelCreateInfo &info )
        : Panel{ "Animations Browser", "Panel", info.mGroup, info.mIsToggleable },
          mEditorState{ info.mState } {
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_FA_PERSON_RUNNING, mPanelName );
        mPanelIsVisible = false;
        mEditorState->mImportAnimationForActor = [this]( const filesystem::Path &path, core::u64 actorID ) {
            if ( mImportJob ) {
                const std::lock_guard lock{ mImportJob->mMutex };
                if ( mImportJob->mImporting ) {
                    mEditorState->mAnimationAssignments.SetMessage( "Finish the current animation import before dropping another source." );
                    return;
                }
            }
            BeginImport( path, {}, actorID );
        };
    }

    AnimationsBrowserPanel::~AnimationsBrowserPanel() {
        mEditorState->mImportAnimationForActor = {};
    }

    auto AnimationsBrowserPanel::RefreshLibrary() -> void {
        if ( mRoot.IsEmpty() || mScan ) {
            return;
        }
        auto scan{ eastl::make_shared<AnimationLibraryScan>() };
        const auto root{ mRoot };
        threading::TaskService::Get()->ExecuteWorkerTask( [scan, root] {
            eastl::vector<filesystem::Path> paths{};
            eastl::string message{};
            try {
                for ( auto it{ std::filesystem::recursive_directory_iterator{ root.GetPathTyped<std::filesystem::path>(),
                         std::filesystem::directory_options::skip_permission_denied } };
                      it != std::filesystem::recursive_directory_iterator{}; ++it ) {
                    if ( it->is_directory() && ( it->path().filename() == ".cache" || it->path().filename() == ".git" ) ) {
                        it.disable_recursion_pending();
                    }
                    else if ( it->is_regular_file() && it->path().extension() == ".mktanim" ) {
                        paths.emplace_back( it->path() );
                    }
                }
                eastl::sort( paths.begin(), paths.end() );
            } catch ( const std::exception &error ) {
                message = error.what();
            }
            const std::lock_guard lock{ scan->mMutex };
            scan->mPaths = eastl::move( paths );
            scan->mError = eastl::move( message );
            scan->mReady = true;
        } );
        mScan = eastl::move( scan );
    }

    auto AnimationsBrowserPanel::FilterLibrary() -> void {
        mFiltered.clear();
        for ( core::usize index{}; index < mEntries.size(); ++index ) {
            if ( mFilter.PassFilter( mEntries[index].mPath.GetC_Str() ) ) {
                mFiltered.push_back( index );
            }
        }
    }

    auto AnimationsBrowserPanel::UpdateJobs() -> void {
        if ( mScan ) {
            auto scan{ mScan };
            const std::lock_guard lock{ scan->mMutex };
            if ( scan->mReady ) {
                const auto selected{ mSelected >= 0 && core::as<core::usize>( mSelected ) < mEntries.size() ? mEntries[mSelected].mPath : filesystem::Path{} };
                mEntries.clear();
                mVisibleEntries.clear();
                mPreviousVisibleEntries.clear();
                mSelected = -1;
                for ( const auto &path: scan->mPaths ) {
                    if ( path == selected || path == mSelectAfterRefresh ) {
                        mSelected = core::as<core::i32>( mEntries.size() );
                    }
                    mEntries.push_back( AnimationBrowserEntry{ .mPath = path } );
                }
                mSelectAfterRefresh = {};
                mMessage = scan->mError;
                mScan.reset();
                FilterLibrary();
            }
        }
        if ( mImportJob ) {
            auto job{ mImportJob };
            bool completed{};
            filesystem::Path output{};
            {
                const std::lock_guard lock{ job->mMutex };
                completed = job->mCompleted;
                output = job->mOutput;
                if ( !job->mError.empty() ) {
                    mMessage = job->mError;
                }
            }
            if ( completed ) {
                mSelectAfterRefresh = output;
                if ( !output.IsEmpty() && mImportTargetWorld.GetPtr() == mEditorState->mActiveScene &&
                     !mEditorState->mRuntimeActive && mImportTargetWorld &&
                     GetActorAnimatorID( *mImportTargetWorld, mImportTargetActor ) == mImportTargetAnimator ) {
                    mEditorState->mAnimationAssignments.Queue( *mImportTargetWorld, mImportTargetActor, output );
                }
                mImportTargetWorld = {};
                mImportTargetActor = 0;
                mImportTargetAnimator = 0;
                mImportJob.reset();
                mSkeletonRequest = {};
                RefreshLibrary();
            }
        }
    }

    auto AnimationsBrowserPanel::BeginImport( const filesystem::Path &source, const filesystem::Path &existing, core::u64 targetActor ) -> void {
        if ( source.IsEmpty() ) {
            return;
        }
        mImportTargetWorld = {};
        mImportTargetActor = 0;
        mImportTargetAnimator = 0;
        animation::Animator *target{};
        if ( targetActor ) {
            target = mEditorState->mActiveScene ? GetActorAnimator( *mEditorState->mActiveScene, targetActor ) : nullptr;
            if ( !target ) {
                mEditorState->mAnimationAssignments.SetMessage( "Drop onto a character with one animator, or select its animator actor." );
                return;
            }
            mImportTargetWorld = scene::WorldHandle{ mEditorState->mActiveScene };
            mImportTargetActor = targetActor;
            mImportTargetAnimator = GetActorAnimatorID( *mImportTargetWorld, targetActor );
        }
        mExistingAsset = existing;
        if ( existing.IsEmpty() ) {
            const auto skeletonModel{ mImport.mSkeletonModel };
            const auto rigIndex{ mImport.mRigIndex };
            mImport = {};
            mMakeProjectLocal = false;
            mImport.mSource = source;
            mImport.mSkeletonModel = skeletonModel;
            mImport.mRigIndex = rigIndex;
            // Reuse the chosen rig when importing several clips from Content
            // Browser; selecting every file must not restart skeleton selection.
            if ( mImport.mSkeletonModel.IsEmpty() ) {
                if ( const auto *animator{ GetBrowserAnimator( *mEditorState ) } ) {
                    mImport.mSkeletonModel = animator->GetModel()->GetPath();
                }
            }
        }
        if ( target ) {
            // A source dropped on a character imports for that character, never
            // for a previously selected browser skeleton or the Xbot thumbnail rig.
            mImport.mSkeletonModel = target->GetModel()->GetPath();
            mImport.mRigIndex = 0;
            const auto *actor{ mImportTargetWorld->FindByID( targetActor ) };
            if ( actor && actor->HasComponent<scene::MeshComponent>() && actor->HasComponent<scene::SkinnedMeshRenderer>() ) {
                const auto &mesh{ actor->GetComponent<scene::MeshComponent>() };
                if ( mesh.HasMesh() ) {
                    mImport.mRigIndex = mesh.GetMesh()->GetSkinBinding().mRigIndex;
                }
            }
        }
        mImport.mSource = source;
        mTakeIndex = core::as<core::i32>( mImport.mClipIndex );
        mImportInitialized = false;
        mOpenImport = true;
        mSkeletonRequest = asset::AssetRegistryService::Get()->Request<asset::Model>(
            asset::AssetRef<asset::Model>{ mImport.mSkeletonModel } );
        auto job{ eastl::make_shared<AnimationImportJob>() };
        threading::TaskService::Get()->ExecuteWorkerTask( [job, source] {
            eastl::vector<asset::AnimationSourceClip> clips{};
            eastl::string error{};
            try {
                clips = asset::AnimationFactory::GetSourceClips( source );
            } catch ( const std::exception &exception ) {
                error = exception.what();
            }
            const std::lock_guard lock{ job->mMutex };
            job->mClips = eastl::move( clips );
            job->mError = eastl::move( error );
            job->mReady = true;
        } );
        mImportJob = eastl::move( job );
    }

    auto AnimationsBrowserPanel::ImportSelectedClip() -> void {
        if ( !mImportJob ) {
            return;
        }
        auto model{ mSkeletonRequest.GetIfReady() };
        if ( !model || !model->GetSkeleton( mImport.mRigIndex ) ) {
            const std::lock_guard lock{ mImportJob->mMutex };
            mImportJob->mError = "Choose a loaded model with a skeleton.";
            return;
        }
        if ( !mImportName[0] || std::strpbrk( mImportName, "<>:\"/\\|?*" ) ) {
            const std::lock_guard lock{ mImportJob->mMutex };
            mImportJob->mError = "Choose an asset name without path separators or reserved filename characters.";
            return;
        }
        auto description{ mImport };
        description.mName = mImportName;
        const auto directory{ mRoot.GetPathTyped<std::filesystem::path>() / "Animations" };
        const filesystem::Path output{ mExistingAsset.IsEmpty() ? filesystem::Path{ directory / ( std::string{ mImportName } + ".mktanim" ) } : mExistingAsset };
        if ( mExistingAsset.IsEmpty() && output.Exists() ) {
            const std::lock_guard lock{ mImportJob->mMutex };
            mImportJob->mError = "That animation already exists. Select it and use Reimport, or choose another name.";
            return;
        }
        auto job{ mImportJob };
        {
            const std::lock_guard lock{ job->mMutex };
            job->mImporting = true;
            job->mError.clear();
        }
        // Bakes directly into an owned clip. No imported mesh or temporary world
        // is retained by the saved animation, and the UI thread never waits for it.
        const bool makeLocal{ mMakeProjectLocal };
        const auto assetsRoot{ mRoot };
        threading::TaskService::Get()->ExecuteWorkerTask( [job, model, description, output, makeLocal, assetsRoot]() mutable {
            eastl::string error{};
            try {
                if ( makeLocal ) {
                    const auto originalSource{ description.mSource };
                    description.mSource = asset::MakeAssetProjectLocal( originalSource, assetsRoot, asset::AssetType::eAnimation );
                    description.mSkeletonModel = description.mSkeletonModel == originalSource ? description.mSource :
                        asset::MakeAssetProjectLocal( description.mSkeletonModel, assetsRoot, asset::AssetType::eModel );
                }
                auto asset{ asset::AnimationFactory::Import( description, *model->GetSkeleton( description.mRigIndex ) ) };
                std::filesystem::create_directories( output.GetDirectory().GetPathTyped<std::filesystem::path>() );
                asset::AssetRegistryService::Get()->SaveAnimation( *asset.GetPtr(), output );
            } catch ( const std::exception &exception ) {
                error = exception.what();
            }
            const std::lock_guard lock{ job->mMutex };
            job->mError = eastl::move( error );
            job->mImporting = false;
            job->mCompleted = job->mError.empty();
            job->mOutput = output;
        } );
    }

    auto AnimationsBrowserPanel::DrawImport() -> void {
        if ( mOpenImport ) {
            ImGui::OpenPopup( "Import animation" );
            mOpenImport = false;
        }
        const auto *viewport{ ImGui::GetMainViewport() };
        const float unit{ ImGui::GetFontSize() };
        const float maximumWidth{ glm::max( 1.0f, viewport->WorkSize.x - unit * 2.0f ) };
        const float maximumHeight{ glm::max( 1.0f, viewport->WorkSize.y - unit * 2.0f ) };
        ImGui::SetNextWindowViewport( viewport->ID );
        ImGui::SetNextWindowPos( viewport->GetWorkCenter(), ImGuiCond_Appearing, { .5f, .5f } );
        // Take discovery finishes after the popup opens. A stable initial size
        // keeps the newly populated form on screen; excess content scrolls.
        ImGui::SetNextWindowSize( { glm::min( 570.0f, maximumWidth ), glm::min( unit * 48.0f, maximumHeight ) }, ImGuiCond_Appearing );
        ImGui::SetNextWindowSizeConstraints(
            { glm::min( unit * 28.0f, maximumWidth ), glm::min( unit * 20.0f, maximumHeight ) },
            { maximumWidth, maximumHeight } );
        if ( !ImGui::BeginPopupModal( "Import animation", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking ) ) {
            return;
        }
        if ( !mImportJob ) {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            return;
        }
        auto job{ mImportJob };
        const std::lock_guard lock{ job->mMutex };
        const float buttonHeight{ ImGui::GetFrameHeight() + 8.0f };
        const float footerHeight{ buttonHeight + ImGui::GetStyle().ItemSpacing.y * 3.0f + 1.0f };
        ImGui::BeginChild( "##AnimationImportOptions", { 0.0f, -footerHeight }, ImGuiChildFlags_None );
        ImGui::TextWrapped( "Import an animation take using an existing compatible skeleton." );
        if ( mImportTargetWorld ) {
            const auto *actor{ mImportTargetWorld->FindByID( mImportTargetActor ) };
            ImGui::TextWrapped( "Assign after import: %s", actor ? actor->GetComponent<scene::TagComponent>().GetTag().c_str() : "Target no longer exists" );
        }
        ImGui::SeparatorText( "Source" );
        eastl::string sourcePath{ mImport.mSource.GetC_Str() };
        ImGui::SetNextItemWidth( -1.0f );
        ImGui::InputText( "##AnimationSource", sourcePath.data(), sourcePath.size() + 1, ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_AutoSelectAll );
        imgui::widget::TooltipText( sourcePath );
        ImGui::BeginDisabled( job->mImporting );
        if ( ImGui::Button( ICON_MD_FOLDER_OPEN " Choose source", { 0, ImGui::GetFrameHeight() + 6 } ) ) {
            const auto chosen{ filesystem::OpenFileDialog( { { "Animation source", "fbx,gltf,glb,bvh,dae" } } ) };
            if ( !chosen.IsEmpty() ) {
                BeginImport( chosen, mExistingAsset, mImportTargetWorld.GetPtr() == mEditorState->mActiveScene ? mImportTargetActor : 0 );
                // The new worker owns a different source/take list. Do not
                // initialize that source's settings from the previous mailbox.
                ImGui::EndDisabled();
                ImGui::EndChild();
                ImGui::EndPopup();
                return;
            }
        }
        ImGui::EndDisabled();
        if ( !job->mReady ) {
            ImGui::TextDisabled( "Reading animation takes..." );
        }
        else if ( !job->mClips.empty() ) {
            if ( !mImportInitialized ) {
                mTakeIndex = glm::clamp( mTakeIndex, 0, core::as<core::i32>( job->mClips.size() ) - 1 );
                const auto &clip{ job->mClips[mTakeIndex] };
                if ( mExistingAsset.IsEmpty() ) {
                    mImport.mName = clip.mName;
                    mImport.mEndTime = clip.mDuration;
                }
                std::snprintf( mImportName, sizeof( mImportName ), "%s", mImport.mName.c_str() );
                mImport.mClipIndex = clip.mIndex;
                mImportInitialized = true;
            }
            ImGui::BeginDisabled( job->mImporting );
            ImGui::TextUnformatted( "Animation take" );
            ImGui::SetNextItemWidth( -1 );
            if ( ImGui::BeginCombo( "##Take", job->mClips[mTakeIndex].mName.c_str() ) ) {
                for ( core::usize index{}; index < job->mClips.size(); ++index ) {
                    if ( ImGui::Selectable( job->mClips[index].mName.c_str(), core::as<core::i32>( index ) == mTakeIndex ) ) {
                        mTakeIndex = core::as<core::i32>( index );
                        mImport.mClipIndex = job->mClips[index].mIndex;
                        mImport.mStartTime = 0;
                        mImport.mEndTime = job->mClips[index].mDuration;
                        std::snprintf( mImportName, sizeof( mImportName ), "%s", job->mClips[index].mName.c_str() );
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::TextUnformatted( "Asset name" );
            ImGui::SetNextItemWidth( -1 );
            ImGui::InputText( "##AnimationName", mImportName, sizeof( mImportName ) );
            ImGui::SeparatorText( "Target skeleton" );
            if ( mImport.mSkeletonModel.IsEmpty() ) {
                ImGui::TextWrapped( "Choose the character model that will play this clip." );
            }
            else {
                eastl::string skeletonPath{ mImport.mSkeletonModel.GetC_Str() };
                ImGui::SetNextItemWidth( -1.0f );
                ImGui::InputText( "##AnimationSkeleton", skeletonPath.data(), skeletonPath.size() + 1, ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_AutoSelectAll );
                imgui::widget::TooltipText( skeletonPath );
            }
            if ( ImGui::Button( ICON_MD_FOLDER_OPEN " Choose skeleton model", { 0, ImGui::GetFrameHeight() + 6 } ) ) {
                const auto chosen{ filesystem::OpenFileDialog( { { "Skeletal model", "gltf,glb,fbx,dae" } } ) };
                if ( !chosen.IsEmpty() ) {
                    mImport.mSkeletonModel = chosen;
                    mImport.mRigIndex = 0;
                    mSkeletonRequest = asset::AssetRegistryService::Get()->Request<asset::Model>( asset::AssetRef<asset::Model>{ chosen } );
                }
            }
            auto model{ mSkeletonRequest.GetIfReady() };
            if ( model && !model->GetRigs().empty() ) {
                mImport.mRigIndex = glm::min( mImport.mRigIndex, core::as<core::u32>( model->GetRigs().size() - 1 ) );
                ImGui::TextUnformatted( "Rig" );
                ImGui::SetNextItemWidth( -1 );
                if ( ImGui::BeginCombo( "##TargetRig", model->GetRigs()[mImport.mRigIndex].mName.c_str() ) ) {
                    for ( core::u32 rig{}; rig < model->GetRigs().size(); ++rig ) {
                        if ( ImGui::Selectable( model->GetRigs()[rig].mName.c_str(), rig == mImport.mRigIndex ) ) {
                            mImport.mRigIndex = rig;
                        }
                    }
                    ImGui::EndCombo();
                }
            }
            else {
                ImGui::TextDisabled( "%s", mSkeletonRequest.GetState() == asset::AssetState::eFailed ? mSkeletonRequest.GetError().c_str() : model ? "This model has no skeleton." : mImport.mSkeletonModel.IsEmpty() ? "Choose a target skeleton model." : "Loading skeleton..." );
            }
            ImGui::SeparatorText( "Sampling and range" );
            DrawFloatProperty( "Sample rate (Hz)", &mImport.mSampleRate, { 1, 240 }, "%.0f", true );
            const core::f32 duration{ job->mClips[mTakeIndex].mDuration };
            DrawFloatProperty( "Start time (s)", &mImport.mStartTime, { 0, duration }, "%.3f", true );
            DrawFloatProperty( "End time (s)", &mImport.mEndTime, { 0, duration }, "%.3f", true );
            ImGui::TextDisabled( "Source: %.3f s / %u channels", duration, job->mClips[mTakeIndex].mChannels );
            ImGui::TextWrapped( "Choose the clip's matching character skeleton. Xbot is only the thumbnail character; importing onto a different rig requires retargeting." );
            DrawProjectLocalImportOption( mMakeProjectLocal );
            ImGui::EndDisabled();
        }
        if ( !job->mError.empty() ) {
            ImGui::TextWrapped( "%s", job->mError.c_str() );
        }
        ImGui::EndChild();
        ImGui::Separator();
        const bool importing{ job->mImporting };
        const auto targetModel{ mSkeletonRequest.GetIfReady() };
        const bool hasTargetSkeleton{ targetModel && targetModel->GetSkeleton( mImport.mRigIndex ) };
        ImGui::BeginDisabled( importing );
        if ( ImGui::Button( ICON_MD_CLOSE " Cancel", { 120, buttonHeight } ) ) {
            ImGui::CloseCurrentPopup();
            mImportJob.reset();
            mSkeletonRequest = {};
            mImportTargetWorld = {};
            mImportTargetActor = 0;
            mImportTargetAnimator = 0;
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled( importing || !job->mReady || job->mClips.empty() || !hasTargetSkeleton );
        if ( ImGui::Button( importing ? "Importing..." : mImportTargetActor ? ICON_MD_FILE_DOWNLOAD " Import and assign" : ICON_MD_FILE_DOWNLOAD " Import animation", { 190, buttonHeight } ) ) {
            // OnRender launches after this function releases the mailbox lock.
            mImportRequested = true;
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }

    auto AnimationsBrowserPanel::PlaySelectedClip() -> void {
        if ( mSelected < 0 || core::as<core::usize>( mSelected ) >= mEntries.size() ) {
            return;
        }
        auto clip{ mEntries[mSelected].mRequest.GetIfReady() };
        auto *animator{ GetBrowserAnimator( *mEditorState ) };
        if ( !clip || !animator ) {
            mMessage = "Select a loaded animation and an actor with an animator.";
            return;
        }
        animator->SetAnimation( clip, asset::AssetRef<asset::Animation>{ mEntries[mSelected].mPath } );
        if ( animator->GetCurrentAnimation() == clip->GetResource() ) {
            mEditorState->mHasUnsavedChanges = true;
        }
        mMessage = animator->GetCurrentAnimation() == clip->GetResource() ? "Playing on the selected actor." :
            "The selected actor uses an incompatible skeleton.";
    }

    auto AnimationsBrowserPanel::OnRender( core::f32 ) -> void {
        const bool openRequested{ mEditorState->mRequestAnimationsBrowser };
        const auto root{ mEditorState->mGetProjectAssets ? mEditorState->mGetProjectAssets() : filesystem::Path{} };
        if ( root != mRoot && ( mPanelIsVisible || openRequested || mImportJob ) ) {
            mRoot = root;
            mScan.reset();
            mEntries.clear();
            mVisibleEntries.clear();
            mPreviousVisibleEntries.clear();
            mFiltered.clear();
            mSelected = -1;
            mThumbnailCache.reset();
            if ( mPanelIsVisible || openRequested ) {
                RefreshLibrary();
            }
        }
        bool focusBrowser{};
        if ( openRequested ) {
            const auto path{ mEditorState->mBrowseAnimation };
            mEditorState->mRequestAnimationsBrowser = false;
            if ( path.GetNormalizedExtension() == "mktanim" ) {
                mPanelIsVisible = true;
                focusBrowser = true;
                mSelectAfterRefresh = path;
                RefreshLibrary();
            }
            else {
                BeginImport( path );
            }
        }
        UpdateJobs();
        // Content Browser imports must remain interactive even when this panel
        // is closed or behind another dock tab. Keep the modal's ID/parent scope
        // outside the panel window for every entry point, including its toolbar.
        DrawImport();
        if ( mImportRequested ) {
            mImportRequested = false;
            ImportSelectedClip();
        }
        if ( !mPanelIsVisible ) {
            for ( const auto index: mPreviousVisibleEntries ) {
                mEntries[index].mRequest = {};
            }
            mPreviousVisibleEntries.clear();
            if ( mSelected >= 0 ) {
                mEntries[mSelected].mRequest = {};
            }
            return;
        }
        ImGui::SetNextWindowSize( { 650, 540 }, ImGuiCond_FirstUseEver );
        if ( focusBrowser ) {
            ImGui::SetNextWindowFocus();
        }
        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoCollapse ) ) {
            ImGui::End();
            return;
        }
        mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_RootAndChildWindows );
        mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_RootAndChildWindows );
        if ( mRoot.IsEmpty() ) {
            ImGui::TextWrapped( "Open a project to browse and import animation assets." );
            ImGui::End();
            return;
        }
        if ( !mThumbnailCache && mEditorState->mThumbnailRenderer ) {
            mThumbnailCache = eastl::make_unique<ThumbnailCache>( mEditorState->mThumbnailRenderer,
                renderer::RenderSystem::Get()->GetGpuDevice(),
                filesystem::Path{ mRoot.GetPathTyped<std::filesystem::path>() / ".cache/Thumbnails" }.GetPath() );
        }
        if ( mThumbnailCache ) {
            mThumbnailCache->UploadReady();
        }
        ImGui::TextWrapped( "Drag animations onto characters in the viewport, Hierarchy or Animator controls." );
        const float buttonHeight{ ImGui::GetFrameHeight() + 8 };
        ImGui::BeginDisabled( static_cast<bool>( mScan ) );
        if ( ImGui::Button( ICON_MD_REFRESH " Refresh library", { 0, buttonHeight } ) ) {
            RefreshLibrary();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if ( ImGui::Button( ICON_MD_FILE_UPLOAD " Import animation", { 0, buttonHeight } ) ) {
            BeginImport( filesystem::OpenFileDialog( { { "Animation source", "fbx,gltf,glb,bvh,dae" } } ) );
        }
        ImGui::TextUnformatted( "Filter" );
        ImGui::SetNextItemWidth( -1 );
        if ( ImGui::InputTextWithHint( "##AnimationFilter", "Name or asset path", mFilter.InputBuf, IM_ARRAYSIZE( mFilter.InputBuf ) ) ) {
            mFilter.Build();
            FilterLibrary();
        }
        ImGui::TextDisabled( "Animations (%zu total)%s", mEntries.size(), mScan ? " / refreshing..." : "" );
        ImGui::BeginChild( "AnimationLibrary", { 0, -buttonHeight - 48 }, ImGuiChildFlags_Borders );
        constexpr float rowHeight{ 82.0f };
        mVisibleEntries.clear();
        ImGuiListClipper clipper{};
        clipper.Begin( core::as<int>( mFiltered.size() ), rowHeight + ImGui::GetStyle().ItemSpacing.y );
        while ( clipper.Step() ) {
            for ( int visible{ clipper.DisplayStart }; visible < clipper.DisplayEnd; ++visible ) {
                const auto index{ mFiltered[visible] };
                auto &entry{ mEntries[index] };
                mVisibleEntries.push_back( index );
                if ( entry.mRequest.GetState() == asset::AssetState::eUnloaded ) {
                    entry.mRequest = asset::AssetRegistryService::Get()->Request<asset::Animation>( asset::AssetRef<asset::Animation>{ entry.mPath } );
                }
                auto animation{ entry.mRequest.GetIfReady() };
                renderer::rhi::TextureHandle texture{};
                if ( mThumbnailCache && animation ) {
                    if ( !mThumbnailCache->Contains( entry.mPath ) ) {
                        mThumbnailCache->CreateThumbnailAsync( entry.mPath );
                    }
                    texture = mThumbnailCache->GetThumbnail( entry.mPath ).mThumbnail;
                }
                ImGui::PushID( entry.mPath.GetC_Str() );
                const auto origin{ ImGui::GetCursorScreenPos() };
                if ( ImGui::Selectable( "##Animation", core::as<core::i32>( index ) == mSelected, ImGuiSelectableFlags_AllowDoubleClick, { 0, rowHeight } ) ) {
                    if ( mSelected >= 0 && mSelected != core::as<core::i32>( index ) ) {
                        mEntries[mSelected].mRequest = {};
                    }
                    mSelected = core::as<core::i32>( index );
                    if ( ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) ) {
                        PlaySelectedClip();
                    }
                }
                if ( ImGui::IsItemHovered() ) {
                    ImGui::SetTooltip( "%s", animation ? animation->GetImportDescription().mSource.GetC_Str() : entry.mPath.GetC_Str() );
                }
                if ( ImGui::BeginDragDropSource() ) {
                    const auto path{ entry.mPath.GetPath() };
                    ImGui::SetDragDropPayload( kAnimationDragPayload, path.data(), path.size() + 1 );
                    ImGui::TextUnformatted( entry.mPath.GetFilename().data() );
                    ImGui::EndDragDropSource();
                }
                auto *draw{ ImGui::GetWindowDrawList() };
                if ( texture ) {
                    const auto id{ imgui::ImGuiService::Get()->GetTextureID( texture ) };
                    draw->AddImage( id, { origin.x + 4, origin.y + 4 }, { origin.x + 78, origin.y + 78 } );
                }
                else {
                    draw->AddText( { origin.x + 25, origin.y + 28 }, ImGui::GetColorU32( ImGuiCol_TextDisabled ), ICON_FA_PERSON_RUNNING );
                }
                const float textX{ origin.x + 90 };
                const auto name{ animation ? animation->GetImportDescription().mName : eastl::string{ entry.mPath.GetStem() } };
                draw->AddText( { textX, origin.y + 6 }, ImGui::GetColorU32( ImGuiCol_Text ), name.c_str() );
                const auto details{ animation ? string::Format( "Duration {:.2f} s  /  Tracks {}  /  Channels {}  /  {:.0f} Hz",
                    animation->GetResource()->GetDuration(), animation->GetTrackCount(), animation->GetChannelCount(), animation->GetImportDescription().mSampleRate ) :
                    entry.mRequest.GetState() == asset::AssetState::eFailed ? entry.mRequest.GetError() : eastl::string{ "Loading animation..." } };
                draw->AddText( { textX, origin.y + 29 }, ImGui::GetColorU32( ImGuiCol_TextDisabled ), details.c_str() );
                const auto source{ string::Format( "Source: {}", animation ? animation->GetImportDescription().mSource.GetFilename() : entry.mPath.GetFilename() ) };
                draw->AddText( { textX, origin.y + 52 }, ImGui::GetColorU32( ImGuiCol_TextDisabled ), source.c_str() );
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        // Keep demands only for visible rows and the selected clip. Scrolling
        // a large library must not pin every animation payload in memory.
        for ( const auto index: mPreviousVisibleEntries ) {
            if ( core::as<core::i32>( index ) != mSelected &&
                 eastl::find( mVisibleEntries.begin(), mVisibleEntries.end(), index ) == mVisibleEntries.end() ) {
                mEntries[index].mRequest = {};
            }
        }
        mPreviousVisibleEntries.swap( mVisibleEntries );
        ImGui::BeginDisabled( mSelected < 0 );
        if ( ImGui::Button( ICON_MD_PLAY_ARROW " Play on selected actor", { 0, buttonHeight } ) ) {
            PlaySelectedClip();
        }
        ImGui::SameLine();
        if ( ImGui::Button( ICON_MD_PAUSE " Pause", { 0, buttonHeight } ) ) {
            if ( auto *animator{ GetBrowserAnimator( *mEditorState ) } ) {
                animator->StopCurrentAnimation();
            }
        }
        ImGui::SameLine();
        if ( ImGui::Button( ICON_MD_REFRESH " Reimport", { 0, buttonHeight } ) ) {
            auto clip{ mEntries[mSelected].mRequest.GetIfReady() };
            if ( clip ) {
                mImport = clip->GetImportDescription();
                BeginImport( mImport.mSource, mEntries[mSelected].mPath );
            }
        }
        ImGui::EndDisabled();
        if ( !mMessage.empty() ) {
            ImGui::TextWrapped( "%s", mMessage.c_str() );
        }
        const auto assignmentMessage{ mEditorState->mAnimationAssignments.GetMessage() };
        if ( !assignmentMessage.empty() ) {
            ImGui::TextWrapped( "%.*s", core::as<int>( assignmentMessage.size() ), assignmentMessage.data() );
        }
        ImGui::End();
    }
}// namespace mikoto::editor
