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

#include <Application/EditorRestart.hh>
#include <Application/EditorPaths.hh>
#include <Application/ModelImport.hh>
#include <Application/ProjectCreationDialog.hh>
#include <Application/RendererTools.hh>
#include <Application/SceneUndo.hh>
#include <Application/StarterWorld.hh>

#include <Assets/AssetRegistryService.hh>
#include <Assets/MeshFactory.hh>
#include <Assets/ImageProcessing.hh>
#include <Assets/Utility.hh>

#include <Core/Core.hh>
#include <Core/CVar.hh>
#include <Core/DateTime.hh>
#include <Engine/Engine.hh>
#include <Core/Exception.hh>
#include <Text/LocalizationService.hh>
#include <Core/Profiler.hh>
#include <Core/TimeService.hh>
#include <Core/WorkStatus.hh>

#include <Memory/HeapAllocator.hh>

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

#include <Panels/AboutPanel.hh>
#include <Panels/AssistantPanel.hh>
#include <Panels/CanvasEditorPanel.hh>
#include <Panels/CanvasElementsPanel.hh>
#include <Panels/SequencerPanel.hh>
#include <Panels/ShaderPanel.hh>
#include <Panels/AssetsBrowser.hh>
#include <Panels/AudioMixerPanel.hh>
#include <Panels/AudioPanel.hh>
#include <Panels/VideoViewerPanel.hh>
#include <Panels/ReferenceRenderPanel.hh>
#include <Panels/SequenceRenderPanel.hh>
#include <Panels/SpriteSheetPanel.hh>
#include <Panels/GamePreviewPanel.hh>
#include <Panels/FaceShadowPanel.hh>
#include <Panels/FracturePanel.hh>
#include <Panels/FrameGraphPanel.hh>
#include <Panels/GitPanel.hh>
#include <Panels/NetworkPanel.hh>
#include <Panels/GpuProfilerPanel.hh>
#include <Panels/HierarchyPanel.hh>
#include <Panels/InspectorPanel.hh>
#include <Panels/LandscapePanel.hh>
#include <Panels/LightingPanel.hh>
#include <Panels/WorldPartitionPanel.hh>
#include <Panels/HistoryPanel.hh>
#include <Panels/PreferencesPanel.hh>
#include <Panels/ProjectPanel.hh>
#include <Panels/RendererPanel.hh>
#include <Panels/SceneControls.hh>
#include <Panels/ScriptGraphPanel.hh>
#include <Panels/EditorCameraPanel.hh>
#include <Panels/ExportPanel.hh>
#include <Panels/StatsPanel.hh>
#include <Panels/ViewportPanel.hh>
#include <Panels/WaterPanel.hh>

#include <Navigation/NavigationSystem.hh>

#include <Physics/PhysicSystem.hh>

#include <Platform/ActionManager.hh>
#include <Platform/CoreEvents.hh>
#include <Platform/InputSystem.hh>

#include <Graphics/Core/RenderSystem.hh>
#include <Ui/RmlUiService.hh>
#include <Graphics/Modules/Gui/CanvasStream.hh>
#include <Rhi/GpuDevice.hh>
#include <Rhi/Utility.hh>

#include <Scene/Component.hh>
#include <Threading/TaskService.hh>

#include <Scene/World.hh>
#include <Scene/SceneManager.hh>
#include <Scene/TagsAndLayers.hh>

#include <Scripting/ScriptingService.hh>
#include <Scripting/Behaviour/BehaviourWorldSystem.hh>
#include <Scripting/Behaviour/ExecutionOrder.hh>
#include <Scripting/Behaviour/LuaDebugger.hh>
#if defined( MIKOTO_EDITOR_TRACY_VIEWER )
#include <Panels/InstrumentationPanel.hh>
#endif
#include <Application/RenderOutputViews.hh>
#include <Layers/EditorLayer.hh>

#include <Panels/AnimationGraphPanel.hh>
#include <Panels/ClipSettingsPanel.hh>
#include <Panels/MeshPreviewPanel.hh>
#include <Panels/UiPreviewPanel.hh>
#include <Panels/TilePalettePanel.hh>
#include <Panels/RigPanel.hh>
#include <Panels/AudioProfilerPanel.hh>
#include <Panels/CompilerStatusPanel.hh>
#include <Panels/DebuggerPanel.hh>
#include <Panels/ContentBrowserPanel.hh>
#include <Panels/MaterialEditorPanel.hh>
#include <Panels/MaterialFunctionPanel.hh>
#include <Panels/ParameterCollectionPanel.hh>
#include <Panels/ParticleSimulationPanel.hh>
#include <Panels/RuntimeConsolePanel.hh>
#include <Panels/SimulationSettingsPanel.hh>

#include <Layers/EditorWidgets.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::platform;

    using namespace mikoto::graphics;
    using namespace mikoto::rhi;

    EditorLayer::EditorLayer( platform::IWindow *window, EditorFrame frame )
        : mFrame{ std::move( frame ) },
          mName{ "EditorLayer" } {
        mContext.mWindow = window;
        mContext.mDevice = graphics::RenderSystem::Get()->GetGpuDevice();

        mMenuBar = eastl::make_unique<EditorMenuBar>( mContext );
        mChrome = eastl::make_unique<EditorChrome>( mContext );
        mLayouts = eastl::make_unique<EditorLayouts>( mContext );
        mWorkspace = eastl::make_unique<EditorWorkspace>( mContext );
        mPlaySession = eastl::make_unique<EditorPlaySession>( mContext );
        mPrefabStage = eastl::make_unique<EditorPrefabStage>( mContext );
        mAssetDrop = eastl::make_unique<EditorAssetDrop>( mContext );
        mDebugging = eastl::make_unique<EditorDebugging>( mContext );
        mMcp = eastl::make_unique<EditorMcp>( mContext );

        mContext.mLayer = this;
        mContext.mMenuBar = mMenuBar.get();
        mContext.mChrome = mChrome.get();
        mContext.mLayouts = mLayouts.get();
        mContext.mWorkspace = mWorkspace.get();
        mContext.mPlaySession = mPlaySession.get();
        mContext.mPrefabStage = mPrefabStage.get();
        mContext.mAssetDrop = mAssetDrop.get();
        mContext.mDebugging = mDebugging.get();
        mContext.mMcp = mMcp.get();
    }

    auto EditorLayer::OnCreate() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        InitEditorState();

        // Saving an open UI document's file shows the change at once.
        if ( auto *ui{ ui::RmlUiService::GetPtr() } ) {
            ui->SetHotReload( true );
        }

        InitAssets();
        mContext.mChrome->InitTitleBar();
        mContext.mBackgroundTasks.SetOnFinished( [this]( const BackgroundTaskResult &result ) -> void {
            NotifyFinished( result );
        } );

        mContext.mGit.SetOpenFiles( {
            .mGet = [this]() -> eastl::vector<std::filesystem::path> {
                return { mContext.mProject->GetLocation().GetPathTyped<std::filesystem::path>(), mContext.mEditorState->mActiveScenePath.GetPathTyped<std::filesystem::path>() };
            },
            .mReload = [this]( const eastl::vector<std::filesystem::path> &files ) -> void {
                mContext.mWorkspace->ReloadFiles( files );
            },
        } );

        InitSceneRenderers();

        InitActionCallbacks();

        InitEditorCamera();
        mContext.mWorkspace->InitEmptyScene();
        InitEditorPanels();
        mContext.mLayouts->Initialize();
        mContext.mDebugging->Initialize( [this]( const std::function<bool()> &isOver ) -> void {
            RunFrames( isOver );
        } );

        // Scripts edited while they run are reloaded with their fields.
        scripting::BehaviourWorldSystem::SetHotReloadEnabled( true );

        // Where can be walked is kept beside the scenes that are edited.
        navigation::NavigationSystem::SetKeepsFiles( true );
    }

    auto EditorLayer::OnDestroy() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        // Ensure GPU is done
        if ( mContext.mDevice ) {
            mContext.mDevice->WaitIdle();
        }

        mContext.mNewProjectDialog.Reset();
        mContext.mWorkspaceOperation.Reset();
        mContext.mBackgroundTasks.Wait();
        mContext.mPlaySession->StopPlay();
        mContext.mPrefabStage->Discard();
        mContext.mDebugging->Shutdown();

        if ( auto *preferences{ mContext.mPanelRegistry.Get<PreferencesPanel>() } ) {
            preferences->SaveChanges();
        }

        mContext.mLayouts->Shutdown();
        mContext.mPanelRegistry.Clear();
        mContext.mTitleBarIcon.Reset();

        if ( mContext.mWindow->HasCustomTitleBar() ) {
            // The native window owns the hit-test state and releases it on destruction.
            // Restoring decorations here briefly exposes a native caption during shutdown.
            mContext.mWindow->SetTitleBarDragArea( 0.0f, 0.0f, 0.0f, 0.0f );
        }

        mContext.mPrefabPlacer.reset();
        mContext.mScenePlacer.reset();

        mContext.mEditorState->mGameCamera = nullptr;
        mContext.mEditorState->mGameRenderer = nullptr;
        mContext.mEditorState->mEditorRenderer = nullptr;

        if ( mContext.mGameRenderer ) {
            mContext.mGameRenderer->Shutdown();
        }

        mContext.mGameRenderer.reset();

        if ( mContext.mEditorRenderer ) {
            mContext.mEditorRenderer->Shutdown();
        }

        mContext.mEditorRenderer.reset();
        mContext.mEditorCamera.reset();
        mContext.mEditorState.reset();

        if ( mContext.mThumbnailRenderer ) {
            mContext.mThumbnailRenderer->Shutdown();
        }

        mContext.mThumbnailRenderer.reset();

        if ( mContext.mImpostorBaker ) {
            mContext.mImpostorBaker->Shutdown();
        }

        mContext.mImpostorBaker.reset();

        mContext.mDevice = nullptr;
        mContext.mWindow = nullptr;

        if ( mContext.mActionManager ) {
            mContext.mActionManager->Shutdown();
        }

        mContext.mActionManager.reset();
    }

    auto EditorLayer::OnUpdate( float timeStep ) -> void {
        MKT_BEGIN_PROFILER_NAMED();
        const memory::AllocationScope memoryOwner{ "Editor/Application" };
        mAreViewsDrawn = false;

        // Might not need to update every frame
        mContext.mEditorState->UpdatePrefabs();

        // A panel requests a render only when it submits a visible image this frame.
        mContext.mEditorState->mScenePreviewRequested = false;
        mContext.mEditorState->mGamePreviewRequested = false;
        scripting::ScriptingService::Get()->SetInputFocus( false, false );

        mContext.mWorkspaceOperation.Update();
        mContext.mBackgroundTasks.Update();
        mContext.mScenePlacer->Update();

        if ( mContext.mWorkspace->IsWorkspaceBusy() || !mContext.mEditorState->HasWorkspace() || ImGui::GetIO().AppFocusLost ) {
            SetCameraCapture( false );

            if ( auto *panel{ mContext.mPanelRegistry.Get<ViewportPanel>() } ) {
                panel->SuspendInput();
            }
        }

        if ( mContext.mWorkspaceOperation.IsVisible() ) {
            DrawLoadingWorkspace( timeStep );
            return;
        }

        UpdateEditorServices();
        DrawRenderingUnavailableNotice();

        if ( !mContext.mEditorState->HasWorkspace() ) {
            mMcp->Update();
            DrawEmptyWorkspace();
            return;
        }

        mContext.mDebugging->Update();
        mContext.mPlaySession->UpdatePlayRequests();

        // Play changes are discarded on Stop, so they are not recorded and undo waits for Stop.
        // Requested undo and redo apply here, between frames and before the world updates.
        auto &undo{ mContext.mEditorState->mUndo };
        undo.SetEnabled( !mContext.mEditorState->mRuntimeActive );
        undo.ApplyRequests( *mContext.mEditorState );
        mContext.mPrefabStage->Update();
        mContext.mEditorState->mMultiEdit.Update( *mContext.mEditorState );
        mContext.mEditorState->mPlacedPrefabs.Update( *mContext.mEditorState );

        // Agents' requests run here: between frames like undo, before the world updates.
        mMcp->Update();

        UpdateCameraState( timeStep );

        if ( !mContext.mEditorState->mRuntimeActive ) {
            UpdateSceneState( timeStep );
            UpdateRendererState( timeStep );
        }

        mContext.mPlaySession->UpdateGameCamera();

        // Share the existing project/camera/renderer save state between the
        // status bar and document tab without changing the tab's identity.
        mContext.mEditorState->mHasUnsavedChanges = mContext.mEditorState->mActiveScene->IsCompressionEnabled() != mContext.mEditorState->mSavedSceneCompression;
        mContext.mEditorState->mHasUnsavedChanges |= undo.IsUnsaved( { .mKind = UndoDocumentKind::eScene } );
        mContext.mEditorState->mHasUnsavedChanges |= mContext.mPrefabStage->GetSceneUndo().IsUnsaved( { .mKind = UndoDocumentKind::eScene } );

        if ( mContext.mProject ) {
            mContext.mProject->SetSceneRendererSettings( mContext.mEditorRenderer->GetSettings() );
            mContext.mEditorState->mHasUnsavedChanges |= mContext.mWorkspace->HasUnsavedProject();
        }

        DrawViews( timeStep );

        if ( mContext.mEditorState->mRuntimeActive ) {
            // Let the Game panel route this frame's input before scripts run.
            // Publish the scripted camera pose before either viewport renders.
            {
                const EditorDebugging::Moment moment{ *mContext.mDebugging };
                UpdateSceneState( timeStep );
            }

            UpdateRendererState( timeStep );
            mContext.mPlaySession->UpdateGameCamera();
        }

        // Game UI documents lay out once the world updated, before any view draws them.
        ui::RmlUiService::Get()->UpdateInterfaces();

        RenderWorkspace( timeStep );
        DrawEditorOverlays();
    }

    auto EditorLayer::DrawViews( const float timeStep ) -> void {
        UpdateWorkspaceViews( timeStep );
        mAreViewsDrawn = true;

        const auto *scenePanel{ mContext.mPanelRegistry.Get<ViewportPanel>() };
        SetCameraCapture( mContext.mEditorState->mScreenPresentTarget != ScreenPresentTarget::eGame &&
                          scenePanel && scenePanel->IsCameraNavigating() && !mContext.mWorkspace->IsWorkspaceBusy() );
    }

    auto EditorLayer::RunFrames( const std::function<bool()> &isOver ) -> void {
        const bool wereViewsDrawn{ mAreViewsDrawn };
        const auto drawViews{ [this] {
            mContext.mEditorState->mScenePreviewRequested = false;
            mContext.mEditorState->mGamePreviewRequested = false;
            scripting::ScriptingService::Get()->SetInputFocus( false, false );

            const auto timeStep{ core::as<float>( core::TimeService::Get()->GetTimeStep() ) };
            UpdateCameraState( timeStep );
            DrawViews( timeStep );
        } };

        if ( !wereViewsDrawn ) {
            drawViews();
        }

        while ( true ) {
            RenderWorkspace( 0.0f );
            DrawEditorOverlays();
            mFrame.mEnd();

            bool hasFrame{};

            while ( !hasFrame ) {
                hasFrame = mFrame.mBegin( isOver() );
                mContext.mDebugging->Update();

                // The editor is closed: the script goes on, and this frame is the last.
                if ( !mFrame.mIsRunning() ) {
                    scripting::LuaDebugger::Get().Release();
                }
            }

            mAreViewsDrawn = false;
            mContext.mLayouts->Update();

            if ( isOver() ) {
                break;
            }

            drawViews();
        }

        if ( wereViewsDrawn ) {
            drawViews();
        }
    }

    auto EditorLayer::DrawLoadingWorkspace( float timeStep ) -> void {
        MKT_BEGIN_PROFILER();

        graphics::RenderSystem::Get()->SetPresentTarget( imgui::ImGuiService::Get()->GetFinalComposition() );
        ImGui::PushStyleVar( ImGuiStyleVar_DisabledAlpha, 1.0f );
        ImGui::BeginDisabled();

        mContext.mChrome->UpdateDockSpace();

        // From the home screen the project comes up once it is ready.
        if ( mContext.mChrome->ShowsHome() ) {
            mContext.mWorkspace->DrawHome();
        }
        else if ( mContext.mEditorState->HasWorkspace() ) {
            UpdateDockSpacePanels( timeStep );
        }

        ImGui::EndDisabled();
        ImGui::PopStyleVar();

        mContext.mWorkspace->DrawWorkspaceProgress();
    }

    auto EditorLayer::NotifyFinished( const BackgroundTaskResult &result ) -> void {
        if ( !result.mError.empty() ) {
            mContext.mNotifications.Add( {
                .mLevel = NoticeLevel::eError,
                .mTitle = string::Format( fmt::runtime( MKT_LOC( "notifications_task_failed" ).c_str() ), result.mTitle.c_str() ),
                .mText = result.mError,
            } );
        }
        else if ( !result.mIsCancelled && result.mSeconds >= kNoticedSeconds ) {
            mContext.mNotifications.Add( { .mLevel = NoticeLevel::eSuccess, .mTitle = string::Format( fmt::runtime( MKT_LOC( "notifications_task_done" ).c_str() ), result.mTitle.c_str() ) } );
        }
    }

    auto EditorLayer::UpdateEditorServices() -> void {
        MKT_BEGIN_PROFILER();
        mContext.mEditorState->mAnimationAssignments.Update( *mContext.mEditorState, mContext.mEditorState->mHasUnsavedChanges );
        mContext.mPanelRegistry.Get<PreferencesPanel>()->ApplyPending();

        mContext.mLayouts->Update();

        // Preferences edits the project value. Apply cache-changing import
        // policy here, before panels record previews or scene rendering.
        if ( const auto &residency{ mContext.mEditorState->mTextureResidency }; residency != asset::AssetRegistryService::Get()->GetResidencySettings() ) {
            asset::AssetRegistryService::Get()->SetResidencySettings( residency );
        }

        asset::MeshFactory::Get()->SetImportMemory( core::u64{ mContext.mEditorState->mImportMemoryGigabytes } << 30 );

        if ( mContext.mProject && asset::AssetRegistryService::Get()->IsTextureCompressionEnabled() != mContext.mProject->GetCompressTextures() ) {
            mContext.mWorkspace->ApplyTextureCompression( mContext.mProject->GetCompressTextures() );
        }

        // C# and C++ scripts rebuild when they change; running behaviours pick the new build up.
        if ( mContext.mProject ) {
            mContext.mPanelRegistry.Get<CompilerStatusPanel>()->UpdateBuilds();
        }

        UpdateImpostors();
        UpdateGit();
        mSystemWatch.Update( mContext.mNotifications, mContext.mDevice, mContext.mProject ? mContext.mProject->GetLocation() : filesystem::Path{} );
    }

    auto EditorLayer::UpdateGit() -> void {
        const bool hasProject{ mContext.mProject && !mContext.mEditorState->mViewerMode };
        const auto folder{ hasProject ? mContext.mProject->GetLocation().GetDirectory().GetPathTyped<std::filesystem::path>() : std::filesystem::path{} };
        const auto state{ mContext.mGit.GetStatus().mState };
        mContext.mGit.SetProject( folder );
        mContext.mGit.Update();

        // Only a project that is a repository misses it.
        const bool isMissing{ mContext.mGit.GetStatus().mState == GitState::eNotInstalled };

        if ( isMissing && state != GitState::eNotInstalled && std::filesystem::exists( folder / ".git" ) ) {
            mContext.mNotifications.Add( { .mKey = "git", .mLevel = NoticeLevel::eWarning, .mTitle = MKT_LOC( "git_missing" ), .mText = MKT_LOC( "git_missing_text" ) } );
        }
    }

    auto EditorLayer::UpdateImpostors() -> void {
        MKT_BEGIN_PROFILER();
        auto &queue{ mContext.mEditorState->mImpostorQueue };
        const auto isOver{ [&]( const asset::AssetHandle<asset::Model> &request ) {
            if ( auto model{ request.GetIfReady() } ) {
                mContext.mImpostorBaker->Bake( eastl::move( model ) );
                return true;
            }

            return request.GetState() == asset::AssetState::eFailed;
        } };

        queue.erase( eastl::remove_if( queue.begin(), queue.end(), isOver ), queue.end() );

        auto *assets{ asset::AssetRegistryService::GetPtr() };

        for ( const auto &path: assets->TakeModelsWithoutPictures() ) {
            queue.push_back( assets->Load<asset::Model>( asset::AssetRef<asset::Model>{ path } ) );
        }

        mContext.mEditorState->mGrovePictures.Update( mContext.mEditorState->mActiveScene, *mContext.mImpostorBaker );

        for ( const auto &path: mContext.mImpostorBaker->Update() ) {
            // A grove's pictures have no model of their own.
            if ( asset::IsFileModel( path ) ) {
                assets->ReloadModel( asset::AssetRef<asset::Model>{ path } );
            }
        }
    }

    auto EditorLayer::DrawEmptyWorkspace() -> void {
        MKT_BEGIN_PROFILER();

        mContext.mEditorState->mGameCamera = nullptr;

        // The launcher is the entire workspace until a project is opened.
        // Keep docking settings alive, but submit no panels or scene work.
        graphics::RenderSystem::Get()->SetPresentTarget( imgui::ImGuiService::Get()->GetFinalComposition() );

        mContext.mChrome->UpdateDockSpace();
        mContext.mWorkspace->DrawProjectLauncher();
        mContext.mWorkspace->DrawWorkspaceProgress();
    }

    auto EditorLayer::UpdateWorkspaceViews( float timeStep ) -> void {
        MKT_BEGIN_PROFILER();

        graphics::RenderSystem::Get()->SetPresentTarget( imgui::ImGuiService::Get()->GetFinalComposition() );
        mContext.mChrome->UpdateDockSpace();

        if ( mContext.mEditorState->mScreenPresentTarget == ScreenPresentTarget::ePanels ) {
            UpdateDockSpacePanels( timeStep );
        }
        else {
            mContext.mEditorState->mMaximizedViewport = {
                mContext.mWorkspacePosition.x, mContext.mWorkspacePosition.y, mContext.mWorkspaceSize.x, mContext.mWorkspaceSize.y
            };

            if ( mContext.mEditorState->mScreenPresentTarget == ScreenPresentTarget::eGame ) {
                mContext.mPanelRegistry.Get<ViewportPanel>()->SuspendInput();
                mContext.mPanelRegistry.Get<GamePreviewPanel>()->OnRender( timeStep );
            }
            else {
                mContext.mPanelRegistry.Get<ViewportPanel>()->OnRender( timeStep );
            }

            mContext.mWorkspace->DrawProjectLauncher();
        }

        mContext.mAssetDrop->DrawFileDrop();
        mContext.mAssetDrop->HandleUploadAsset();
        UpdateViewportState( timeStep );
    }

    auto EditorLayer::RenderWorkspace( float timeStep ) -> void {
        MKT_BEGIN_PROFILER();

        // The Scene panel measures its image area while building the UI and
        // updates the active camera's aspect ratio. Record scene rendering
        // afterwards so opening a workspace or resizing uses this frame's size.
        mContext.mPlaySession->UpdateGameViewport();
        RenderScene( timeStep );

        mContext.mPlaySession->RenderGamePreview( timeStep );
    }

    auto EditorLayer::DrawEditorOverlays() -> void {
        MKT_BEGIN_PROFILER();

        if ( mContext.mShowImGuiDebugInfo ) {
            ImGui::ShowMetricsWindow();
        }

        mContext.mWorkspace->DrawWorkspaceProgress();
        mContext.mWorkspace->DrawSceneRename();
        mMcp->DrawApprovalPrompt();
        mMaterialMerge.Draw( *mContext.mEditorState );
    }

    auto EditorLayer::OnRender( float ) -> void {
        // TODO: Refactor
    }

    auto EditorLayer::GetName() const -> eastl::string_view {
        return mName;
    }

    auto EditorLayer::OnEvent( platform::Event &event ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        const auto type{ event.GetType() };

        // A workspace operation can veto a close even while it owns input.
        if ( type == EventType::WINDOW_CLOSE_EVENT ) {
            HandleWindowClose( event );
            return;
        }

        if ( mContext.mWorkspace->IsWorkspaceBusy() ) {
            return;
        }

        // Game UI documents take keys only while the Game view has the keyboard ( GamePreviewPanel ).
        if ( auto *ui{ ui::RmlUiService::GetPtr() } ) {
            ui->QueueEvent( event );
        }

        switch ( type ) {
            case EventType::KEY_PRESSED_EVENT:
                if ( const auto *key{ dynamic_cast<const KeyPressedEvent *>( MKT_ADDRESSOF( event ) ) } ) {
                    HandleKeyPressed( *key );
                }
                break;

            case EventType::CONTENT_DROPPED_EVENT:
                mContext.mAssetDrop->HandleContentDropped( *core::checked_cast<const ContentDroppedEvent *>( MKT_ADDRESSOF( event ) ) );
                break;

            case EventType::MOUSE_BUTTON_PRESSED_EVENT:
                HandleCameraButton( core::checked_cast<const MouseButtonPressedEvent *>( MKT_ADDRESSOF( event ) )->GetMouseButton(), true );
                break;

            case EventType::MOUSE_BUTTON_RELEASED_EVENT:
                HandleCameraButton( core::checked_cast<const MouseButtonReleasedEvent *>( MKT_ADDRESSOF( event ) )->GetMouseButton(), false );
                break;
            case EventType::GAMEPAD_AXIS_EVENT:
            case EventType::INPUT_DEVICE_CONNECTION_EVENT:
            case EventType::GAMEPAD_BUTTON_PRESSED_EVENT:
                HandleControllerInputEvents( event );
                break;

            default:
                break;
        }
    }

    auto EditorLayer::HandleWindowClose( platform::Event &event ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mContext.mCloseApproved ) {
            return;
        }
        // Keep the app alive while a save or confirmation owns the workspace.
        if ( mContext.mWorkspace->IsWorkspaceBusy() ) {
            event.SetHandled( true );
            return;
        }

        // Changed scripts come first; the close then goes on to the project's own question.
        if ( mContext.mPanelRegistry.Get<HierarchyPanel>()->GetScriptEditor().AskToSave( [] {
                 platform::EventSystem::Get()->Queue<platform::WindowCloseEvent>();
             } ) ) {
            event.SetHandled( true );
            return;
        }

        if ( mContext.mPrefabStage->IsOpen() ) {
            mContext.mPrefabStage->Close( [] {
                platform::EventSystem::Get()->Queue<platform::WindowCloseEvent>();
            } );
            event.SetHandled( true );
            return;
        }

        if ( mContext.mProject && !mContext.mEditorState->mViewerMode ) {
            try {
                mContext.mProject->SetSceneRendererSettings( mContext.mEditorRenderer->GetSettings() );

                if ( mContext.mWorkspace->HasUnsavedProject() ) {
                    mContext.mPendingWorkspaceAction = WorkspaceAction::eCloseEditor;
                    event.SetHandled( true );
                }
            } catch ( const std::exception &error ) {
                mContext.mWorkflowError = error.what();
                event.SetHandled( true );
            }
        }
    }

    auto EditorLayer::HandleKeyPressed( const KeyPressedEvent &event ) -> void {
        MKT_BEGIN_PROFILER();

        if ( HandleDiagnosticShortcut( event ) ) {
            return;
        }

        const auto key{ event.GetKeyCode() };
        const auto shortcutModifiers{ event.GetModifiers() & ( ModKey::eControl | ModKey::eShift | ModKey::eAlt | ModKey::eSuper ) };
        const bool isPlain{ shortcutModifiers == ModKey::eNone };

        if ( mContext.mDebugging->HandleKeyPressed( key, shortcutModifiers, event.IsRepeated() ) ) {
            return;
        }

        // These work while a game runs, too.
        const bool viewportShortcut{ isPlain && ( key == KeyCode::Key_F8 || key == KeyCode::Key_F10 || key == KeyCode::Key_F11 ) };
        const bool playShortcut{ key == KeyCode::Key_F5 && ( isPlain || shortcutModifiers == ModKey::eShift ) };
        const bool isAlwaysAvailable{ viewportShortcut || playShortcut };

        if ( isAlwaysAvailable && event.IsRepeated() ) {
            return;
        }

        if ( !mContext.mEditorState->HasWorkspace() || ( mContext.mEditorState->mRuntimeActive && !isAlwaysAvailable ) ) {
            return;
        }

        const bool navigationShortcut{ isAlwaysAvailable || key == KeyCode::Key_F4 || key == KeyCode::Key_F6 };

        // Function keys remain available while a text widget owns editing shortcuts.
        if ( navigationShortcut || !ImGui::GetIO().WantTextInput ) {
            const auto modifiers{ playShortcut ? shortcutModifiers : navigationShortcut ? ModKey::eNone : event.GetModifiers() };
            ( void )mContext.mActionManager->Dispatch( key, modifiers );
        }
    }

    auto EditorLayer::HandleDiagnosticShortcut( const KeyPressedEvent &event ) -> bool {
        MKT_BEGIN_PROFILER();

        if ( !mContext.mActionManager || !ImGui::GetCurrentContext() || ImGui::GetIO().WantTextInput ) {
            return false;
        }

        const auto key{ event.GetKeyCode() };
        const auto modifiers{ event.GetModifiers() & ( ModKey::eControl | ModKey::eShift | ModKey::eAlt | ModKey::eSuper ) };
        const bool openConsole{ key == KeyCode::Key_C && modifiers == ( ModKey::eControl | ModKey::eShift ) };
        const bool openProfiler{ key == KeyCode::Key_7 && modifiers == ModKey::eControl };

        if ( openConsole || openProfiler ) {
            ( void )mContext.mActionManager->Dispatch( key, modifiers );
            return true;
        }

        return false;
    }

    auto EditorLayer::HandleCameraButton( MouseButton button, bool pressed ) -> void {
        MKT_BEGIN_PROFILER();

        // ViewportPanel starts capture from its actual image area, including when maximized.
        if ( button == Mouse_Button_Right && !pressed ) {
            SetCameraCapture( false );
        }
    }

    auto EditorLayer::HandleControllerInputEvents( platform::Event &event ) -> void {
        switch ( event.GetType() ) {
            case EventType::GAMEPAD_AXIS_EVENT: {
                auto* e{ core::checked_cast<GamepadAxisEvent*>( MKT_ADDRESSOF( event ) ) };
                MKT_CORE_LOGGER_INFO( "You have moved controller axis. {}", e->DisplayData() );
                break;
            }
            case EventType::GAMEPAD_BUTTON_PRESSED_EVENT: {
                auto *e{ core::checked_cast<GamepadButtonPressedEvent *>( MKT_ADDRESSOF( event ) ) };
                MKT_CORE_LOGGER_INFO( "You have pressed a controller button. {}", e->DisplayData() );
                break;
            }
            case EventType::INPUT_DEVICE_CONNECTION_EVENT: {
                auto *e{ core::checked_cast<GamepadButtonPressedEvent *>( MKT_ADDRESSOF( event ) ) };
                MKT_CORE_LOGGER_INFO( "You have plugged in a controller device" );
                break;
            }
        }
    }

    auto EditorLayer::SetCameraCapture( bool enabled ) -> void {
        // A cursor the playing game has locked is not the Scene view's to free.
        const bool isGames{ !enabled && scripting::ScriptingService::Get()->GetCursor().IsLocked() };

        if ( !isGames && enabled != mContext.mWindow->IsCursorMode( platform::CursorMode::eDisabled ) ) {
            mContext.mWindow->SetCursorMode( enabled ? platform::CursorMode::eDisabled : platform::CursorMode::eNormal );
        }

        mContext.mEditorCamera->EnableCamera( enabled );
    }

    // Editor setup.

    auto EditorLayer::InitAssets() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( !asset::AssetRegistryService::HasInstance() || !asset::AssetRegistryService::GetPtr()->IsInitialized() ) {
            MKT_THROW_RUNTIME_ERROR( "Prefab loading requires initialized AssetRegistryService. Check the service startup error above." );
        }

        // The basic shapes are the engine's, so every project can refer to them.
        static constexpr eastl::array<eastl::pair<PrefabModelType, const char *>, 4> kShapes{ {
            { PrefabModelType::eCube, "Resources/Shapes/cube/scene.gltf" },
            { PrefabModelType::eCone, "Resources/Shapes/cone/scene.gltf" },
            { PrefabModelType::eSphere, "Resources/Shapes/sphere/scene.gltf" },
            { PrefabModelType::eCylinder, "Resources/Shapes/cylinder/scene.gltf" },
        } };

        // Inside the prefab folder.
        static constexpr eastl::array<eastl::pair<PrefabModelType, const char *>, 11> kPrefabs{ {
            { PrefabModelType::eBunny, "bunny/bunny.obj" },
            { PrefabModelType::eMitsuba, "mitsuba/mitsuba.obj" },
            { PrefabModelType::eTeapot, "teapot/teapot.obj" },
            { PrefabModelType::eMissGalaxy, "miss_galaxy/scene.gltf" },
            { PrefabModelType::eTree01, "jungle_tree/scene.gltf" },
            { PrefabModelType::eTree02, "low_poly_tree_scene_free/scene.gltf" },
            { PrefabModelType::eTree03, "tree/scene.gltf" },
            { PrefabModelType::eTree04, "tree_animate/scene.gltf" },
            { PrefabModelType::eMedievalDoor, "medieval_door/scene.gltf" },
            { PrefabModelType::eSponza, "sponza/Sponza.gltf" },
            { PrefabModelType::eColorChart, "color_chart/scene.gltf" },
        } };

        auto &prefabs{ mContext.mEditorState->mPrefabs };

        for ( const auto &[type, path]: kShapes ) {
            prefabs.emplace( type, EditorState::Prefab{ .mReference = asset::AssetRef<asset::Model>{ filesystem::Path{ path } } } );
        }

        for ( const auto &[type, path]: kPrefabs ) {
            prefabs.emplace( type, EditorState::Prefab{ .mReference = asset::AssetRef<asset::Model>{ filesystem::Path{ GetEditorPaths().mPrefabs / path } } } );
        }

        mContext.mEditorState->UpdatePrefabs();
    }

    auto EditorLayer::InitEditorState() -> void {
        MKT_BEGIN_PROFILER();
        mContext.mEditorState = eastl::make_unique<EditorState>();
        mContext.mEditorState->mCommands.mGetProjectAssets = [this] {
            return mContext.mProject ? mContext.mProject->GetAssetsDirectory() : filesystem::Path{};
        };

        mContext.mScenePlacer = eastl::make_unique<ScenePlacer>( *mContext.mEditorState );
        mContext.mPrefabPlacer = eastl::make_unique<PrefabPlacer>( *mContext.mEditorState, mContext.mBackgroundTasks, *mContext.mScenePlacer );
        mContext.mEditorState->mCommands.mToggleImmersive = [this]() {
            mContext.mChrome->ToggleImmersive();
        };

        mContext.mEditorState->mCommands.mGetShortcut = [this]( const cstr name ) {
            return mContext.mMenuBar->GetShortcut( name );
        };

        mContext.mEditorState->mCommands.mPlaceAsset = [this]( const filesystem::Path &file, const double3 &place ) {
            // The editor's own models become the project's; the viewer has no project to put them in.
            if ( IsEditorPrefab( file ) && !mContext.mEditorState->mViewerMode ) {
                mContext.mPrefabPlacer->Place( file, place );
            }
            else {
                mContext.mScenePlacer->Place( { &file, 1 }, place );
            }
        };

        mContext.mEditorState->mCommands.mPlaceAssetInView = [this]( const filesystem::Path &file ) {
            mContext.mEditorState->mCommands.mPlaceAsset( file, mContext.mPanelRegistry.Get<ViewportPanel>()->FindPlaceInView() );
        };

        mContext.mEditorState->mCommands.mImportAgain = [this]( const filesystem::Path &model ) {
            mContext.mAssetDrop->ImportAgain( model );
        };

        mContext.mEditorState->mCommands.mPreviewAsset = [this]( const filesystem::Path &file, const double3 &place ) {
            return mContext.mScenePlacer->Preview( file, place );
        };

        mContext.mEditorState->mCommands.mOpenParticle = [this]( const filesystem::Path &path ) {
            mContext.mPanelRegistry.Get<ParticleSimulationPanel>()->OpenAsset( path );
        };

        mContext.mEditorState->mCommands.mEditParticleEffect = [this]( const particles::ParticleEffectHandle &effect ) {
            mContext.mPanelRegistry.Get<ParticleSimulationPanel>()->EditEffect( effect );
        };

        mContext.mEditorState->mCommands.mOpenScene = [this]( const filesystem::Path &path ) {
            mContext.mWorkspace->OpenScene( path );
        };

        mContext.mEditorState->mCommands.mOpenProject = [this]( const filesystem::Path &path ) {
            mContext.mWorkspace->OpenProject( path );
        };

        mContext.mEditorState->mCommands.mShowPass = [this]( const eastl::string_view pass ) {
            mContext.mPanelRegistry.Get<FrameGraphPanel>()->ShowPass( pass );
        };

        mContext.mEditorState->mCommands.mRestart = [this]( const graphics::FrameDebuggerType debugger, const eastl::optional<rhi::GraphicsAPI> api ) {
            RequestRestart( {
                .mDebugger = debugger,
                .mProject = mContext.mProject ? mContext.mProject->GetLocation() : filesystem::Path{},
                .mApi = api,
            } );
            mContext.mWindow->RequestClose();
        };

        mContext.mEditorState->mCommands.mRestartWithProjectApi = [this] {
            mContext.mWorkspace->RestartWithProjectApi();
        };

        mContext.mEditorState->mCommands.mGetTextureCompression = [this] {
            return mContext.mProject && mContext.mProject->GetCompressTextures();
        };

        mContext.mEditorState->mCommands.mSetTextureCompression = [this]( bool enabled ) {
            if ( mContext.mProject && !mContext.mEditorState->mRuntimeActive ) {
                mContext.mProject->SetCompressTextures( enabled );
            }
        };

        mContext.mEditorState->mCommands.mGetPhysicsStepRate = [this] {
            return mContext.mProject ? mContext.mProject->GetPhysicsStepRate() : physics::kDefaultFixedStepRate;
        };

        mContext.mEditorState->mCommands.mSetPhysicsStepRate = [this]( const core::u32 stepsPerSecond ) {
            if ( mContext.mProject ) {
                mContext.mProject->SetPhysicsStepRate( stepsPerSecond );
                physics::PhysicSystem::Get()->SetFixedStepRate( mContext.mProject->GetPhysicsStepRate() );
            }
        };

        mContext.mEditorState->mCommands.mGetProjectGraphicsApi = [this] {
            return mContext.mProject ? mContext.mProject->GetGraphicsApi() : eastl::nullopt;
        };

        mContext.mEditorState->mCommands.mSetProjectGraphicsApi = [this]( const eastl::optional<rhi::GraphicsAPI> api ) {
            if ( mContext.mProject ) {
                mContext.mProject->SetGraphicsApi( api );
            }
        };

        mContext.mEditorState->mCommands.mGetInputActions = [this]() -> const platform::InputActionMap * {
            return mContext.mProject ? &mContext.mProject->GetInputActions() : nullptr;
        };

        mContext.mEditorState->mCommands.mSetInputActions = [this]( platform::InputActionMap actions ) {
            if ( !mContext.mProject ) {
                return;
            }

            mContext.mProject->SetInputActions( eastl::move( actions ) );

            if ( auto *input{ platform::InputSystem::GetPtr() } ) {
                input->SetActionMap( mContext.mProject->GetInputActions() );
            }
        };

        mContext.mEditorState->mCommands.mGetExecutionOrder = [this]() -> eastl::span<const scripting::ExecutionOrderEntry> {
            return mContext.mProject ? mContext.mProject->GetExecutionOrder() : eastl::span<const scripting::ExecutionOrderEntry>{};
        };

        mContext.mEditorState->mCommands.mSetExecutionOrder = [this]( eastl::vector<scripting::ExecutionOrderEntry> entries ) {
            if ( !mContext.mProject ) {
                return;
            }

            mContext.mProject->SetExecutionOrder( eastl::move( entries ) );
            scripting::ExecutionOrderTable::Set( mContext.mProject->GetExecutionOrder() );
        };

        mContext.mEditorState->mCommands.mGetTagsAndLayers = [this]() -> const scene::TagsAndLayers * {
            return mContext.mProject ? &mContext.mProject->GetTagsAndLayers() : nullptr;
        };

        mContext.mEditorState->mCommands.mSetTagsAndLayers = [this]( scene::TagsAndLayers table ) {
            if ( !mContext.mProject ) {
                return;
            }

            mContext.mProject->SetTagsAndLayers( eastl::move( table ) );
            scene::ProjectTagsAndLayers::Set( mContext.mProject->GetTagsAndLayers() );
        };

        mContext.mEditorState->mCommands.mGetGameClasses = [this]() -> const scripting::GameClasses * {
            return mContext.mProject ? &mContext.mProject->GetGameClasses() : nullptr;
        };

        mContext.mEditorState->mCommands.mSetGameClasses = [this]( const scripting::GameClasses &classes ) {
            if ( mContext.mProject ) {
                mContext.mProject->SetGameClasses( classes );
            }
        };

        mContext.mEditorState->mCommands.mShowScriptWorkspace = [this]() {
            mContext.mLayouts->Select( EditorLayouts::kScriptWorkspace );
        };

        mContext.mEditorState->mCommands.mRequestEditorProjection = [this]( scene::ProjectionType projection ) {
            mContext.mEditorCamera->TransitionProjectionType( projection );
        };
    }

    auto EditorLayer::InitSceneRenderers() -> void {
        MKT_BEGIN_PROFILER();

        const core::WorkScope work{ "Preparing", "the scene view" };

        // Editor renderer
        mContext.mEditorRenderer = ISceneRenderer::Create()
            .SetName( "Scene view" )
            .SetDevice( graphics::RenderSystem::Get()->GetGpuDevice() )
            .SetQuality( graphics::QualityDescription{}.SetResolution( mContext.mEditorState->mResolution ) )
            .SetFlags( SceneRendererFlagsBits::EnableDebugInfo |
                       SceneRendererFlagsBits::EnablePicking |
                       SceneRendererFlagsBits::EnableHighlights |
                       SceneRendererFlagsBits::EnableCaptures )
            .AddFeature( mContext.mSceneGrid.MakeFeature() )
            .Build();
        if ( mContext.mEditorRenderer ) {
            mContext.mEditorRenderer->Initialize();
        }
        mShowRenderingUnavailableNotice = !mContext.mEditorRenderer || !mContext.mEditorRenderer->IsRenderAvailable();

        // Game renderer
        mContext.mGameRenderer = ISceneRenderer::Create()
            .SetName( "Game view" )
            .SetDevice( graphics::RenderSystem::Get()->GetGpuDevice() )
            .SetQuality( mContext.mEditorRenderer->GetQuality() )
            .SetFlags( kGameViewFlags )
            .Build();

        // Thumbnails renderer
        auto thumbnailRendererDesc{ ThumbnailRendererCreateInfo{}
            .SetName( "MainThumbnailRenderer" )
            .SetShaderBasePath( "Resources/Shaders/slang" )
            .SetRenderResolution( mContext.mEditorState->mResolution )
            .SetDevice( graphics::RenderSystem::Get()->GetGpuDevice() ) };
        mContext.mThumbnailRenderer = ThumbnailRenderer::Create( thumbnailRendererDesc );

        if ( mContext.mThumbnailRenderer ) {
            mContext.mThumbnailRenderer->Initialize();
        }

        mContext.mEditorState->mGameRenderer = mContext.mGameRenderer.get();
        mContext.mEditorState->mEditorRenderer = mContext.mEditorRenderer.get();
        mContext.mEditorState->mThumbnailRenderer = mContext.mThumbnailRenderer.get();
        mContext.mImpostorBaker = eastl::make_unique<graphics::ImpostorBaker>( *graphics::RenderSystem::Get()->GetGpuDevice() );
        mContext.mEditorState->mImpostorBaker = mContext.mImpostorBaker.get();
        // The physics debug renderer lives in the renderer.
        mContext.mEditorState->mPhysicsDebugRendererSimple = graphics::RenderSystem::Get().GetPhysicsDebugRenderer();

        // Prepare final image
        mContext.mEditorState->mFinalComposition = mContext.mEditorRenderer->GetFinalImage();
    }

    auto EditorLayer::DrawRenderingUnavailableNotice() -> void {
        MKT_BEGIN_PROFILER();

        const PopupStyle popupStyle{};
        const auto localizedTitle{ imgui::widget::LocalizedLabel(
            "editor_layer_scene_rendering_unavailable",
            "Scene rendering unavailable" ) };

        const core::cstr title{ localizedTitle.c_str() };

        if ( mShowRenderingUnavailableNotice ) {
            ImGui::OpenPopup( title );
            mShowRenderingUnavailableNotice = false;
        }

        ImGui::SetNextWindowSize( ImVec2{ 440.0f, 0.0f }, ImGuiCond_Appearing );

        if ( imgui::widget::BeginDialog( title, nullptr, ImGuiWindowFlags_AlwaysAutoResize ) ) {
            const auto *device{ graphics::RenderSystem::Get()->GetGpuDevice() };
            const core::cstr backend{ rhi::GetGraphicsApiName( device->GetGraphicsApi() ) };
            ImGui::TextWrapped( MKT_LOC( "editor_layer_scene_rendering_is_not_available_with_yet" ).c_str(), backend );
            ImGui::Spacing();
            ImGui::TextWrapped( "%s", MKT_LOC( "editor_layer_you_can_continue_browsing_and_editing_the_project_the_scene" ).c_str() );
            ImGui::Spacing();

            if ( imgui::widget::AccentButton( MKT_LOC( "editor_layer_continue" ).c_str(), ImVec2{ 120.0f, 0.0f } ) ) {
                ImGui::CloseCurrentPopup();
            }

            ImGui::SetItemDefaultFocus();
            imgui::widget::EndDialog();
        }
    }

    auto EditorLayer::InitEditorCamera() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        auto cameraDesc{ scene::SceneCameraDescription{}
            .SetFieldOfView( 45.0f )
            .SetNearPlane( 0.1f )
            .SetFarPlane( 3000.0f )
            .SetTargetWindow( mContext.mWindow )
            .SetAspectRatio( core::as<core::f32>( mContext.mWindow->GetWidth() ), core::as<core::f32>( mContext.mWindow->GetHeight() ) ) };
        mContext.mEditorCamera = eastl::make_unique<scene::SceneCamera>( cameraDesc );
        mContext.mEditorCamera->ResetSettings();
        mContext.mEditorCamera->ResetView();

        mContext.mEditorState->mEditorCamera = mContext.mEditorCamera.get();
        mContext.mEditorState->mActiveCamera = mContext.mEditorCamera.get();
    }

    auto EditorLayer::InitEditorPanels() -> void {
        MKT_BEGIN_PROFILER();
        // In the order of the Window menu.

        mContext.mPanelRegistry.Register<ViewportPanel>( ViewportPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGpuDevice = mContext.mDevice,
            .mGroup = kPanelGroupFirst,
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<GamePreviewPanel>( GamePreviewPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mWindow = mContext.mWindow,
            .mGroup = kPanelGroupFirst,
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<HierarchyPanel>( HierarchyPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = kPanelGroupFirst,
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<InspectorPanel>( InspectorPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mBackgroundTasks = &mContext.mBackgroundTasks,
            .mGroup = kPanelGroupFirst,
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<ContentBrowserPanel>( ContentBrowserPanelDescription{
            .mDevice = graphics::RenderSystem::Get()->GetGpuDevice(),
            .mState = mContext.mEditorState.get(),
            .mBackgroundTasks = &mContext.mBackgroundTasks,
            .mProjectBasePath = ".",
            .mGroup = kPanelGroupFirst,
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<GitPanel>( GitPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGit = &mContext.mGit,
            .mDevice = mContext.mDevice,
            .mGroup = kPanelGroupFirst,
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<RuntimeConsolePanel>( RuntimeConsolePanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = kPanelGroupFirst,
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<MaterialsBrowserPanel>( MaterialsBrowserPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_assets",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<PrefabsBrowserPanel>( PrefabsBrowserPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_assets",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<AnimationsBrowserPanel>( AnimationsBrowserPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_assets",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<MeshPreviewPanel>( MeshPreviewPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_assets",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<UiPreviewPanel>( UiPreviewPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_assets",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<RendererPanel>( RendererPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mOpenGpuProfiler = [this]() {
                mContext.mPanelRegistry.Get<GpuProfilerPanel>()->SetVisible( true );
            },
            .mGroup = "panel_group_rendering",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<LightingPanel>( LightingPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_rendering",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<ShaderPanel>( ShaderPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mDevice = mContext.mDevice,
            .mGroup = "panel_group_rendering",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<EditorCameraPanel>( EditorCameraPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_rendering",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<MaterialEditorPanel>( MaterialEditorPanelDescription{
            .mState = mContext.mEditorState.get(),
            .mDevice = mContext.mDevice,
            .mGroup = "panel_group_materials",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<MaterialFunctionPanel>( MaterialFunctionPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_materials",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<ParameterCollectionPanel>( ParameterCollectionPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_materials",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<FaceShadowPanel>( FaceShadowPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mTasks = &mContext.mBackgroundTasks,
            .mGroup = "panel_group_materials",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<SpriteSheetPanel>( SpriteSheetPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
        } );

        mContext.mPanelRegistry.Register<LandscapePanel>( LandscapePanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_world",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<TilePalettePanel>( TilePalettePanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_world",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<CanvasEditorPanel>( CanvasEditorPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_world",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<CanvasElementsPanel>( CanvasElementsPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_world",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<WaterPanel>( WaterPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_world",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<WorldPartitionPanel>( WorldPartitionPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_world",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<ParticleSimulationPanel>( ParticleSimulationPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_world",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<FracturePanel>( FracturePanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mTasks = &mContext.mBackgroundTasks,
            .mGroup = "panel_group_world",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<SimulationSettingsPanel>( SimulationSettingsPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_world",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<SequencerPanel>( SequencerPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_animation",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<AnimationGraphPanel>( AnimationGraphPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_animation",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<RigPanel>( RigPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_animation",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<ClipSettingsPanel>( ClipSettingsPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_animation",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<AudioMixerPanel>( AudioMixerPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_audio",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<AudioPanel>( AudioPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_audio",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<AudioProfilerPanel>( AudioProfilerPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_audio",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<VideoViewerPanel>( VideoViewerPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mDevice = mContext.mDevice,
            .mGroup = "panel_group_audio",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<ScriptGraphPanel>( ScriptGraphPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_scripting",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<CompilerStatusPanel>( CompilerStatusPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_scripting",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<StatsPanel>( StatsPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_performance",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<GpuProfilerPanel>( GpuProfilerPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGpuDevice = mContext.mDevice,
            .mGroup = "panel_group_performance",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<FrameGraphPanel>( FrameGraphPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_performance",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<NetworkPanel>( NetworkPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_performance",
            .mIsToggleable = true } );

#if defined( MIKOTO_EDITOR_TRACY_VIEWER )
        mContext.mPanelRegistry.Register<InstrumentationPanel>();
#endif

        mContext.mPanelRegistry.Register<SequenceRenderPanel>( SequenceRenderPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mDevice = mContext.mDevice,
            .mGroup = "panel_group_render_to_file",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<ReferenceRenderPanel>( ReferenceRenderPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mDevice = mContext.mDevice,
            .mGroup = "panel_group_render_to_file",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<HistoryPanel>( HistoryPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = kPanelGroupLast,
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<AssistantPanel>( AssistantPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mMcp = mContext.mMcp,
            .mGroup = kPanelGroupLast,
            .mIsToggleable = true } );

        // The Edit and Help menus open these.
        mContext.mPanelRegistry.Register<PreferencesPanel>( PreferencesPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mMcp = mContext.mMcp,
            .mViewportPanel = mContext.mPanelRegistry.Get<ViewportPanel>(),
            .mCameraPanel = mContext.mPanelRegistry.Get<EditorCameraPanel>(),
            .mActions = mContext.mActionManager.get(),
            .mOpenRenderer = [this]() {
                mContext.mPanelRegistry.Get<RendererPanel>()->SetVisible( true );
            },
            .mGroup = "",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<DebuggerPanel>( DebuggerPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mGroup = "panel_group_performance",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<ExportPanel>( ExportPanelCreateInfo{
            .mState = mContext.mEditorState.get(),
            .mTasks = &mContext.mBackgroundTasks,
            .mDevice = mContext.mDevice,
            .mGetProject = [this]() -> project::Project * {
                return mContext.mEditorState->mHasProject && !mContext.mEditorState->mViewerMode ? mContext.mProject.GetPtr() : nullptr;
            },
            .mIsBusy = [this] { return mContext.mWorkspace->IsWorkspaceBusy(); },
            .mSaveProject = [this] { mContext.mWorkspace->SaveProject(); },
            .mShowCompiler = [this] { mContext.mPanelRegistry.Get<CompilerStatusPanel>()->Focus(); },
            .mGroup = "",
            .mIsToggleable = true } );

        mContext.mPanelRegistry.Register<AboutPanel>( AboutPanelCreateInfo{
            .mGroup = "",
            .mIsToggleable = true } );
    }

    auto EditorLayer::InitActionCallbacks() -> void {
        MKT_BEGIN_PROFILER();
        mContext.mActionManager = eastl::make_unique<platform::ActionManager>( platform::ActionManagerCreateInfo{} );
        mContext.mActionManager->Initialize();
        mContext.mActionManager->Bind( platform::KeyCode::Key_N, platform::ModKey::eControl, [this]() {
            mContext.mWorkspace->CreateScene();
        },
            "editor_layer_new_scene" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_L, platform::ModKey::eControl, [this]() {
            mContext.mWorkspace->OpenScene();
        },
            "editor_layer_open_scene" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_S, platform::ModKey::eControl, [this]() {
            mContext.mWorkspace->SaveScene();
        },
            "editor_layer_save_scene" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_S, platform::ModKey::eControl | platform::ModKey::eShift, [this]() {
            mContext.mWorkspace->SaveSceneAs();
        },
            "editor_layer_save_scene_as" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_D, platform::ModKey::eControl, [this]() {
            ( void )DuplicateActors( *mContext.mEditorState, mContext.mEditorState->mSelectedEntityIDs );
        },
            "shortcut_duplicate_selection" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_Z, platform::ModKey::eControl, [this]() {
            mContext.mEditorState->GetFocusedUndo().RequestUndo();
        },
            "shortcut_undo" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_Z, platform::ModKey::eControl | platform::ModKey::eShift, [this]() {
            mContext.mEditorState->GetFocusedUndo().RequestRedo();
        },
            "shortcut_redo" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_Y, platform::ModKey::eControl, [this]() {
            mContext.mEditorState->GetFocusedUndo().RequestRedo();
        },
            "shortcut_redo_alternate" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_P, platform::ModKey::eControl, [this]() {
            MKT_CORE_LOGGER_DEBUG( "You pressed Ctrl + P (Create project)" );
            mContext.mWorkspace->CreateProject();
        },
            "editor_layer_new_project" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_U, platform::ModKey::eControl, [this]() {
            MKT_CORE_LOGGER_DEBUG( "You pressed Ctrl + U (Open project)" );
            mContext.mWorkspace->OpenProject();
        },
            "editor_layer_open_project" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_G, platform::ModKey::eControl, [this]() {
            mContext.mWorkspace->SaveProject();
            MKT_CORE_LOGGER_DEBUG( "You pressed Ctrl + G (Save project)" );
        },
            "editor_layer_save_project" );

        // In other panels these keys are for what is picked there.
        const auto bindToActors{ [this]( const platform::KeyCode key, const cstr description, eastl::function<void( EditorState & )> action ) {
            mContext.mActionManager->Bind( key, platform::ModKey::eControl, [this, action = eastl::move( action )]() {
                auto &state{ *mContext.mEditorState };
                const bool isFocused{ mContext.mPanelRegistry.Get<ViewportPanel>()->IsFocused() || mContext.mPanelRegistry.Get<HierarchyPanel>()->IsFocused() };

                if ( isFocused && state.mActiveScene && !state.mRuntimeActive ) {
                    action( state );
                }
            },
                description );
        } };

        bindToActors( platform::KeyCode::Key_A, "editor_layer_select_all", []( EditorState &state ) { state.SelectAll(); } );
        bindToActors( platform::KeyCode::Key_X, "editor_layer_cut", [this]( EditorState &state ) { mContext.mClipboard.Cut( state ); } );
        bindToActors( platform::KeyCode::Key_C, "editor_layer_copy", [this]( EditorState &state ) { mContext.mClipboard.Copy( state ); } );
        bindToActors( platform::KeyCode::Key_V, "editor_layer_paste", [this]( EditorState &state ) { mContext.mClipboard.Paste( state ); } );

        mContext.mActionManager->Bind( platform::KeyCode::Key_I, platform::ModKey::eControl, [this]() {
            MKT_CORE_LOGGER_DEBUG( "You pressed Ctrl + I (ImguiDebugInfo)" );

            mContext.mShowImGuiDebugInfo = !mContext.mShowImGuiDebugInfo;
        },
            "editor_layer_display_imgui_debug_info" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_N, platform::ModKey::eControl | platform::ModKey::eAlt, [this]() {
            if ( mContext.mEditorState->mActiveScene && !mContext.mEditorState->mRuntimeActive ) {
                mContext.mPanelRegistry.Get<HierarchyPanel>()->CreateEmpty();
            }
        },
            "hierarchy_empty_object" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_C, platform::ModKey::eControl | platform::ModKey::eShift, [this]() {
            mContext.mPanelRegistry.Get<RuntimeConsolePanel>()->FocusCommandInput();
        },
            "editor_layer_console" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_7, platform::ModKey::eControl, [this]() {
            mContext.mPanelRegistry.Get<StatsPanel>()->SetVisible( true );
        },
            "editor_layer_stats" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_Comma, platform::ModKey::eControl | platform::ModKey::eShift, [this]() {
            mContext.mPanelRegistry.Get<GpuProfilerPanel>()->SetVisible( true );
        },
            "gpu_profiler_title" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_Period, platform::ModKey::eControl | platform::ModKey::eShift, [this]() {
            auto &detail{ mContext.mEditorState->mGpuOverlay };
            detail = static_cast<graphics::GpuOverlayDetail>( ( static_cast<core::u32>( detail ) + 1 ) % static_cast<core::u32>( graphics::GpuOverlayDetail::eCount ) );
        },
            "shortcut_gpu_overlay" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_1, platform::ModKey::eControl, [this]() {
            MKT_CORE_LOGGER_DEBUG( "You pressed Ctrl + 1 (Translation Guizmo)" );
            ViewportPanel *scenePanel{ mContext.mPanelRegistry.Get<ViewportPanel>() };

            if ( scenePanel ) {
                scenePanel->SetGizmoType( imgui::GizmoType::eTranslation );
            }
        },
            "shortcut_gizmo_translate" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_2, platform::ModKey::eControl, [this]() {
            MKT_CORE_LOGGER_DEBUG( "You pressed Ctrl + 2 (Rotation Guizmo)" );
            ViewportPanel *scenePanel{ mContext.mPanelRegistry.Get<ViewportPanel>() };

            if ( scenePanel ) {
                scenePanel->SetGizmoType( imgui::GizmoType::eRotation );
            }
        },
            "shortcut_gizmo_rotate" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_3, platform::ModKey::eControl, [this]() {
            MKT_CORE_LOGGER_DEBUG( "You pressed Ctrl + 3 (Scale Guizmo)" );
            ViewportPanel *scenePanel{ mContext.mPanelRegistry.Get<ViewportPanel>() };

            if ( scenePanel ) {
                scenePanel->SetGizmoType( imgui::GizmoType::eScale );
            }
        },
            "shortcut_gizmo_scale" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_4, platform::ModKey::eControl, [this]() {
            // Ignored unless the universal gizmo is allowed in the viewport settings.
            if ( auto *scenePanel{ mContext.mPanelRegistry.Get<ViewportPanel>() } ) {
                scenePanel->SetGizmoType( imgui::GizmoType::eUniversal );
            }
        },
            "shortcut_gizmo_universal" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_Delete, platform::ModKey::eNone, [this]() {
            // There the key deletes the picked element, not the canvas.
            if ( mContext.mPanelRegistry.Get<CanvasEditorPanel>()->IsFocused() || mContext.mPanelRegistry.Get<CanvasElementsPanel>()->IsFocused() ) {
                return;
            }

            // A copy: deleting clears the selection.
            const auto selection{ mContext.mEditorState->mSelectedEntityIDs };
            DeleteActors( *mContext.mEditorState, selection );
        },
            "shortcut_delete_selection" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_F11, platform::ModKey::eNone, [this]() {
            mContext.mChrome->ToggleViewportPresentation( ScreenPresentTarget::eScene );
        },
            "shortcut_toggle_viewport_fullscreen" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_F8, platform::ModKey::eNone, [this]() {
            mContext.mChrome->ToggleViewportPresentation( ScreenPresentTarget::eGame );
        },
            "shortcut_toggle_game_fullscreen" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_F10, platform::ModKey::eNone, [this]() {
            mContext.mChrome->ToggleImmersive();
        },
            "shortcut_toggle_immersive" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_Page_Up, platform::ModKey::eControl, [this]() {
            mContext.mLayouts->Step( -1 );
        },
            "shortcut_previous_workspace" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_Page_Down, platform::ModKey::eControl, [this]() {
            mContext.mLayouts->Step( 1 );
        },
            "shortcut_next_workspace" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_F5, platform::ModKey::eNone, [this]() {
            StartPlaying( *mContext.mEditorState );
        },
            "shortcut_play" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_F5, platform::ModKey::eShift, [this]() {
            StopPlaying( *mContext.mEditorState );
        },
            "shortcut_stop" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_F4, platform::ModKey::eNone, [this]() {
            mDisplayPhysicsPanelLines = !mDisplayPhysicsPanelLines;
        },
            "shortcut_toggle_physics_lines" );

        mContext.mActionManager->Bind( platform::KeyCode::Key_F6, platform::ModKey::eNone, [this]() {
            mDisplayPhysicsPanelTriangles = !mDisplayPhysicsPanelTriangles;
        },
            "shortcut_toggle_physics_triangles" );
    }

    // A window with one picture, as wide as the window.
    static auto DrawPictureWindow( const core::cstr name, const rhi::TextureHandle &picture, bool &isOpen ) -> void {
        static constexpr ImVec2 kFirstSize{ 640.0f, 400.0f };

        if ( !isOpen || !picture ) {
            return;
        }

        ImGui::SetNextWindowSize( kFirstSize, ImGuiCond_FirstUseEver );

        if ( ImGui::Begin( name, &isOpen ) ) {
            const auto width{ ImGui::GetContentRegionAvail().x };
            const auto height{ width * core::as<core::f32>( picture->GetHeight() ) / core::as<core::f32>( picture->GetWidth() ) };
            ImGui::Image( imgui::ImGuiService::Get()->GetTextureID( picture ), ImVec2{ width, height } );
        }

        ImGui::End();
    }

    auto EditorLayer::UpdateDockSpacePanels( float ts ) -> void {
        MKT_BEGIN_PROFILER_NAMED();
        const memory::AllocationScope memoryOwner{ "Editor/Panels" };

        if ( mContext.mChrome->IsGrowing() ) {
            return;
        }

        for ( const auto &panel: mContext.mPanelRegistry | std::ranges::views::values ) {
            // Viewports remain interactive during Play, including Scene's Stop button.
            // ViewportPanel guards authoring actions locally while observing the runtime.
            const bool viewportPanel{ panel.get() == mContext.mPanelRegistry.Get<GamePreviewPanel>() ||
                                      panel.get() == mContext.mPanelRegistry.Get<ViewportPanel>() };
            const bool independentPanel{ panel.get() == mContext.mPanelRegistry.Get<AudioPanel>() ||
                                         panel.get() == mContext.mPanelRegistry.Get<DebuggerPanel>()
#if defined( MIKOTO_EDITOR_TRACY_VIEWER )
                                         || panel.get() == mContext.mPanelRegistry.Get<InstrumentationPanel>()
#endif
            };
            ImGui::BeginDisabled( !independentPanel && ( !mContext.mEditorState->HasWorkspace() ||
                                                           ( mContext.mEditorState->mRuntimeActive && !viewportPanel ) ) );
            panel->OnRender( ts );
            ImGui::EndDisabled();
        }

        // Scripts can change while the game runs, and are loaded again then.
        mContext.mPanelRegistry.Get<HierarchyPanel>()->DrawScriptEditor();
        mContext.mWorkspace->DrawProjectLauncher();

        // Make physics debug image dockable
        if ( mContext.mEditorState->mPhysicsDebugRendererSimple ) {
            const auto &physics{ *mContext.mEditorState->mPhysicsDebugRendererSimple };
            DrawPictureWindow( "Physics Debug Lines", physics.GetLinesImage(), mDisplayPhysicsPanelLines );
            DrawPictureWindow( "Physics Debug Triangles", physics.GetTrianglesImage(), mDisplayPhysicsPanelTriangles );
        }
    }

    // The first selected actor that is a reflection probe, or zero.
    MKT_NODISCARD static auto FindSelectedProbe( const EditorState &state ) -> core::u64 {
        for ( const auto id: state.mSelectedEntityIDs ) {
            const auto *actor{ state.mActiveScene ? state.mActiveScene->FindByID( id ) : nullptr };

            if ( actor && actor->HasComponent<scene::ReflectionProbeComponent>() ) {
                return id;
            }
        }

        return 0;
    }

    auto EditorLayer::RenderScene( float timeStep ) -> void {
        MKT_BEGIN_PROFILER();
        // Only a submitted Scene image needs this renderer; maximized Game uses its own camera/render graph.
        const bool requested{ mContext.mEditorState->mScenePreviewRequested };

        if ( requested && mContext.mEditorRenderer->IsRenderAvailable() ) {
            mContext.mEditorState->ValidateSelection();
            mContext.mEditorState->RefreshSelection();
            const auto &state{ *mContext.mEditorState };
            const auto &view{ state.mViewSettings };

            mContext.mSceneGrid.SetShown( view.mShowGrid );
            mContext.mSceneGrid.SetLook( state.mSceneViewStyle.mGrid );
            mContext.mSceneGrid.SetPlane( state.mIsFlatWorkspace ? GridPlane::eFront : GridPlane::eGround );

            EditRendererSettings( *mContext.mEditorRenderer, [&]( graphics::SceneRenderSettings &settings ) {
                auto &options{ settings.mView };
                options.mHighlights = { { .mActors = state.mSelectedEntityIDs, .mStyle = state.mSceneViewStyle.mSelection } };
                options.mShownReflectionProbe = FindSelectedProbe( state );
                options.mWireframeOverlay = mContext.mShowPolygonComplexity;
                options.mArmatureDebugMode = view.mArmatureDebugMode;
                options.mPhysicsDebug.mSelectedEntity = mContext.mEditorState->mSelectedEntityID;
                options.mPhysicsDebug.mLineWidth = view.mLineWidth;

                auto &volumes{ options.mSceneVolumes };
                volumes.mShowBounds = view.mShowBounds;
                volumes.mWindDebugView = view.mWindDebugView;
                volumes.mShowCameraFrustums = view.mShowCameraFrustums;
                volumes.mShowPointLightRanges = view.mShowPointLightRanges;
                volumes.mShowSpotLightRanges = view.mShowSpotLightRanges;
                volumes.mShowAudioListeners = view.mShowAudioListeners;
                volumes.mShowNavigation = view.mShowNavigation;
                volumes.mSelectedOnly = view.mCameraLightVolumesSelectedOnly;
                volumes.mSelectedEntity = mContext.mEditorState->mSelectedEntityID;
                volumes.mGameViewport = mContext.mEditorState->mGamePreviewSize;
                volumes.mLineWidth = view.mLineWidth;
            } );

            mContext.mEditorRenderer->PrepareView( {
                .mWorld = mContext.mEditorState->mActiveScene,
                .mCamera = mContext.mEditorCamera.get(),
                .mCullingDebugCamera = mContext.mEditorState->mGameCamera,
            } );
            mContext.mEditorRenderer->Render();
            mContext.mEditorState->mFinalComposition = mContext.mEditorRenderer->GetFinalImage();
        }

        if ( mContext.mEditorState->mPhysicsDebugRendererSimple && ( mDisplayPhysicsPanelLines || mDisplayPhysicsPanelTriangles ) ) {
            mContext.mEditorState->mPhysicsDebugRendererSimple->Render();
        }
    }

    auto EditorLayer::UpdateViewportState( float ) -> void {
        MKT_BEGIN_PROFILER();
        ViewportPanel *panel{ mContext.mPanelRegistry.Get<ViewportPanel>() };
        panel->SetTexture( mContext.mEditorState->mFinalComposition );
    }

    auto EditorLayer::UpdateSceneState( float ts ) -> void {
        MKT_BEGIN_PROFILER();
        scene::SceneManager::Get()->CollectRetiredScenes();
        auto *scene{ mContext.mEditorState->mActiveScene };

        // Camera-relative rendering: the origin stays near the camera that draws.
        // The editor camera lives relative to the origin, so it moves back by the shift and
        // stays where it was in absolute terms; game cameras follow their entities.
        if ( const auto *camera{ mContext.mEditorState->mActiveCamera } ) {
            const auto shift{ scene->FollowOrigin( scene->GetOrigin() + core::double3{ camera->GetPosition() } ) };

            if ( shift != core::double3{ 0.0 } ) {
                mContext.mEditorCamera->TranslateView( -core::float3{ shift } );
            }
        }

        // A sequence render takes over the world's clock ( SequenceRenderPanel ).
        auto &state{ *mContext.mEditorState };

        if ( state.mSequenceStepping ) {
            scene->Update( state.mSequenceStep );
            state.mSequenceStep = 0.0f;
        }
        else {
            scene->Update( ts );
            mContext.mPlaySession->UpdateGuests( ts );
        }

        state.ValidateSelection();
    }

    auto EditorLayer::UpdateCameraState( float ts ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        ViewportPanel *scenePanel{ mContext.mPanelRegistry.Get<ViewportPanel>() };
        mContext.mEditorCamera->SetViewportSize( eastl::max( scenePanel->GetWidth(), 1.0f ), eastl::max( scenePanel->GetHeight(), 1.0f ) );

        mContext.mEditorCamera->Update( ts );
        mContext.mEditorState->mCameraPilot.Update( *mContext.mEditorState );
    }

    auto EditorLayer::UpdateRendererState( float ts ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( mContext.mEditorState->mPhysicsDebugRendererSimple ) {
            mContext.mEditorState->mPhysicsDebugRendererSimple->SetCamera( mContext.mEditorCamera.get() );
        }

        scene::SceneCamera *renderCamera{ mContext.mEditorCamera.get() };

        // Edits to the scene's main camera show in the editor view at once.
        mContext.mWorkspace->ApplySceneLook( *mContext.mEditorState->mActiveScene );

        ViewportPanel *scenePanel{ mContext.mPanelRegistry.Get<ViewportPanel>() };
        renderCamera->SetViewportSize( glm::max( scenePanel->GetWidth(), 1.0f ), glm::max( scenePanel->GetHeight(), 1.0f ) );

        mContext.mEditorState->mActiveCamera = renderCamera;
    }

    // Projects, scene files and workspace transitions.
}// namespace mikoto::editor
