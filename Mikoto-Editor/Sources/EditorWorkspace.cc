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

#include <Panels/ViewportPanel.hh>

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

#include <Scripting/ScriptingService.hh>
#include <Scripting/Behaviour/ExecutionOrder.hh>

#if defined( MIKOTO_EDITOR_TRACY_VIEWER )
#endif
#include <Application/RenderOutputViews.hh>
#include <Application/RendererTools.hh>
#include <Layers/EditorLayer.hh>

#include <Panels/ContentBrowserPanel.hh>

#include <Layers/EditorWidgets.hh>

namespace mikoto::editor {

    // Shows the world's sky when it has one, otherwise the clear colour, exposed like a new camera.
    static auto GetCameralessLook( const scene::World &world ) -> scene::CameraLook {
        const bool sky{ world.GetEnvironmentMaterial() || world.GetEnvironmentLightingSource() == scene::EnvironmentLightingSource::eAtmosphere };
        auto look{ kDefaultViewLook };
        look.mGamma = scene::kDefaultCameraGamma;
        look.mExposure = scene::kDefaultCameraExposure;
        look.mClearFlags = sky ? scene::CameraClearFlags::eSkybox : scene::CameraClearFlags::eClearColor;
        return look;
    }
    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::platform;
    using namespace mikoto::renderer;
    using namespace mikoto::renderer::rhi;

    auto EditorWorkspace::IsWorkspaceBusy() const -> bool {
        MKT_BEGIN_PROFILER();
        return mContext.mNewProjectDialog.IsOpen() || mContext.mWorkspaceOperation.IsVisible() || mContext.mPendingWorkspaceAction != WorkspaceAction::eNone ||
               mDeferredWorkspaceAction != WorkspaceAction::eNone;
    }

    auto EditorWorkspace::InitEmptyScene() -> void {
        MKT_BEGIN_PROFILER();

        // An empty scratch scene keeps renderer/panel contracts valid before
        // a project is selected. It contains no demo assets or entities.
        mContext.mEditorState->mActiveScene = scene::SceneManager::Get()->CreateScene( "Untitled" );

        mContext.mEditorState->mCommands.mRequestPlay = [this] {
            mContext.mPlayRequested = true;
        };

        mContext.mEditorState->mCommands.mRequestStop = [this] {
            mContext.mStopRequested = true;
        };
    }

    auto EditorWorkspace::ApplyTextureCompression( bool enabled ) -> void {
        auto *assets{ asset::AssetRegistryService::GetPtr() };

        if ( assets->IsTextureCompressionEnabled() == enabled ) {
            return;
        }

        engine::Engine::Get()->WaitForBackgroundTasks();

        mContext.mDevice->WaitIdle();
        assets->SetCompressTextures( enabled );
    }

    auto EditorWorkspace::ActivateProject( project::ProjectHandle project, scene::World *scene ) -> void {
        MKT_BEGIN_PROFILER();

        // First: scenes and scripts name their scripts and assets relative to the project.
        scripting::ScriptingService::Get()->SetProject( project->GetLocation().GetDirectory(), project->GetAssetsDirectory(), project->GetCacheDirectory(), true );

        project->RestoreMainCamera( *mContext.mEditorCamera, scene );
        mContext.mPanelRegistry.Get<ContentBrowserPanel>()->SetProjectDirectory( project->GetAssetsDirectory(), project->GetCacheDirectory() );

        ActivateScene( scene, project->GetScenePath() );
        mContext.mWorldSelector.Close();

        mContext.mProject = eastl::move( project );
        mContext.mEditorState->mHasProject = true;
        mContext.mEditorState->mSandboxMode = false;
        mContext.mProject->SetMainCamera( mContext.mEditorCamera.get(), mContext.mEditorState->mActiveScene );
        mContext.mEditorState->mEditorRenderer->ApplySettings( mContext.mProject->GetSceneRendererSettings() );
        mContext.mEditorState->mResolution = mContext.mProject->GetSceneRendererSettings().mResolution;
        physics::PhysicSystem::Get()->SetFixedStepRate( mContext.mProject->GetPhysicsStepRate() );

        if ( auto *input{ platform::InputSystem::GetPtr() } ) {
            input->SetActionMap( mContext.mProject->GetInputActions() );
        }

        scripting::ExecutionOrderTable::Set( mContext.mProject->GetExecutionOrder() );

        mContext.mWorkflowError.clear();

        mContext.mEditorState->mScriptSolution = {};
        mContext.mEditorState->mScriptProject = {};

        try {
            mContext.mEditorState->mScriptSolution = mContext.mProject->EnsureScriptProject(
                filesystem::Path{ "Resources/Scripting/Mikoto.ScriptCore.dll" }.ToAbsolute() );
            mContext.mEditorState->mScriptProject = mContext.mProject->GetScriptProjectPath();
        } catch ( const std::exception &error ) {
            mContext.mWorkflowError = error.what();
        }
    }

    auto EditorWorkspace::PersistEditorCamera() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mContext.mProject || !mContext.mEditorCamera || mContext.mEditorState->mSandboxMode ) {
            return;
        }

        // Called only by explicit saves. Preserve the manifest's last saved
        // scene path when saving settings on exit. Capture the editor camera,
        // never Play's camera.
        mContext.mProject->SetMainCamera( mContext.mEditorCamera.get(), mContext.mEditorState->mActiveScene );
        mContext.mProject->SetSceneRendererSettings( mContext.mEditorState->mEditorRenderer->GetSettings() );
        mContext.mProject->Serialize( mContext.mProject->GetLocation() );
        mContext.mEditorState->mUndo.MarkSaved( { .mKind = UndoDocumentKind::eProjectSettings } );
    }

    auto EditorWorkspace::ApplySceneLook( scene::World &scene ) -> void {
        MKT_BEGIN_PROFILER();
        const scene::CameraComponent *primary{};

        for ( auto [entity, camera, tag]: scene.GetRegistry().view<scene::CameraComponent, scene::TagComponent>().each() ) {
            if ( !tag.IsActive() || !camera.HasCamera() ) {
                continue;
            }

            if ( !primary || camera.IsMainCamera() ) {
                primary = &camera;
            }

            if ( camera.IsMainCamera() ) {
                break;
            }
        }

        auto look{ primary ? primary->GetCamera().GetLook() : GetCameralessLook( scene ) };
        const auto &view{ mContext.mEditorState->mViewSettings };

        if ( view.mExposureOverride ) {
            look.mExposure = view.mExposure;
        }

        mContext.mEditorCamera->SetLook( look );
    }

    auto EditorWorkspace::ActivateScene( scene::World *scene, const filesystem::Path &path ) -> void {
        MKT_BEGIN_PROFILER();
        // Complete submissions referencing the outgoing scene before releasing
        // its materials. Imports may defer CPU destruction until a later update.
        mContext.mDevice->WaitIdle();
        // Scene and Game must stop presenting the outgoing project's textures
        // immediately, including hidden views that have not rendered recently.
        mContext.mEditorRenderer->InvalidateSceneOutput();
        mContext.mGameRenderer->InvalidateSceneOutput();
        mContext.mEditorState->mFinalComposition.Reset();
        if ( auto *viewport{ mContext.mPanelRegistry.Get<ViewportPanel>() } ) {
            viewport->SetTexture( {} );
            viewport->SuspendInput();
        }
        scene::World *previous{ mContext.mEditorState->mActiveScene };
        mContext.mEditorState->SelectEntity( nullptr );

        // The steps name the outgoing scene's actors; asset steps go too, keeping one order.
        mContext.mEditorState->mUndo.Clear();

        if ( previous ) {
            previous->SetState( scene::WorldState::eIdle );
        }

        mContext.mEditorState->mActiveScene = scene;
        mContext.mEditorState->mSavedSceneCompression = scene->IsCompressionEnabled();
        mContext.mEditorState->mActiveScenePath = path;
        if ( mContext.mProject ) {
            // Keep the editor camera's external volume reference on the active
            // scene; do not retain an outgoing scene through project settings.
            mContext.mProject->SetMainCamera( mContext.mEditorCamera.get(), scene );
        }

        ApplySceneLook( *scene );

        if ( previous != scene ) {
            scene::SceneManager::Get()->Unload( previous );
        }
    }

    auto EditorWorkspace::CreateProject() -> void {
        MKT_BEGIN_PROFILER();
        if ( mContext.mEditorState->mSandboxMode || mContext.mEditorState->mRuntimeActive ) {
            return;
        }
        if ( !ConfirmWorkspaceChange( WorkspaceAction::eCreateProject ) ) {
            return;
        }
        filesystem::Path location{};
        if ( mContext.mProject ) {
            location = filesystem::Path{ mContext.mProject->GetLocation().GetPathTyped<std::filesystem::path>().parent_path().parent_path() };
        }
        else if ( const char *documents{ SDL_GetUserFolder( SDL_FOLDER_DOCUMENTS ) } ) {
            location = filesystem::Path{ filesystem::Path{ documents }.GetPathTyped<std::filesystem::path>() / "Mikoto Projects" };
        }
        else {
            location = filesystem::Path{ std::filesystem::current_path() / "Projects" };
        }
        mContext.mWorldSelector.Close();
        mContext.mNewProjectDialog.Open( location );
    }

    auto EditorWorkspace::CreateProjectFromSettings() -> void {
        const auto settings{ mContext.mNewProjectDialog.GetSettings() };
        const auto validation{ settings.GetValidationError() };
        if ( !validation.empty() ) {
            mContext.mNewProjectDialog.SetError( MKT_LOC( validation.c_str() ) );
            return;
        }
        scene::World *createdScene{};
        const bool previousCompression{ asset::AssetRegistryService::Get()->IsTextureCompressionEnabled() };
        try {
            const auto target{ settings.GetProjectFile() };
            const auto folder{ target.GetPathTyped<std::filesystem::path>().parent_path() };
            std::filesystem::create_directories( folder.parent_path() );
            if ( !std::filesystem::create_directory( folder ) && !std::filesystem::is_empty( folder ) ) {
                MKT_THROW_RUNTIME_ERROR( MKT_LOC( "project_setup_destination_exists" ).c_str() );
            }
            auto project{ project::ProjectHandle::New( settings.mName ) };
            project->SetLocation( target );
            project->SetCompressTextures( settings.mCompressTextures );
            project->SetSceneRendererSettings( settings.mRenderer );
            std::filesystem::create_directories( project->GetAssetsDirectory().GetPathTyped<std::filesystem::path>() / "Scenes" );
            std::filesystem::create_directories( project->GetCacheDirectory().GetPathTyped<std::filesystem::path>() );
            ApplyTextureCompression( settings.mCompressTextures );
            createdScene = CreateStarterScene( *project );
            createdScene->SetCompressionEnabled( settings.mCompressScene );
            const filesystem::Path scenePath{ project->GetAssetsDirectory().GetPathTyped<std::filesystem::path>() / "Scenes" /
                ( settings.mCompressScene ? "Starter Scene.mktscn.zst" : "Starter Scene.mktscn" ) };
            createdScene->Serialize( scenePath );
            project->SetScenePath( scenePath );
            scene::SceneCamera initialCamera{};
            SetStarterWorldCamera( initialCamera );
            project->SetMainCamera( &initialCamera, createdScene );
            // Persist the starter world and its initial view before replacing the
            // current workspace. Canceling the form never creates project files.
            project->Serialize( target );
            ActivateProject( project, createdScene );
            core::CVarRegistry::Get().SetValue<eastl::string>( "project_name", settings.mName );
            mContext.mNewProjectDialog.Close();
        } catch ( const std::exception &error ) {
            if ( createdScene && createdScene != mContext.mEditorState->mActiveScene ) {
                scene::SceneManager::Get()->Unload( createdScene );
            }
            ApplyTextureCompression( mContext.mProject ? mContext.mProject->GetCompressTextures() : previousCompression );
            mContext.mNewProjectDialog.SetError( error.what() );
        }
    }

    auto EditorWorkspace::OpenProject( filesystem::Path path, bool sandbox ) -> void {
        MKT_BEGIN_PROFILER();
        sandbox = sandbox || mContext.mEditorState->mSandboxMode;

        if ( sandbox ) {
            if ( path.IsEmpty() ) {
                return;
            }

            const auto root{ std::filesystem::weakly_canonical( "Resources/Demo Projects" ) };
            const auto target{ std::filesystem::weakly_canonical( path.GetPathTyped<std::filesystem::path>() ) };
            const auto relative{ target.lexically_relative( root ) };

            if ( relative.empty() || relative.is_absolute() || *relative.begin() == ".." ) {
                return;
            }
        }

        if ( !ConfirmWorkspaceChange( WorkspaceAction::eOpenProject, path ) ) {
            return;
        }

        if ( mContext.mEditorState->mRuntimeActive ) {
            return;
        }

        if ( path.IsEmpty() ) {
            path = filesystem::OpenFileDialog( { { MKT_LOC( "editor_layer_mikoto_project" ).c_str(), "mktproj,mktprj" } } );
        }

        if ( path.IsEmpty() ) {
            return;
        }

        struct LoadState {
            project::ProjectHandle mProject{};
            scene::World *mScene{};
        };
        auto state{ std::make_shared<LoadState>() };
        mContext.mWorkflowError.clear();
        const bool started{ mContext.mWorkspaceOperation.Start( MKT_LOC( "editor_layer_opening_project" ).c_str(), path.GetC_Str(), { { MKT_LOC( "editor_layer_reading_project_configuration" ).c_str(), [this, state, path]() {
                                                                                                                                  state->mProject = mProjectSerializer.Deserialize( path ).As<project::Project>();

                                                                                                                                  if ( !state->mProject ) {
                                                                                                                                      MKT_THROW_RUNTIME_ERROR( MKT_LOC( "editor_layer_could_not_open_project" ).c_str() );
                                                                                                                                  }

                                                                                                                                  std::filesystem::create_directories( state->mProject->GetAssetsDirectory().GetPathTyped<std::filesystem::path>() );
                                                                                                                                  std::filesystem::create_directories( state->mProject->GetCacheDirectory().GetPathTyped<std::filesystem::path>() );
                                                                                                                              } },
                                                                                                                               { MKT_LOC( "editor_layer_loading_the_project_scene_and_assets" ).c_str(), [this, state]() {
                                                                                                                                    const auto &loaded{ state->mProject };
                                                                                                                                    const bool previous{ asset::AssetRegistryService::Get()->IsTextureCompressionEnabled() };

                                                                                                                                    try {
                                                                                                                                        ApplyTextureCompression( loaded->GetCompressTextures() );
                                                                                                                                        state->mScene = loaded->GetScenePath().IsEmpty() ? CreateStarterScene( *loaded ) : scene::SceneManager::Get()->Load( loaded->GetScenePath() );

                                                                                                                                        if ( !state->mScene ) {
                                                                                                                                            MKT_THROW_RUNTIME_ERROR( MKT_LOC( "editor_layer_could_not_open_the_project_s_scene" ).c_str() );
                                                                                                                                        }

                                                                                                                                        // Used by the APP to display in the window header
                                                                                                                                        auto &cVars{ core::CVarRegistry::Get() };
                                                                                                                                        cVars.SetValue<eastl::string>( "project_name", loaded->GetName().data() );
                                                                                                                                    } catch ( ... ) {
                                                                                                                                        ApplyTextureCompression( previous );
                                                                                                                                        throw;
                                                                                                                                    }
                                                                                                                                } },
                                                                                                                               { MKT_LOC( "editor_layer_applying_project_and_renderer_settings" ).c_str(), [this, state, sandbox]() {
                                                                                                                                    ActivateProject( state->mProject, state->mScene );
                                                                                                                                    mContext.mEditorState->mSandboxMode = sandbox;

                                                                                                                                    if ( sandbox ) {
                                                                                                                                        MatchEditorCameraToScene();
                                                                                                                                        mShowSandboxNotice = true;
                                                                                                                                    }
                                                                                                                                } } } ) };

        if ( !started ) {
            mContext.mWorkflowError = MKT_LOC( "editor_layer_another_workspace_operation_is_already_active" ).c_str();
        }
    }

    auto EditorWorkspace::SaveProject() -> void {
        MKT_BEGIN_PROFILER();

        if ( mContext.mProject.IsEmpty() || mContext.mEditorState->mRuntimeActive || mContext.mEditorState->mSandboxMode ) {
            return;
        }

        try {
            if ( !QueueSceneSave( false, true ) ) {
                return;
            }

            mContext.mWorkflowError.clear();
        } catch ( const std::exception &error ) {
            mContext.mWorkflowError = error.what();
        }
    }

    auto EditorWorkspace::CreateScene() -> void {
        MKT_BEGIN_PROFILER();

        if ( mContext.mEditorState->mSandboxMode ) {
            return;
        }

        if ( !ConfirmWorkspaceChange( WorkspaceAction::eCreateScene ) ) {
            return;
        }

        if ( !mContext.mEditorState->HasWorkspace() || mContext.mEditorState->mRuntimeActive ) {
            return;
        }

        try {
            ActivateScene( CreateStarterScene( *mContext.mProject ), filesystem::Path{} );

            // The starter sky uses raster volumetric clouds, even when the
            // previous scene was being inspected with the path tracer.
            auto settings{ mContext.mEditorRenderer->GetSettings() };
            settings.mRayTracing.mPathTracingEnabled = false;
            settings.mClouds.mEnabled = true;
            settings.mClouds.mFieldResolution = 256;
            settings.mClouds.mMaxSteps = 256;
            settings.mClouds.mSunSteps = 24;
            settings.mClouds.mStepLength = 12.0f;
            settings.mClouds.mAmbientIntensity = 0.18f;
            settings.mClouds.mEdgeDarkening = 0.45f;
            settings.mClouds.mInnerGlow = 0.5f;
            settings.mClouds.mDetailMipBias = 0.0f;
            settings.mClouds.mMaxDistance = glm::max( settings.mClouds.mMaxDistance, 60000.0f );
            mContext.mEditorRenderer->ApplySettings( settings );
            mContext.mProject->SetSceneRendererSettings( settings );

            if ( mContext.mEditorState->mSandboxMode ) {
                MatchEditorCameraToScene();
            }
            else {
                mContext.mEditorCamera->LookAt( { 8.0f, 6.5f, 10.0f }, { 0.0f, 1.0f, 0.0f } );
            }

            mContext.mWorkflowError.clear();
        } catch ( const std::exception &error ) {
            mContext.mWorkflowError = error.what();
        }
    }

    auto EditorWorkspace::OpenScene( filesystem::Path path ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mContext.mEditorState->mSandboxMode ) {
            return;
        }

        if ( !mContext.mEditorState->HasWorkspace() || mContext.mEditorState->mRuntimeActive ) {
            return;
        }

        if ( !ConfirmWorkspaceChange( WorkspaceAction::eOpenScene, path ) ) {
            return;
        }

        if ( path.IsEmpty() ) {
            path = filesystem::OpenFileDialog( { { MKT_LOC( "editor_layer_mikoto_scene" ).c_str(), "mktscn,mktscn.zst" } } );
        }

        if ( path.IsEmpty() ) {
            return;
        }

        // Both deferred steps must share the loaded scene, rather than capture
        // independent copies of an initially null pointer.
        auto loaded{ std::make_shared<scene::World *>( nullptr ) };
        mContext.mWorkflowError.clear();

        const bool started{ mContext.mWorkspaceOperation.Start( MKT_LOC( "editor_layer_opening_scene" ).c_str(), path.GetC_Str(), { { MKT_LOC( "editor_layer_loading_scene_objects_and_assets" ).c_str(), [loaded, path]() {
                                                                                                                                *loaded = scene::SceneManager::Get()->Load( path );

                                                                                                                                if ( !*loaded ) {
                                                                                                                                    MKT_THROW_RUNTIME_ERROR( MKT_LOC( "editor_layer_could_not_open_scene" ).c_str() );
                                                                                                                                }
                                                                                                                            } },
                                                                                                                             { MKT_LOC( "editor_layer_preparing_the_scene_and_editor_view" ).c_str(), [this, loaded, path]() {
                                                                                                                                  ActivateScene( *loaded, path.ToAbsolute() );
                                                                                                                              } } } ) };

        if ( !started ) {
            mContext.mWorkflowError = MKT_LOC( "editor_layer_another_workspace_operation_is_already_active" ).c_str();
        }
    }

    auto EditorWorkspace::QueueSceneSave( bool saveAs, bool projectSave, WorkspaceAction nextAction, filesystem::Path nextPath ) -> bool {
        MKT_BEGIN_PROFILER();

        if ( !mContext.mEditorState->HasWorkspace() || mContext.mEditorState->mSandboxMode || mContext.mEditorState->mRuntimeActive || mContext.mWorkspaceOperation.IsVisible() ) {
            return false;
        }

        const auto *scene{ mContext.mEditorState->mActiveScene };
        const bool compressed{ scene->IsCompressionEnabled() };
        filesystem::Path target{ mContext.mEditorState->mActiveScenePath };

        if ( target.IsEmpty() || saveAs ) {
            target = filesystem::SaveFileDialog( compressed ? "Scene.mktscn.zst" : "Scene.mktscn",
                { { MKT_LOC( "editor_layer_mikoto_scene" ).c_str(), compressed ? "mktscn.zst" : "mktscn" } } );

            if ( target.IsEmpty() ) {
                return false;
            }
        }

        target = scene->GetSavePath( target ).ToAbsolute();
        const auto compression{ compressed ? filesystem::FileCompression::eZstd : filesystem::FileCompression::eNone };
        auto contents{ std::make_shared<eastl::string>() };
        mContext.mWorkflowError.clear();

        return mContext.mWorkspaceOperation.Start(
            projectSave ? MKT_LOC( "editor_layer_saving_project" ).c_str() : MKT_LOC( "editor_layer_saving_scene" ).c_str(),
            target.GetC_Str(),
            {
                { MKT_LOC( "editor_layer_serializing_scene_objects_and_asset_references" ).c_str(), [this, target, contents]() {
                    *contents = mContext.mEditorState->mActiveScene->SerializeText( target );
                } },
                { MKT_LOC( "editor_layer_writing_the_scene_file" ).c_str(), [target, contents, compression]() {
                    filesystem::FileHandle file{ filesystem::FileService::Get()->CreateNewFile( target ) };

                    if ( file.IsEmpty() ) {
                        MKT_THROW_RUNTIME_ERROR( "Cannot open scene file for writing." );
                    }

                    // Encoding stays on the existing background disk-write step.
                    file->Write( *contents, compression );
                }, true },
                { mContext.mProject ? MKT_LOC( "editor_layer_saving_project_and_renderer_settings" ).c_str() : MKT_LOC( "editor_layer_finishing_scene_save" ).c_str(), [this, target]() {
                    mContext.mEditorState->mActiveScenePath = target;
                    mContext.mEditorState->mSavedSceneCompression = mContext.mEditorState->mActiveScene->IsCompressionEnabled();
                    mContext.mEditorState->mUndo.MarkSaved( { .mKind = UndoDocumentKind::eScene } );

                    if ( mContext.mProject ) {
                        mContext.mProject->SetScenePath( target );
                        PersistEditorCamera();
                    }
                } },
            },
            [this, nextAction, nextPath]() {
                mDeferredWorkspaceAction = nextAction;
                mDeferredWorkspacePath = nextPath;
            } );
    }

    auto EditorWorkspace::SaveScene() -> void {
        MKT_BEGIN_PROFILER();

        try {
            if ( QueueSceneSave( false ) ) {
                mContext.mWorkflowError.clear();
            }
        } catch ( const std::exception &error ) {
            mContext.mWorkflowError = error.what();
        }
    }

    auto EditorWorkspace::SaveSceneAs() -> void {
        MKT_BEGIN_PROFILER();

        try {
            if ( QueueSceneSave( true ) ) {
                mContext.mWorkflowError.clear();
            }
        } catch ( const std::exception &error ) {
            mContext.mWorkflowError = error.what();
        }
    }

    auto EditorWorkspace::ConfirmWorkspaceChange( WorkspaceAction action, const filesystem::Path &path ) -> bool {
        MKT_BEGIN_PROFILER();

        if ( mContext.mEditorState->mRuntimeActive || mContext.mWorkspaceOperation.IsVisible() ||
             mContext.mPendingWorkspaceAction != WorkspaceAction::eNone || mDeferredWorkspaceAction != WorkspaceAction::eNone ) {
            return false;
        }

        if ( mWorkspaceChangeApproved || !mContext.mEditorState->HasWorkspace() || mContext.mEditorState->mSandboxMode ) {
            mWorkspaceChangeApproved = false;
            return true;
        }
        // Conservative confirmation also covers changes made by component tabs
        // which do not yet publish a common scene-dirty notification.
        mContext.mPendingWorkspaceAction = action;
        // Keep the destination through Save/Discard. Empty means the request
        // came from a menu or shortcut and still needs a file picker.
        mPendingWorkspacePath = path.IsEmpty() ? filesystem::Path{} : path.ToAbsolute();
        return false;
    }

    auto EditorWorkspace::DrawProjectLauncher() -> void {
        MKT_BEGIN_PROFILER();
        const PopupStyle popupStyle{};
        DrawWorkspaceConfirmation();

        if ( mContext.mEditorState->mRuntimeActive ) {
            mContext.mWorldSelector.Close();
        }
        else if ( !mContext.mEditorState->HasWorkspace() && !mContext.mWorldSelector.IsOpen() && !mContext.mNewProjectDialog.IsOpen() ) {
            DrawWelcomeWindow();
        }

        auto project{ mContext.mWorldSelector.Draw( mContext.mDevice, mContext.mWorkspacePosition, mContext.mWorkspaceSize, mContext.mEditorState->HasWorkspace() ) };
        if ( !project.IsEmpty() ) {
            OpenProject( eastl::move( project ) );
        }

        const auto creation{ mContext.mNewProjectDialog.Draw( mContext.mDevice, mContext.mNewProjectDialog.IsOpen() ? mContext.mEditorState->GetPrefab( PrefabModelType::eCube ) : asset::ModelHandle{} ) };
        if ( creation == ProjectCreationAction::eCreate ) {
            CreateProjectFromSettings();
        }

        DrawSandboxNotice();
        DrawWorkflowError();
    }

    auto EditorWorkspace::DrawWorkspaceConfirmation() -> void {
        MKT_BEGIN_PROFILER();
        WorkspaceAction approvedAction{ eastl::exchange( mDeferredWorkspaceAction, WorkspaceAction::eNone ) };
        filesystem::Path approvedPath{ eastl::exchange( mDeferredWorkspacePath, filesystem::Path{} ) };
        const bool closing{ mContext.mPendingWorkspaceAction == WorkspaceAction::eCloseEditor };
        const auto confirmationTitle{ closing ? imgui::widget::LocalizedLabel( "editor_layer_save_project_changes", "Save project changes?" ) : imgui::widget::LocalizedLabel( "editor_layer_save_current_scene", "Save current scene?" ) };

        if ( mContext.mPendingWorkspaceAction != WorkspaceAction::eNone ) {
            ImGui::OpenPopup( confirmationTitle.c_str() );
        }

        const auto *confirmationViewport{ ImGui::GetMainViewport() };
        const ImVec2 confirmationSize{
            eastl::min( 480.0f, eastl::max( 1.0f, confirmationViewport->WorkSize.x - 32.0f ) ),
            eastl::min( 180.0f, eastl::max( 1.0f, confirmationViewport->WorkSize.y - 32.0f ) )
        };
        ImGui::SetNextWindowViewport( confirmationViewport->ID );
        ImGui::SetNextWindowPos( confirmationViewport->GetWorkCenter(), ImGuiCond_Always, { 0.5f, 0.5f } );
        ImGui::SetNextWindowSize( confirmationSize, ImGuiCond_Always );
        constexpr ImGuiWindowFlags confirmationFlags{
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking
        };

        if ( ImGui::BeginPopupModal( confirmationTitle.c_str(), nullptr, confirmationFlags ) ) {
            ImGui::TextWrapped( "%s", MKT_LOC( closing ? "editor_layer_save_project_settings_before_closing" : "editor_layer_save_your_current_scene_before_changing_the_workspace" ).c_str() );
            const ImVec2 buttonSize{
                eastl::max( 1.0f, ( ImGui::GetContentRegionAvail().x - 2.0f * ImGui::GetStyle().ItemSpacing.x ) / 3.0f ),
                ImGui::GetFrameHeight() + 8.0f
            };
            ImGui::SetCursorPosY( ImGui::GetCursorPosY() + eastl::max( 0.0f, ImGui::GetContentRegionAvail().y - buttonSize.y ) );

            if ( imgui::widget::AccentButton( MKT_LOC( "editor_layer_save" ).c_str(), buttonSize ) ) {
                try {
                    if ( closing ) {
                        // Settings-only saves need no scene destination or scene serialization.
                        PersistEditorCamera();
                        approvedAction = WorkspaceAction::eCloseEditor;
                    }
                    else if ( QueueSceneSave( false, false, mContext.mPendingWorkspaceAction, mPendingWorkspacePath ) ) {
                        mContext.mPendingWorkspaceAction = WorkspaceAction::eNone;
                        mPendingWorkspacePath = filesystem::Path{};
                        ImGui::CloseCurrentPopup();
                    }
                } catch ( const std::exception &error ) {
                    mContext.mWorkflowError = error.what();
                }
            }

            ImGui::SameLine();

            if ( imgui::widget::AccentButton( MKT_LOC( "editor_layer_discard" ).c_str(), buttonSize ) ) {
                approvedAction = mContext.mPendingWorkspaceAction;
                approvedPath = mPendingWorkspacePath;
            }

            ImGui::SameLine();

            if ( imgui::widget::AccentButton( MKT_LOC( "editor_layer_cancel" ).c_str(), buttonSize ) ) {
                mContext.mPendingWorkspaceAction = WorkspaceAction::eNone;
                mPendingWorkspacePath = filesystem::Path{};
                ImGui::CloseCurrentPopup();
            }

            if ( approvedAction != WorkspaceAction::eNone ) {
                mContext.mPendingWorkspaceAction = WorkspaceAction::eNone;
                mPendingWorkspacePath = filesystem::Path{};
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }

        if ( approvedAction != WorkspaceAction::eNone ) {
            ExecuteWorkspaceAction( approvedAction, approvedPath );
        }
    }

    auto EditorWorkspace::ExecuteWorkspaceAction( WorkspaceAction action, const filesystem::Path &path ) -> void {
        MKT_BEGIN_PROFILER();
        mWorkspaceChangeApproved = true;

        switch ( action ) {
            case WorkspaceAction::eCreateProject:
                CreateProject();
                break;
            case WorkspaceAction::eOpenProject:
                OpenProject( path );
                break;
            case WorkspaceAction::eCreateScene:
                CreateScene();
                break;
            case WorkspaceAction::eOpenScene:
                OpenScene( path );
                break;
            case WorkspaceAction::eCloseEditor:
                mWorkspaceChangeApproved = false;
                mContext.mCloseApproved = true;
                platform::EventSystem::Get()->Queue<platform::WindowCloseEvent>();
                break;
            case WorkspaceAction::eNone:
                mWorkspaceChangeApproved = false;
                break;
        }
    }

    auto EditorWorkspace::DrawWelcomeWindow() -> void {
        MKT_BEGIN_PROFILER();
        const auto *viewport{ ImGui::GetMainViewport() };
        constexpr core::f32 preferredWidth{ 440.0f };
        constexpr core::f32 viewportMargin{ 32.0f };
        const core::f32 width{ eastl::min( preferredWidth, eastl::max( 1.0f, mContext.mWorkspaceSize.x - viewportMargin ) ) };
        const core::f32 maxHeight{ eastl::max( 1.0f, mContext.mWorkspaceSize.y - viewportMargin ) };
        const ImVec2 center{ mContext.mWorkspacePosition.x + mContext.mWorkspaceSize.x * 0.5f, mContext.mWorkspacePosition.y + mContext.mWorkspaceSize.y * 0.5f };

        // Recenter as the workspace or the height of the wrapped text changes.
        ImGui::SetNextWindowViewport( viewport->ID );
        ImGui::SetNextWindowPos( center, ImGuiCond_Always, { 0.5f, 0.5f } );
        ImGui::SetNextWindowSizeConstraints( { width, 0.0f }, { width, maxHeight } );
        constexpr ImGuiWindowFlags windowFlags{
            ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize |
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings
        };

        if ( imgui::BeginWindow( imgui::widget::LocalizedLabel( "editor_layer_welcome_to_mikoto", "Welcome to Mikoto" ).c_str(), nullptr, windowFlags ) ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "editor_layer_open_a_project_create_one_or_enter_sandbox_to_test" ).c_str() );

            constexpr core::f32 buttonHeight{ 36.0f };
            const core::f32 availableWidth{ ImGui::GetContentRegionAvail().x };
            const core::f32 buttonWidth{ eastl::max( 1.0f, ( availableWidth - ImGui::GetStyle().ItemSpacing.x ) * 0.5f ) };
            const ImVec2 fullButtonSize{ eastl::max( 1.0f, availableWidth ), buttonHeight };

            if ( imgui::widget::AccentButton( MKT_LOC( "editor_layer_new_project" ).c_str(), { buttonWidth, buttonHeight } ) ) {
                CreateProject();
            }

            imgui::SetCursorHandOnLastItemHovered();

            ImGui::SameLine();

            if ( imgui::widget::AccentButton( MKT_LOC( "editor_layer_open_project" ).c_str(), { buttonWidth, buttonHeight } ) ) {
                OpenProject();
            }

            imgui::SetCursorHandOnLastItemHovered();

            if ( !mContext.mEditorState->HasWorkspace() &&
                 imgui::widget::AccentButton( MKT_LOC( "editor_layer_sandbox" ).c_str(), fullButtonSize ) ) {
                EnterSandbox();
            }

            imgui::SetCursorHandOnLastItemHovered();
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "editor_layer_sandbox_description" ).c_str() );

            if ( imgui::widget::AccentButton( MKT_LOC( "world_selector_button" ).c_str(), fullButtonSize ) ) {
                mContext.mWorldSelector.Open();
            }

            imgui::SetCursorHandOnLastItemHovered();
        }

        ImGui::End();
    }

    auto EditorWorkspace::DrawSandboxNotice() -> void {
        MKT_BEGIN_PROFILER();
        const auto sandboxTitle{ MKT_LOC( "editor_layer_sandbox" ) };

        if ( eastl::exchange( mShowSandboxNotice, false ) ) {
            ImGui::OpenPopup( sandboxTitle.c_str() );
        }

        const auto *sandboxViewport{ ImGui::GetMainViewport() };
        const float sandboxWidth{ eastl::min( 480.0f, eastl::max( 1.0f, sandboxViewport->WorkSize.x - 32.0f ) ) };
        ImGui::SetNextWindowViewport( sandboxViewport->ID );
        ImGui::SetNextWindowPos( sandboxViewport->GetWorkCenter(), ImGuiCond_Always, { 0.5f, 0.5f } );
        ImGui::SetNextWindowSizeConstraints( { sandboxWidth, 0.0f },
            { sandboxWidth, eastl::max( 1.0f, sandboxViewport->WorkSize.y - 32.0f ) } );

        if ( ImGui::BeginPopupModal( sandboxTitle.c_str(), nullptr,
                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking ) ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "editor_layer_sandbox_notice" ).c_str() );
            ImGui::Spacing();

            if ( imgui::widget::AccentButton( "OK", { ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight() + 8.0f } ) ) {
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }
    }

    auto EditorWorkspace::DrawWorkflowError() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mContext.mWorkflowError.empty() ) {
            ImGui::OpenPopup( imgui::widget::LocalizedLabel( "editor_layer_project_operation_failed", "Project operation failed" ).c_str() );
        }

        const auto *errorViewport{ ImGui::GetMainViewport() };
        const float errorWidth{ eastl::min( 560.0f, eastl::max( 1.0f, errorViewport->WorkSize.x - 32.0f ) ) };
        ImGui::SetNextWindowViewport( errorViewport->ID );
        ImGui::SetNextWindowPos( errorViewport->GetWorkCenter(), ImGuiCond_Always, { 0.5f, 0.5f } );
        // Wrapped text needs a defined width; auto-sizing both axes can collapse it to the OK button's width.
        ImGui::SetNextWindowSizeConstraints( { errorWidth, 0.0f },
            { errorWidth, eastl::max( 1.0f, errorViewport->WorkSize.y - 32.0f ) } );
        constexpr ImGuiWindowFlags errorFlags{
            ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking
        };

        if ( ImGui::BeginPopupModal( imgui::widget::LocalizedLabel( "editor_layer_project_operation_failed", "Project operation failed" ).c_str(), nullptr, errorFlags ) ) {
            ImGui::TextWrapped( "%s", mContext.mWorkflowError.c_str() );

            if ( imgui::widget::AccentButton( "OK" ) ) {
                mContext.mWorkflowError.clear();
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }
    }

    auto EditorWorkspace::DrawWorkspaceProgress() -> void {
        if ( !mContext.mWorkspaceOperation.IsVisible() ) {
            return;
        }

        const auto popupTitle{ imgui::widget::LocalizedLabel( "editor_layer_workspace_progress", "Workspace progress##Operation" ) };
        const char *popup{ popupTitle.c_str() };
        const auto *viewport{ ImGui::GetMainViewport() };

        ImGui::OpenPopup( popup );
        ImGui::SetNextWindowViewport( viewport->ID );
        ImGui::SetNextWindowPos( viewport->GetWorkCenter(), ImGuiCond_Always, { 0.5f, 0.5f } );
        ImGui::SetNextWindowSize( { glm::max( 1.0f, glm::min( 460.0f, viewport->WorkSize.x - 32.0f ) ), 0.0f } );
        const PopupStyle popupStyle{};
        const ImGuiWindowFlags flags{ ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                      ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
                                      ImGuiWindowFlags_AlwaysAutoResize };

        if ( ImGui::BeginPopupModal( popup, nullptr, flags ) ) {
            const bool busy{ mContext.mWorkspaceOperation.IsBusy() };
            const bool failed{ mContext.mWorkspaceOperation.HasFailed() };
            ImGui::TextUnformatted( mContext.mWorkspaceOperation.GetTitle().c_str() );
            ImGui::Spacing();
            ImGui::TextWrapped( "%s", mContext.mWorkspaceOperation.GetPath().c_str() );
            ImGui::Spacing();
            ImGui::TextUnformatted( busy ? mContext.mWorkspaceOperation.GetStage().c_str() : failed ? MKT_LOC( "editor_layer_operation_failed" ).c_str()
                                                                                           : MKT_LOC( "editor_layer_completed" ).c_str() );

            const auto position{ ImGui::GetCursorScreenPos() };
            const float width{ ImGui::GetContentRegionAvail().x };
            auto *draw{ ImGui::GetWindowDrawList() };
            draw->AddRectFilled( position, { position.x + width, position.y + 7.0f }, ImGui::GetColorU32( ImGuiCol_FrameBg ), 3.5f );

            if ( busy ) {
                // Stages have different costs; do not imply a measured percentage.
                const double time{ ImGui::GetTime() };
                const float phase{ static_cast<float>( time - glm::floor( time ) ) };
                const float offset{ phase * width * 0.72f };
                draw->AddRectFilled( { position.x + offset, position.y },
                    { position.x + offset + width * 0.28f, position.y + 7.0f },
                    ImGui::GetColorU32( ImGuiCol_PlotHistogram ), 3.5f );
            }
            else {
                draw->AddRectFilled( position, { position.x + width, position.y + 7.0f },
                    failed ? IM_COL32( 204, 62, 62, 255 ) : IM_COL32( 45, 151, 100, 255 ), 3.5f );
            }

            ImGui::Dummy( { width, 13.0f } );

            if ( failed ) {
                ImGui::TextWrapped( "%s", mContext.mWorkspaceOperation.GetError().c_str() );
            }

            const bool acknowledgeError{ failed && imgui::widget::AccentButton( "OK" ) };

            if ( acknowledgeError || mContext.mWorkspaceOperation.CanAutoDismiss() ) {
                ImGui::CloseCurrentPopup();
                mContext.mWorkspaceOperation.Dismiss();
            }

            // ImGui measures a new auto-sized popup during its first frame.
            // Wait for the following visible frame before running a blocking stage.
            if ( !ImGui::IsWindowAppearing() ) {
                mContext.mWorkspaceOperation.MarkPresented();
            }

            ImGui::EndPopup();
        }
    }

    auto EditorWorkspace::GetWorkspaceCacheDirectory() const -> filesystem::Path {
        MKT_BEGIN_PROFILER();

        if ( mContext.mProject ) {
            return mContext.mProject->GetCacheDirectory();
        }

        // Standalone Play snapshots and thumbnails do not require a project
        // manifest and must not change the destination of a saved scene.
        return filesystem::Path{ "Assets/.cache/Sandbox" }.ToAbsolute();
    }

    auto EditorWorkspace::EnterSandbox() -> void {
        MKT_BEGIN_PROFILER();

        if ( mContext.mEditorState->HasWorkspace() || mContext.mEditorState->mRuntimeActive ) {
            return;
        }

        OpenProject( filesystem::Path{ "Resources/Demo Projects/Mikoto_Sandbox/Sandbox.mktproj" }, true );
    }

    auto EditorWorkspace::MatchEditorCameraToScene() -> void {
        MKT_BEGIN_PROFILER();
        // Match the demo's camera and clipping range in both Edit and Play.
        for ( auto [entity, camera, transform]: mContext.mEditorState->mActiveScene->GetRegistry().view<scene::CameraComponent, scene::TransformComponent>().each() ) {
            if ( !camera.IsMainCamera() ) {
                continue;
            }

            const auto world{ transform.GetWorldTransform() };
            const core::float3 position{ world[3] };
            mContext.mEditorCamera->SetProjectionType( scene::ProjectionType::ePerspective );
            mContext.mEditorCamera->SetClipPlanes( camera.GetCamera().GetNearPlane(), camera.GetCamera().GetFarPlane() );
            mContext.mEditorCamera->SetFieldOfView( camera.GetCamera().GetFOV() );
            mContext.mEditorCamera->LookAt( position, position - core::float3{ world[2] } );
            break;
        }
    }

    auto EditorWorkspace::CreateStarterScene( const project::Project &project ) -> scene::World * {
        MKT_BEGIN_PROFILER();
        // Project-owned scripts remain editable. Distinct names preserve older
        // user-authored WASD box controllers when a new scene is created.
        const auto installController{ [&]( core::cstr language, core::cstr name ) {
            const filesystem::Path target{ project.GetAssetsDirectory().GetPathTyped<std::filesystem::path>() / "Scripts" / language / name };
            if ( !target.Exists() ) {
                const auto source{ filesystem::FileHandle::New( filesystem::Path{
                    std::filesystem::path{ "Resources/Script-Examples" } / name } ) };
                auto file{ filesystem::FileService::Get()->CreateNewFile( target ) };
                if ( file.IsEmpty() ) {
                    MKT_THROW_RUNTIME_ERROR( "Cannot create the starter controller script." );
                }
                file->Write( source->GetContentsString() );
            }
            return target;
        } };
        const auto cubeController{ installController( "Lua", "StarterCubesController.lua" ) };
        ( void )installController( "CSharp", "ThirdPersonPlayer.cs" );

        const filesystem::Path cloudPath{ project.GetAssetsDirectory().GetPathTyped<std::filesystem::path>() / "Materials/Procedural_Cumulus_Sky.mktmtl" };
        auto *world{ scene::SceneManager::Get()->CreateScene( "Starter Scene" ) };
        try {
            PopulateStarterWorld( *world, StarterWorldResources{
                .mCube = mContext.mEditorState->GetPrefab( PrefabModelType::eCube ),
                .mCubeController = cubeController,
                .mCharacterProject = project.GetScriptProjectPath(),
                .mCloudMaterial = GetStarterCloudMaterial( cloudPath ),
            } );
            return world;
        } catch ( ... ) {
            scene::SceneManager::Get()->Unload( world );
            throw;
        }
    }
}// namespace mikoto::editor
