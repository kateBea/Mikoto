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
#include <fstream>
#include <limits>
#include <memory>
#include <ranges>
#include <string_view>
#include <system_error>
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

#include <Application/EditorFolders.hh>
#include <Application/ProjectCreationDialog.hh>
#include <Application/SceneUndo.hh>
#include <Application/SceneViewer.hh>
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

#include <Filesystem/CacheCleaner.hh>
#include <Filesystem/CacheDirectories.hh>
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

#include <Math/Bounds.hh>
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
#include <Scene/TagsAndLayers.hh>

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

    // ---------------------------------------------------------------- Scene viewer

    // The viewer's sun and sky: the starter world's daylight.
    static constexpr core::float3 kViewerSunDirection{ -0.65f, -0.44f, -0.62f };
    static constexpr core::float3 kViewerSunColor{ 1.0f, 0.95f, 0.85f };
    static constexpr core::f32 kViewerSunIntensity{ 30000.0f };// lx ( LightUnits.hh )
    static constexpr core::f32 kViewerSunElevation{ 26.0f };
    static constexpr core::f32 kViewerSunAzimuth{ 135.0f };
    static constexpr core::f32 kViewerAerialDistance{ 80.0f };
    static constexpr core::f32 kViewerAtmosphereSkyLight{ 0.5f };
    static constexpr core::f32 kViewerImageSkyLight{ 1.0f };

    // Framing: the bounding sphere fills the vertical field of view with a margin, seen from the
    // front-right and above. The far plane leaves room for the scene around the model.
    static constexpr core::float3 kViewerFrameDirection{ 1.0f, 0.6f, 1.4f };
    static constexpr core::f32 kViewerFrameMargin{ 1.15f };
    static constexpr core::f32 kViewerMinimumRadius{ 0.01f };
    static constexpr core::f32 kViewerNearFraction{ 0.001f };
    static constexpr core::f32 kViewerFarRadii{ 8.0f };
    static constexpr core::f32 kViewerMinimumFar{ 1000.0f };

    // Seconds the viewer waits for a model's meshes before it frames what has arrived.
    static constexpr core::f64 kViewerWaitSeconds{ 60.0 };

    static constexpr const char *kSceneViewerFilter{ "glb,gltf,fbx,obj,mktscn,zst" };
    static constexpr const char *kProjectExtension{ ".mktproj" };
    static constexpr core::u64 kBytesPerGigabyte{ 1024ull * 1024 * 1024 };

    // The project a Mikoto scene belongs to: the first project file in its folder or above.
    static auto FindOwningProject( const filesystem::Path &scene ) -> filesystem::Path {
        std::error_code error{};

        for ( auto folder{ scene.ToAbsolute().GetPathTyped<std::filesystem::path>().parent_path() }; !folder.empty(); folder = folder.parent_path() ) {
            for ( const auto &entry: std::filesystem::directory_iterator{ folder, error } ) {
                if ( entry.path().extension() == kProjectExtension && entry.is_regular_file( error ) ) {
                    return filesystem::Path{ entry.path() };
                }
            }

            if ( folder == folder.root_path() ) {
                break;
            }
        }

        return {};
    }

    // The viewer's project in @p folder. A model gets a new one; a Mikoto scene keeps its own
    // project's settings ( input actions, game classes, renderer ) and reads that project's
    // assets in place. Both cache in the temporary folder.
    static auto CreateViewerProject( project::ProjectSerializer &serializer, const filesystem::Path &file, const std::filesystem::path &folder,
        const SceneViewerSettings &settings ) -> project::ProjectHandle {
        const auto source{ file.ToAbsolute().GetPathTyped<std::filesystem::path>() };
        const bool sceneFile{ IsMikotoSceneFile( file ) };
        project::ProjectHandle project{};
        std::filesystem::path assets{ folder / "Assets" };

        if ( sceneFile ) {
            if ( const auto owner{ FindOwningProject( file ) }; !owner.IsEmpty() ) {
                project = serializer.Deserialize( owner ).As<project::Project>();
            }

            assets = project ? project->GetAssetsDirectory().GetPathTyped<std::filesystem::path>() : source.parent_path();
        }

        if ( !project ) {
            project = project::ProjectHandle::New( eastl::string{ source.stem().string().c_str() } );
        }

        project->SetCompressTextures( settings.mCompressTextures );

        auto location{ folder / source.stem() };
        location += kProjectExtension;

        std::filesystem::create_directories( folder );
        std::filesystem::create_directories( assets );
        std::filesystem::create_directories( folder / "Cache" );

        project->SetLocation( filesystem::Path{ location } );
        project->SetDirectories( filesystem::Path{ assets }, filesystem::Path{ folder / "Cache" } );
        project->SetScenePath( {} );

        auto rendering{ project->GetSceneRendererSettings() };
        settings.ApplyTo( rendering );
        project->SetSceneRendererSettings( rendering );
        project->Serialize( project->GetLocation() );
        return project;
    }

    // Hides what gives an opened scene its own sky, so the chosen environment shows.
    static auto HideSceneEnvironment( scene::World &world ) -> void {
        for ( auto [entity, skybox, tag]: world.GetRegistry().view<scene::SkyboxMaterialComponent, scene::TagComponent>().each() ) {
            tag.SetActive( false );
        }

        for ( auto [entity, sky, tag]: world.GetRegistry().view<scene::SkyLightComponent, scene::TagComponent>().each() ) {
            tag.SetActive( false );
        }
    }

    static auto AddViewerEnvironment( scene::World &world, const SceneViewerSettings &settings ) -> void {
        const auto addSkyLight = [&world]( scene::SkyLightSource source, core::f32 intensity ) {
            auto &sky{ world.CreateActor( "Viewer sky light" )->AddComponent<scene::SkyLightComponent>() };
            sky.SetSource( source );
            sky.SetIntensity( intensity );
            sky.SetOcclusionEnabled( true );
        };

        switch ( settings.mEnvironment ) {
            case ViewerEnvironment::eAtmosphere: {
                auto atmosphere{ world.GetAtmosphereSettings() };
                atmosphere.mSunElevation = kViewerSunElevation;
                atmosphere.mSunAzimuth = kViewerSunAzimuth;
                atmosphere.mAerialDistance = kViewerAerialDistance;
                atmosphere.mUseDirectionalLight = settings.mLighting != ViewerLighting::eFile;
                world.SetAtmosphereSettings( atmosphere );
                world.SetEnvironmentLightingSource( scene::EnvironmentLightingSource::eAtmosphere );
                addSkyLight( scene::SkyLightSource::eAtmosphere, kViewerAtmosphereSkyLight );
                break;
            }
            case ViewerEnvironment::eImage: {
                const auto texture{ asset::AssetRegistryService::Get()->LoadNow<asset::Texture>( settings.mEnvironmentImage ) };

                if ( texture.GetState() != asset::AssetState::eReady ) {
                    MKT_THROW_RUNTIME_ERROR( MKT_LOC( "scene_viewer_image_failed" ).c_str() );
                }

                auto material{ core::Ref<material::SkyboxMaterial>::New( "Viewer environment" ) };
                material->SetEquirectangular( texture );
                world.CreateActor( "Viewer environment" )->AddComponent<scene::SkyboxMaterialComponent>().SetMaterial( material );
                world.SetEnvironmentLightingSource( scene::EnvironmentLightingSource::eEnvironmentMap );
                addSkyLight( scene::SkyLightSource::eEnvironmentMap, kViewerImageSkyLight );
                break;
            }
            case ViewerEnvironment::eScene:
            case ViewerEnvironment::eColor:
                break;
        }
    }

    static auto AddViewerSun( scene::World &world ) -> core::u64 {
        auto *sun{ world.CreateActor( "Viewer sun" ) };
        auto &light{ sun->AddComponent<scene::LightComponent>( renderer::LightType::eDirectional ).Get<renderer::DirectionalLight>() };
        light.SetDirection( kViewerSunDirection );
        light.SetColor( kViewerSunColor );
        light.SetIntensity( kViewerSunIntensity );
        light.SetIsShadowCaster( true );
        return sun->GetComponent<scene::TagComponent>().GetGuid();
    }

    // The opened file's lights go dark, all but the viewer's sun.
    static auto HideFileLights( scene::World &world, core::u64 sun ) -> void {
        for ( auto [entity, light, tag]: world.GetRegistry().view<scene::LightComponent, scene::TagComponent>().each() ) {
            if ( tag.GetGuid() != sun ) {
                tag.SetActive( false );
            }
        }
    }

    static auto ApplyViewerBackground( scene::CameraComponent &camera, const SceneViewerSettings &settings ) -> void {
        if ( settings.mEnvironment == ViewerEnvironment::eScene ) {
            return;
        }

        const auto &color{ settings.mBackgroundColor };
        camera.SetClearFlags( settings.mEnvironment == ViewerEnvironment::eColor ? scene::CameraClearFlags::eClearColor : scene::CameraClearFlags::eSkybox );
        camera.SetClearColor( renderer::rhi::Color{ color.x, color.y, color.z, 1.0f } );
    }

    // The viewer's own main camera, for Play and for the scene's look, when the file has none.
    static auto AddViewerCamera( scene::World &world, const SceneViewerSettings &settings ) -> core::u64 {
        auto *actor{ world.CreateActor( "Viewer camera" ) };
        auto &camera{ actor->AddComponent<scene::CameraComponent>() };
        camera.SetMainCamera( true );
        ApplyViewerBackground( camera, settings );
        return actor->GetComponent<scene::TagComponent>().GetGuid();
    }

    // The file's camera: its main camera, else its first; never the viewer's own.
    static auto FindFileCamera( scene::World &world, core::u64 exclude ) -> scene::Actor * {
        scene::Actor *found{};

        for ( auto [entity, camera, tag]: world.GetRegistry().view<scene::CameraComponent, scene::TagComponent>().each() ) {
            if ( tag.GetGuid() == exclude || !tag.IsActive() ) {
                continue;
            }

            if ( !found || camera.IsMainCamera() ) {
                found = world.FindByID( tag.GetGuid() );
            }

            if ( camera.IsMainCamera() ) {
                break;
            }
        }

        return found;
    }

    // The editor camera takes a scene camera's pose, lens and clipping range.
    static auto MatchEditorCamera( scene::SceneCamera &editor, const scene::Actor &actor ) -> void {
        const auto &camera{ actor.GetComponent<scene::CameraComponent>() };
        const auto world{ actor.GetComponent<scene::TransformComponent>().GetWorldTransform() };
        const core::float3 position{ world[3] };
        editor.SetProjectionType( scene::ProjectionType::ePerspective );
        editor.SetClipPlanes( camera.GetCamera().GetNearPlane(), camera.GetCamera().GetFarPlane() );
        editor.SetFieldOfView( camera.GetCamera().GetFOV() );
        editor.LookAt( position, position - core::float3{ world[2] } );
    }
    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::platform;
    using namespace mikoto::renderer;
    using namespace mikoto::renderer::rhi;

    EditorWorkspace::~EditorWorkspace() {
        if ( !mViewerFolder.empty() ) {
            std::error_code error{};
            std::filesystem::remove_all( mViewerFolder, error );
        }
    }

    auto EditorWorkspace::IsWorkspaceBusy() const -> bool {
        MKT_BEGIN_PROFILER();
        return mContext.mNewProjectDialog.IsOpen() || mSceneViewerDialog.IsOpen() || mContext.mWorkspaceOperation.IsVisible() ||
               mContext.mPendingWorkspaceAction != WorkspaceAction::eNone || mDeferredWorkspaceAction != WorkspaceAction::eNone;
    }

    auto EditorWorkspace::InitEmptyScene() -> void {
        MKT_BEGIN_PROFILER();

        // Viewer projects a crash left behind.
        RemoveSceneViewerFolders();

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

    // Assets loaded from now on are cached as this project's.
    static auto UseProjectCache( const project::Project &project ) -> void {
        filesystem::CacheDirectories::SetProject( project.GetLocation().GetDirectory(), project.GetCacheDirectory() );
    }

    // Back to the open project after another one failed to load.
    static auto RestoreProjectCache( const project::ProjectHandle &project ) -> void {
        if ( project ) {
            UseProjectCache( *project );
        }
        else {
            filesystem::CacheDirectories::ClearProject();
        }
    }

    // What a project keeps on this computer only.
    static auto WriteGitIgnore( const std::filesystem::path &folder ) -> void {
        constexpr std::string_view kContents{ "# Rebuilt by Mikoto\n.cache/\n\n# This computer's\n.mikoto/Trash/\n.mikoto/Play/\n" };
        const auto path{ folder / ".gitignore" };

        if ( !std::filesystem::exists( path ) ) {
            std::ofstream{ path, std::ios::binary } << kContents;
        }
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

        // A scene viewer project is thrown away once another workspace replaces it.
        const auto previousViewer{ eastl::exchange( mViewerFolder, std::filesystem::path{} ) };
        mViewerPending = false;
        mViewerModelRoot = 0;
        mViewerCamera = 0;

        // First: scenes and scripts name their scripts and assets relative to the project.
        scripting::ScriptingService::Get()->SetProject( project->GetLocation().GetDirectory(), project->GetAssetsDirectory(), project->GetCacheDirectory(), true );
        UseProjectCache( *project );

        project->RestoreMainCamera( *mContext.mEditorCamera );
        mContext.mPanelRegistry.Get<ContentBrowserPanel>()->SetProjectDirectory( project->GetAssetsDirectory() );

        ActivateScene( scene, project->GetScenePath() );
        mContext.mWorldSelector.Close();
        mStartScreen.Close();
        mPreviewCaptureTime = kNoPreviewCapture;

        mContext.mProject = eastl::move( project );
        mContext.mEditorState->mHasProject = true;
        mContext.mEditorState->mSandboxMode = false;
        mContext.mEditorState->mViewerMode = false;

        const auto folder{ mContext.mProject->GetLocation().GetPathTyped<std::filesystem::path>().parent_path().lexically_normal() };

        if ( !previousViewer.empty() && previousViewer.lexically_normal() != folder ) {
            std::error_code error{};
            std::filesystem::remove_all( previousViewer, error );
        }
        mContext.mProject->SetMainCamera( mContext.mEditorCamera.get() );
        mContext.mEditorState->mEditorRenderer->ApplySettings( mContext.mProject->GetSceneRendererSettings() );
        mContext.mEditorState->mResolution = mContext.mProject->GetSceneRendererSettings().mResolution;
        physics::PhysicSystem::Get()->SetFixedStepRate( mContext.mProject->GetPhysicsStepRate() );

        if ( auto *input{ platform::InputSystem::GetPtr() } ) {
            input->SetActionMap( mContext.mProject->GetInputActions() );
        }

        scripting::ExecutionOrderTable::Set( mContext.mProject->GetExecutionOrder() );
        scene::ProjectTagsAndLayers::Set( mContext.mProject->GetTagsAndLayers() );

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

        // In the background: it lists every file of the project.
        threading::TaskService::Get()->ExecuteWorkerTask(
            [roots = filesystem::CacheDirectories::GetRoots(), limit = core::u64{ mContext.mEditorState->mCacheLimitGigabytes } * kBytesPerGigabyte] {
                filesystem::CacheCleaner::Run( roots, limit );
            } );
    }

    auto EditorWorkspace::PersistEditorCamera() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mContext.mProject || !mContext.mEditorCamera || mContext.mEditorState->mSandboxMode ) {
            return;
        }

        // Called only by explicit saves. Preserve the manifest's last saved
        // scene path when saving settings on exit. Capture the editor camera,
        // never Play's camera.
        mContext.mProject->SetMainCamera( mContext.mEditorCamera.get() );
        mContext.mProject->SetSceneRendererSettings( mContext.mEditorState->mEditorRenderer->GetSettings() );
        mContext.mProject->Serialize( mContext.mProject->GetLocation() );
        mContext.mEditorState->mUndo.MarkSaved( { .mKind = UndoDocumentKind::eProjectSettings } );
    }

    auto EditorWorkspace::ApplySceneLook( scene::World &scene ) -> void {
        MKT_BEGIN_PROFILER();
        const scene::CameraComponent *primary{};

        if ( const auto *actor{ scene.GetMainCamera() } ) {
            primary = &actor->GetComponent<scene::CameraComponent>();
        }
        else {
            // Without a main camera, the first active one.
            for ( auto [entity, camera, tag]: scene.GetRegistry().view<scene::CameraComponent, scene::TagComponent>().each() ) {
                if ( tag.IsActive() && camera.HasCamera() ) {
                    primary = &camera;
                    break;
                }
            }
        }

        auto look{ primary ? primary->GetCamera().GetLook() : GetCameralessLook( scene ) };
        const auto &view{ mContext.mEditorState->mViewSettings };

        if ( view.mExposureOverride ) {
            look.mExposure = view.mExposure;
        }

        auto &editorCamera{ *mContext.mEditorCamera };
        editorCamera.SetLook( look );

        // Metering, aperture and vignette set the brightness too; without a camera, those of a new one.
        editorCamera.SetVignetteSettings( primary ? primary->GetCamera().GetVignetteSettings() : scene::VignetteSettings{} );

        // The scene's blur in the editor view's own framing: a linked lens would take over its field of view.
        auto lens{ primary ? primary->GetCamera().GetDepthOfFieldSettings() : scene::DepthOfFieldSettings{} };
        lens.mUsePhysicalLens = false;
        editorCamera.SetDepthOfFieldSettings( lens );
        editorCamera.SetAutoExposureSettings( primary ? primary->GetCamera().GetAutoExposureSettings() : scene::kCameraAutoExposure );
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
            mContext.mProject->SetMainCamera( mContext.mEditorCamera.get() );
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
            WriteGitIgnore( folder );
            ApplyTextureCompression( settings.mCompressTextures );
            UseProjectCache( *project );
            createdScene = CreateStarterScene( *project, settings.mTemplate );
            createdScene->SetCompressionEnabled( settings.mCompressScene );
            const filesystem::Path scenePath{ project->GetAssetsDirectory().GetPathTyped<std::filesystem::path>() / "Scenes" /
                ( settings.mCompressScene ? "Starter Scene.mktscn.zst" : "Starter Scene.mktscn" ) };
            createdScene->Serialize( scenePath );
            project->SetScenePath( scenePath );
            scene::SceneCamera initialCamera{};
            SetStarterWorldCamera( initialCamera, settings.mTemplate );
            project->SetMainCamera( &initialCamera );
            // Persist the starter world and its initial view before replacing the
            // current workspace. Canceling the form never creates project files.
            project->Serialize( target );
            ActivateProject( project, createdScene );
            mStartScreen.GetRecentProjects().MarkOpened( target, settings.mName );
            SchedulePreviewCapture();
            core::CVarRegistry::Get().SetValue<eastl::string>( "project_name", settings.mName );
            mContext.mNewProjectDialog.Close();
        } catch ( const std::exception &error ) {
            if ( createdScene && createdScene != mContext.mEditorState->mActiveScene ) {
                scene::SceneManager::Get()->Unload( createdScene );
            }
            ApplyTextureCompression( mContext.mProject ? mContext.mProject->GetCompressTextures() : previousCompression );
            RestoreProjectCache( mContext.mProject );
            mContext.mNewProjectDialog.SetError( error.what() );
        }
    }

    auto EditorWorkspace::OpenProject( filesystem::Path path, bool sandbox ) -> void {
        MKT_BEGIN_PROFILER();

        // The Sandbox only opens bundled demos; the scene viewer opens anything.
        sandbox = sandbox || ( mContext.mEditorState->mSandboxMode && !mContext.mEditorState->mViewerMode );

        if ( sandbox ) {
            if ( path.IsEmpty() ) {
                return;
            }

            if ( !IsDemoProject( path ) ) {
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
                                                                                                                                        UseProjectCache( *loaded );
                                                                                                                                        state->mScene = loaded->GetScenePath().IsEmpty() ? CreateStarterScene( *loaded ) : scene::SceneManager::Get()->Load( loaded->GetScenePath() );

                                                                                                                                        if ( !state->mScene ) {
                                                                                                                                            MKT_THROW_RUNTIME_ERROR( MKT_LOC( "editor_layer_could_not_open_the_project_s_scene" ).c_str() );
                                                                                                                                        }

                                                                                                                                        // Used by the APP to display in the window header
                                                                                                                                        auto &cVars{ core::CVarRegistry::Get() };
                                                                                                                                        cVars.SetValue<eastl::string>( "project_name", loaded->GetName().data() );
                                                                                                                                    } catch ( ... ) {
                                                                                                                                        ApplyTextureCompression( previous );
                                                                                                                                        RestoreProjectCache( mContext.mProject );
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
                                                                                                                                    else {
                                                                                                                                        mStartScreen.GetRecentProjects().MarkOpened( state->mProject->GetLocation(), state->mProject->GetName() );
                                                                                                                                        SchedulePreviewCapture();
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
                    mContext.mEditorState->mActiveScene->SetSourcePath( target );
                    mContext.mEditorState->mSavedSceneCompression = mContext.mEditorState->mActiveScene->IsCompressionEnabled();
                    mContext.mEditorState->mUndo.MarkSaved( { .mKind = UndoDocumentKind::eScene } );

                    if ( mContext.mProject ) {
                        mContext.mProject->SetScenePath( target );
                        PersistEditorCamera();
                    }

                    // Any save of a project refreshes its entry and preview on the start screen.
                    if ( mContext.mProject ) {
                        RecordProjectSave();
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
            mStartScreen.Close();
        }
        else if ( !mContext.mWorldSelector.IsOpen() && !mContext.mNewProjectDialog.IsOpen() ) {
            DrawStartScreen();
        }

        auto project{ mContext.mWorldSelector.Draw( mContext.mDevice, mContext.mWorkspacePosition, mContext.mWorkspaceSize, mContext.mEditorState->HasWorkspace() ) };
        if ( !project.IsEmpty() ) {
            OpenProject( eastl::move( project ) );
        }

        if ( mContext.mWorldSelector.ConsumeSceneFileRequest() ) {
            OpenSceneFile();
        }

        if ( mSceneViewerDialog.Draw( mContext.mDevice ) == SceneViewerAction::eOpen &&
             ConfirmWorkspaceChange( WorkspaceAction::eOpenSceneViewer, mSceneViewerDialog.GetFile() ) ) {
            StartSceneViewer( mSceneViewerDialog.GetFile() );
        }

        UpdateSceneViewer();
        UpdatePreviewCapture();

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
            case WorkspaceAction::eOpenSceneViewer:
                mWorkspaceChangeApproved = false;
                StartSceneViewer( path );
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

    auto EditorWorkspace::RecordProjectSave() -> void {
        const auto &location{ mContext.mProject->GetLocation() };

        if ( !RecentProjects::IsListable( location ) ) {
            return;
        }

        mStartScreen.GetRecentProjects().MarkSaved( location, mContext.mProject->GetName() );
        CaptureProjectPreview();
    }

    auto EditorWorkspace::CaptureProjectPreview() -> bool {
        if ( !mContext.mProject || !RecentProjects::IsListable( mContext.mProject->GetLocation() ) ) {
            return true;
        }

        // The start screen's preview: the scene view as it is now, kept in the editor's cache.
        auto *capture{ mContext.mEditorState->mEditorRenderer ? mContext.mEditorState->mEditorRenderer->GetCapture() : nullptr };
        const auto preview{ RecentProjects::GetPreviewPath( mContext.mProject->GetLocation() ) };
        std::error_code error{};
        std::filesystem::create_directories( preview.GetPathTyped<std::filesystem::path>().parent_path(), error );

        // Busy with another capture: the caller may try again later.
        return !capture || error || capture->RequestCapture( preview );
    }

    auto EditorWorkspace::SchedulePreviewCapture() -> void {
        std::error_code error{};
        const auto &location{ mContext.mProject->GetLocation() };
        const bool cached{ std::filesystem::is_regular_file( RecentProjects::GetPreviewPath( location ).GetPathTyped<std::filesystem::path>(), error ) };

        mPreviewCaptureTime = RecentProjects::IsListable( location ) && !cached ? ImGui::GetTime() + kPreviewCaptureDelay : kNoPreviewCapture;
    }

    auto EditorWorkspace::UpdatePreviewCapture() -> void {
        if ( mPreviewCaptureTime == kNoPreviewCapture || ImGui::GetTime() < mPreviewCaptureTime ) {
            return;
        }

        // Wait for a still, loaded scene in the editor: not while playing, saving or opening, and
        // not before the scene's queued actors ( models still streaming in ) are created.
        const auto *scene{ mContext.mEditorState->mActiveScene };

        if ( !mContext.mProject || mContext.mEditorState->mSandboxMode ) {
            mPreviewCaptureTime = kNoPreviewCapture;
            return;
        }

        if ( mContext.mEditorState->mRuntimeActive || mContext.mWorkspaceOperation.IsVisible() || !scene || scene->HasPendingActorCommands() ) {
            return;
        }

        if ( CaptureProjectPreview() ) {
            mPreviewCaptureTime = kNoPreviewCapture;
        }
    }

    auto EditorWorkspace::DrawStartScreen() -> void {
        MKT_BEGIN_PROFILER();

        switch ( mStartScreen.Draw( mContext.mDevice, mContext.mWorkspacePosition, mContext.mWorkspaceSize, mContext.mEditorState->HasWorkspace() ) ) {
            case StartScreenAction::eNewProject:
                CreateProject();
                break;
            case StartScreenAction::eOpenProject:
                OpenProject();
                break;
            case StartScreenAction::eOpenRecentProject:
                OpenProject( mStartScreen.GetChosenProject() );
                break;
            case StartScreenAction::eOpenSceneFile:
                OpenSceneFile();
                break;
            case StartScreenAction::eDemoProjects:
                mContext.mWorldSelector.Open();
                break;
            case StartScreenAction::eSandbox:
                EnterSandbox();
                break;
            case StartScreenAction::eNone:
                break;
        }
    }

    auto EditorWorkspace::OpenStartScreen() -> void {
        if ( !mContext.mEditorState->mRuntimeActive ) {
            mContext.mWorldSelector.Close();
            mStartScreen.Open();
        }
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
                    imgui::GetColorU32( failed ? imgui::ThemeColor::eError : imgui::ThemeColor::eSuccess ), 3.5f );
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
        auto &scene{ *mContext.mEditorState->mActiveScene };

        for ( auto [entity, camera, tag]: scene.GetRegistry().view<scene::CameraComponent, scene::TagComponent>().each() ) {
            if ( camera.IsMainCamera() ) {
                MatchEditorCamera( *mContext.mEditorCamera, *scene.FindByID( tag.GetGuid() ) );
                break;
            }
        }
    }

    auto EditorWorkspace::OpenSceneFile( filesystem::Path path ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mContext.mEditorState->mRuntimeActive || IsWorkspaceBusy() ) {
            return;
        }

        if ( path.IsEmpty() ) {
            path = filesystem::OpenFileDialog( { { MKT_LOC( "scene_viewer_files" ).c_str(), kSceneViewerFilter } } );
        }

        if ( path.IsEmpty() ) {
            return;
        }

        if ( !IsSceneViewerFile( path ) ) {
            mContext.mWorkflowError = MKT_LOC( "scene_viewer_unsupported" );
            return;
        }

        mContext.mWorldSelector.Close();
        mSceneViewerDialog.Open( path.ToAbsolute() );
    }

    auto EditorWorkspace::StartSceneViewer( const filesystem::Path &file ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mContext.mEditorState->mRuntimeActive ) {
            return;
        }

        struct LoadState {
            project::ProjectHandle mProject{};
            scene::World *mScene{};
            std::filesystem::path mFolder{};
            core::u64 mModelRoot{};
            core::u64 mCamera{};
            core::u64 mSun{};
        };

        auto state{ std::make_shared<LoadState>() };
        const auto settings{ mSceneViewerDialog.GetSettings() };
        mContext.mWorkflowError.clear();

        const bool started{ mContext.mWorkspaceOperation.Start( MKT_LOC( "scene_viewer_opening" ).c_str(), file.GetC_Str(), {
            { MKT_LOC( "scene_viewer_preparing" ).c_str(), [this, state, file, settings]() {
                state->mFolder = GetSceneViewerFolder( file );
                state->mProject = CreateViewerProject( mProjectSerializer, file, state->mFolder, settings );
            } },
            { MKT_LOC( "scene_viewer_loading_scene" ).c_str(), [this, state, file, settings]() {
                const bool previous{ asset::AssetRegistryService::Get()->IsTextureCompressionEnabled() };

                try {
                    ApplyTextureCompression( state->mProject->GetCompressTextures() );
                    UseProjectCache( *state->mProject );
                    const bool sceneFile{ IsMikotoSceneFile( file ) };
                    const auto name{ file.GetPathTyped<std::filesystem::path>().stem().string() };
                    state->mScene = sceneFile ? scene::SceneManager::Get()->Load( file ) : scene::SceneManager::Get()->CreateScene( name.c_str() );

                    if ( !state->mScene ) {
                        MKT_THROW_RUNTIME_ERROR( MKT_LOC( "editor_layer_could_not_open_the_project_s_scene" ).c_str() );
                    }

                    auto &world{ *state->mScene };

                    if ( settings.mEnvironment != ViewerEnvironment::eScene ) {
                        HideSceneEnvironment( world );
                    }

                    AddViewerEnvironment( world, settings );
                    state->mSun = settings.mLighting == ViewerLighting::eFile ? 0 : AddViewerSun( world );

                    bool hasCamera{};

                    for ( auto [entity, camera]: world.GetRegistry().view<scene::CameraComponent>().each() ) {
                        ApplyViewerBackground( camera, settings );
                        hasCamera = true;
                    }

                    if ( !hasCamera ) {
                        state->mCamera = AddViewerCamera( world, settings );
                    }

                    // A model expands over the next frames; its root carries a GUID chosen here.
                    if ( !sceneFile ) {
                        state->mModelRoot = NewActorGuid( world );
                        world.PushActor( { .mName = name.c_str(), .mModelAsset = asset::AssetRef<asset::Model>{ file }, .mGuid = state->mModelRoot } );
                    }
                } catch ( ... ) {
                    ApplyTextureCompression( previous );
                    RestoreProjectCache( mContext.mProject );
                    throw;
                }
            } },
            { MKT_LOC( "scene_viewer_applying" ).c_str(), [this, state, settings]() {
                ActivateProject( state->mProject, state->mScene );
                mContext.mEditorState->mSandboxMode = true;
                mContext.mEditorState->mViewerMode = true;
                mViewerFolder = state->mFolder;
                mViewerSettings = settings;
                mViewerModelRoot = state->mModelRoot;
                mViewerCamera = state->mCamera;
                mViewerSun = state->mSun;
                mViewerWaitStart = ImGui::GetTime();
                mViewerPending = true;
            } } } ) };

        if ( !started ) {
            mContext.mWorkflowError = MKT_LOC( "editor_layer_another_workspace_operation_is_already_active" ).c_str();
        }
    }

    auto EditorWorkspace::UpdateSceneViewer() -> void {
        if ( !mViewerPending || mContext.mWorkspaceOperation.IsVisible() ) {
            return;
        }

        auto *scene{ mContext.mEditorState->mActiveScene };

        if ( !scene || !mContext.mEditorState->mViewerMode ) {
            mViewerPending = false;
            return;
        }

        const bool waitedLongEnough{ ImGui::GetTime() - mViewerWaitStart > kViewerWaitSeconds };

        if ( mViewerModelRoot ) {
            if ( const auto progress{ scene->GetModelCreationProgress( mViewerModelRoot ) }; progress && !progress->mError.empty() ) {
                mContext.mWorkflowError = string::Format( "{} {}", MKT_LOC( "scene_viewer_model_failed" ).c_str(), progress->mError.c_str() );
                mViewerPending = false;
                return;
            }

            // The root appears once the queued creation starts.
            if ( !scene->FindByID( mViewerModelRoot ) && !waitedLongEnough ) {
                return;
            }
        }

        if ( scene->HasPendingActorCommands() && !waitedLongEnough ) {
            return;
        }

        mViewerPending = false;

        if ( mViewerSettings.mLighting == ViewerLighting::eSun ) {
            HideFileLights( *scene, mViewerSun );
        }

        // The file's camera, when asked for and the file has one; the viewer's camera follows it.
        if ( auto *camera{ mViewerSettings.mCamera == ViewerCamera::eFile ? FindFileCamera( *scene, mViewerCamera ) : nullptr } ) {
            MatchEditorCamera( *mContext.mEditorCamera, *camera );

            if ( auto *own{ scene->FindByID( mViewerCamera ) } ) {
                own->GetComponent<scene::TransformComponent>().SetTransform( camera->GetComponent<scene::TransformComponent>().GetWorldTransform() );
            }

            return;
        }

        FrameSceneViewer();
    }

    auto EditorWorkspace::FrameSceneViewer() -> void {
        auto &scene{ *mContext.mEditorState->mActiveScene };
        math::Bounds bounds{};

        for ( auto [entity, mesh, transform, tag]: scene.GetRegistry().view<scene::MeshComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            if ( !tag.IsActive() || !mesh.HasMesh() ) {
                continue;
            }

            if ( const auto meshBounds{ mesh.GetMesh()->GetTransformedBounds( transform.GetWorldTransform() ) }; meshBounds.mIsValid ) {
                bounds.Include( meshBounds.mMinimum );
                bounds.Include( meshBounds.mMaximum );
            }
        }

        // Nothing to frame keeps the project's default view.
        if ( !bounds.mIsValid ) {
            return;
        }

        const core::float3 center{ ( bounds.mMinimum + bounds.mMaximum ) * 0.5f };
        const core::f32 radius{ glm::max( glm::length( bounds.mMaximum - bounds.mMinimum ) * 0.5f, kViewerMinimumRadius ) };
        const core::f32 fieldOfView{ glm::radians( mContext.mEditorCamera->GetFOV() ) };
        const core::f32 distance{ radius * kViewerFrameMargin / glm::sin( fieldOfView * 0.5f ) };
        const core::float3 position{ center + glm::normalize( kViewerFrameDirection ) * distance };
        const core::f32 nearPlane{ radius * kViewerNearFraction };
        const core::f32 farPlane{ glm::max( distance + radius * kViewerFarRadii, kViewerMinimumFar ) };

        mContext.mEditorCamera->SetProjectionType( scene::ProjectionType::ePerspective );
        mContext.mEditorCamera->SetClipPlanes( nearPlane, farPlane );
        mContext.mEditorCamera->LookAt( position, center );

        if ( auto *camera{ scene.FindByID( mViewerCamera ) } ) {
            camera->GetComponent<scene::TransformComponent>().SetTransform( glm::inverse( glm::lookAt( position, center, core::float3{ 0.0f, 1.0f, 0.0f } ) ) );
            auto &lens{ camera->GetComponent<scene::CameraComponent>().GetCamera() };
            lens.SetClipPlanes( nearPlane, farPlane );
            lens.SetFieldOfView( mContext.mEditorCamera->GetFOV() );
        }
    }

    auto EditorWorkspace::CreateStarterScene( const project::Project &project, const StarterTemplate type ) -> scene::World * {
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
        // Only the playground has scripts and a cloud layer to install.
        StarterWorldResources resources{
            .mTemplate = type,
            .mCube = mContext.mEditorState->LoadPrefabNow( PrefabModelType::eCube ),
        };

        if ( type == StarterTemplate::ePlayground ) {
            resources.mCubeController = installController( "Lua", "StarterCubesController.lua" );
            ( void )installController( "CSharp", "ThirdPersonPlayer.cs" );
            resources.mCharacterProject = project.GetScriptProjectPath();
            resources.mCloudMaterial = GetStarterCloudMaterial(
                filesystem::Path{ project.GetAssetsDirectory().GetPathTyped<std::filesystem::path>() / "Materials/Procedural_Cumulus_Sky.mktmtl" } );
        }

        auto *world{ scene::SceneManager::Get()->CreateScene( "Starter Scene" ) };
        try {
            PopulateStarterWorld( *world, resources );
            return world;
        } catch ( ... ) {
            scene::SceneManager::Get()->Unload( world );
            throw;
        }
    }
}// namespace mikoto::editor
