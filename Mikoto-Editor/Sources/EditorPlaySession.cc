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
#include <string>
#include <system_error>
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
#include <Application/RendererTools.hh>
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

#include <Math/Math.hh>

#include <Multiplayer/MultiplayerSystem.hh>

#include <Networking/NetworkTransport.hh>

#include <Physics/PhysicSystem.hh>

#include <Platform/ActionManager.hh>
#include <Platform/CoreEvents.hh>
#include <Platform/InputSystem.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/Gui/CanvasInput.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Utility.hh>

#include <Scene/GameView.hh>
#include <Scene/Components/AudioRuntime.hh>
#include <Scene/Component.hh>
#include <Threading/TaskService.hh>

#include <Scene/World.hh>
#include <Scene/SceneManager.hh>

#include <Scripting/Behaviour/LuaDebugger.hh>
#include <Scripting/Behaviour/ScriptBuilder.hh>
#include <Scripting/Game/GameFlow.hh>
#include <Scripting/Game/GameRecorder.hh>
#include <Scripting/Game/GameRendering.hh>
#include <Scripting/Game/GameSaves.hh>
#include <Scripting/Game/GameControls.hh>
#include <Scripting/Game/GameSettings.hh>
#include <Scripting/ScriptingService.hh>
#if defined( MIKOTO_EDITOR_TRACY_VIEWER )
#endif
#include <Application/RenderOutputViews.hh>
#include <Layers/EditorDebugging.hh>
#include <Layers/EditorLayer.hh>
#include <Panels/GamePreviewPanel.hh>
#include <Panels/ViewportPanel.hh>

#include <Layers/EditorWidgets.hh>

namespace mikoto::editor {

    // The game view shares the editor's quality settings but none of its view options or
    // diagnostics, except the renderer info and GPU overlays, which follow the editor's switches.
    static auto GetGameViewSettings( renderer::SceneRenderSettings settings, const EditorState &state ) -> renderer::SceneRenderSettings {
        settings.mVisualizeFrustum = false;
        settings.mVisualizeCascades = false;

        // A recording is of the game only.
        const bool showsPhysics{ state.mRuntimeActive && state.mShowsPhysicsInGame && !scripting::GameRecorder::IsRecording() };
        const auto physicsDebug{ showsPhysics ? settings.mView.mPhysicsDebug : physics::PhysicsDebugDrawSettings{} };
        settings.mView = {
            .mInfoOverlay = state.mShowRendererInfo,
            .mInfoOverlayCorner = state.mRendererInfoCorner,
            .mGpuOverlay = state.mGpuOverlay,
            .mGpuOverlayCorner = state.mGpuOverlayCorner,
            .mIsEditorView = true,
            .mPhysicsDebug = physicsDebug,
        };
        return settings;
    }
    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::platform;
    using namespace mikoto::renderer;
    using namespace mikoto::renderer::rhi;

    MKT_NODISCARD static auto GetPlayerName( const core::u32 index ) -> eastl::string {
        return string::Format( "{} {}", MKT_LOC( "play_with_player" ), index + 1 );
    }

    auto EditorPlaySession::UpdatePlayRequests() -> void {
        MKT_BEGIN_PROFILER();

        if ( mContext.mStopRequested ) {
            mContext.mStopRequested = false;
            StopPlay();
        }

        // What is dragged isn't a part of the scene yet.
        if ( mContext.mPlayRequested && mContext.mEditorState->mDraggedActor == 0 ) {
            mContext.mPlayRequested = false;

            // The scene is what is played, not the prefab that is open alone.
            if ( mContext.mPrefabStage->IsOpen() ) {
                mContext.mPrefabStage->Close( [this] { mContext.mPlayRequested = true; } );
                return;
            }

            StartPlay();
        }
    }

    auto EditorPlaySession::UpdateGameCamera() -> void {
        mContext.mEditorState->mGameCamera = nullptr;

        if ( !mContext.mEditorState->mActiveScene ) {
            return;
        }

        const auto &size{ mContext.mEditorState->mGamePreviewSize };

        if ( !scene::UpdateGameView( *mContext.mEditorState->mActiveScene, { size.x, size.y }, mGameCamera ) ) {
            return;
        }
        mContext.mEditorState->mGameCamera = &mGameCamera;
    }

    auto EditorPlaySession::StartGuests( const filesystem::Path &snapshot ) -> void {
        auto &state{ *mContext.mEditorState };
        state.mPlayedView = 0;

        if ( state.mPlayOptions.mPlayers < 2 ) {
            return;
        }

        auto *host{ multiplayer::MultiplayerSystem::Find( *mRuntimeScene ) };
        host->SetName( GetPlayerName( 0 ) );

        // Port 0: nobody from other machines.
        if ( !host->Host( 0, true ) ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot start a game for several players." );
        }

        for ( core::u32 index{ 1 }; index < state.mPlayOptions.mPlayers; ++index ) {
            auto &guest{ *state.mPlayGuests.emplace_back( eastl::make_unique<PlayGuest>() ) };
            guest.mWorld = WorldHandle::New( GetPlayerName( index ) );
            guest.mWorld->Deserialize( snapshot );
            guest.mWorld->SetOrigin( mEditScene->GetOrigin() );
            guest.mWorld->SetSourcePath( mEditScene->GetSourcePath() );
            guest.mWorld->SetScreen( index );
            guest.mWorld->SetFocus( false );
            guest.mRenderer = ISceneRenderer::Create()
                .SetName( GetPlayerName( index ) )
                .SetDevice( renderer::RenderSystem::Get()->GetGpuDevice() )
                .SetQuality( mContext.mEditorRenderer->GetQuality() )
                .SetFlags( kGameViewFlags )
                .Build();
        }
    }

    // A world wakes its scripts and starts them before the next world does: they are one program, with the same static fields.
    auto EditorPlaySession::JoinGuest( PlayGuest &guest, const core::u32 index ) -> void {
        guest.mHasJoined = true;
        guest.mWorld->SetState( scene::WorldState::ePlaying );

        auto *system{ multiplayer::MultiplayerSystem::Find( *guest.mWorld ) };
        system->SetName( GetPlayerName( index ) );

        if ( !system->ConnectLocally( *multiplayer::MultiplayerSystem::Find( *mRuntimeScene ), true ) ) {
            MKT_CORE_LOGGER_ERROR( "{} cannot join the game.", guest.mWorld->GetName() );
        }
    }

    auto EditorPlaySession::StopGuests() -> void {
        for ( auto &guest: mContext.mEditorState->mPlayGuests ) {
            guest->mWorld->SetState( scene::WorldState::eIdle );

            if ( guest->mRenderer ) {
                guest->mRenderer->Shutdown();
            }
        }

        mContext.mEditorState->mPlayGuests.clear();
        mContext.mEditorState->mPlayedView = 0;
        network::NetworkTransport::SetConditions( {} );
    }

    auto EditorPlaySession::UpdateGuests( const core::f32 timeStep ) -> void {
        MKT_BEGIN_PROFILER();

        auto &state{ *mContext.mEditorState };

        if ( state.mPlayGuests.empty() ) {
            return;
        }

        network::NetworkTransport::SetConditions( state.mPlayOptions.mConditions );
        mRuntimeScene->SetFocus( state.mPlayedView == 0 );

        for ( core::u32 index{}; index < state.mPlayGuests.size(); ++index ) {
            auto &guest{ *state.mPlayGuests[index] };
            guest.mWorld->SetFocus( state.mPlayedView == index + 1 );

            if ( !guest.mHasJoined ) {
                JoinGuest( guest, index + 1 );
            }

            if ( guest.mHasCamera ) {
                ( void )guest.mWorld->FollowOrigin( guest.mWorld->GetOrigin() + core::double3{ guest.mCamera.GetPosition() } );
            }

            guest.mWorld->Update( timeStep );
            guest.mHasCamera = scene::UpdateGameView( *guest.mWorld, { guest.mSize.x, guest.mSize.y }, guest.mCamera );
        }
    }

    // It starts with the settings that every view starts with. The project's come afterwards, and what they need is
    // built while the editor goes on: ray tracing can take long.
    static auto PrepareRenderer( ISceneRenderer &renderer ) -> bool {
        if ( !renderer.IsRenderAvailable() ) {
            renderer.Initialize();
        }

        return renderer.IsRenderAvailable();
    }

    auto EditorPlaySession::RenderGuests( renderer::SceneRenderSettings settings ) -> void {
        // The numbers over the picture are the first view's.
        settings.mView.mInfoOverlay = false;
        settings.mView.mGpuOverlay = renderer::GpuOverlayDetail::eOff;

        for ( auto &guest: mContext.mEditorState->mPlayGuests ) {
            if ( !eastl::exchange( guest->mIsRequested, false ) || !guest->mHasCamera || !guest->mRenderer ) {
                continue;
            }

            if ( !PrepareRenderer( *guest->mRenderer ) ) {
                continue;
            }

            guest->mRenderer->ApplySettings( settings );
            guest->mCamera.SetViewportSize( guest->mSize.x, guest->mSize.y );
            guest->mRenderer->PrepareView( { .mWorld = guest->mWorld.GetPtr(), .mCamera = &guest->mCamera, .mUiTarget = guest->mWorld->GetScreen() } );
            guest->mRenderer->Render();
        }
    }

    auto EditorPlaySession::UpdateGameViewport() -> void {
        if ( mContext.mEditorState->mGameCamera ) {
            // The panel measures its content during UI layout. Apply the current
            // size before either renderer consumes the game camera this frame.
            mGameCamera.SetViewportSize( mContext.mEditorState->mGamePreviewSize.x, mContext.mEditorState->mGamePreviewSize.y );
        }
    }

    auto EditorPlaySession::RenderGamePreview( core::f32 timeStep ) -> void {
        const bool requested{ eastl::exchange( mContext.mEditorState->mGamePreviewRequested, false ) };

        if ( !requested || !mContext.mEditorState->mActiveScene || !mContext.mEditorState->mGameCamera ||
             !mContext.mGameRenderer || !mContext.mEditorRenderer ) {
            return;
        }

        const auto settings{ GetGameViewSettings( mContext.mEditorRenderer->GetSettings(), *mContext.mEditorState ) };

        if ( !PrepareRenderer( *mContext.mGameRenderer ) ) {
            return;
        }

        // During Play the player's quality changes apply too ( GameSettings ).
        auto gameSettings{ settings };

        if ( mContext.mEditorState->mRuntimeActive ) {
            scripting::GameSettings::ApplyTo( gameSettings );
            scripting::GameRendering::ApplyTo( gameSettings );
            scripting::GameSaves::CapturePicture( *mContext.mGameRenderer );
        }

        mContext.mGameRenderer->ApplySettings( gameSettings );
        mContext.mGameRenderer->PrepareView( { .mWorld = mContext.mEditorState->mActiveScene, .mCamera = &mGameCamera, .mUiTarget = ui::kScreenTarget } );
        mContext.mGameRenderer->Render();
        scripting::GameRecorder::Submit( mContext.mGameRenderer->GetFinalImage() );
        RenderGuests( gameSettings );
    }

    // Play's scene and the copies of its materials; they live only while playing.
    static auto GetPlayFolder() -> std::filesystem::path {
        constexpr auto kFolder{ filesystem::CacheDirectories::kPlayFolder };
        return filesystem::CacheDirectories::GetWorkDirectory().GetPathTyped<std::filesystem::path>() / std::string{ kFolder.data(), kFolder.size() };
    }

    static auto ClearPlayFolder() -> void {
        std::error_code error{};
        std::filesystem::remove_all( GetPlayFolder(), error );
    }

    auto EditorPlaySession::StartPlay() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mContext.mEditorState->HasWorkspace() || mContext.mEditorState->mRuntimeActive ) {
            return;
        }

        scripting::LuaDebugger::Get().Arm();

        try {
            bool cameraFound{};

            for ( auto [entity, camera, tag]: mContext.mEditorState->mActiveScene->GetRegistry().view<scene::CameraComponent, scene::TagComponent>().each() ) {
                cameraFound |= camera.HasCamera() && tag.IsActive();
            }

            if ( !cameraFound ) {
                MKT_THROW_RUNTIME_ERROR( MKT_LOC( "editor_layer_add_an_active_camera_component_before_entering_play_mode" ).c_str() );
            }

            // As Unity, Play waits for compiled scripts: not while the scene's C# or C++ scripts
            // build, nor when their last build failed ( the Compiler Status panel has why ).
            bool usesCSharp{};
            bool usesNative{};

            for ( auto [entity, behaviours]: mContext.mEditorState->mActiveScene->GetRegistry().view<scene::BehaviourComponent>().each() ) {
                for ( const auto &slot: behaviours.GetSlots() ) {
                    usesCSharp |= slot.mLanguage == scripting::ScriptLanguage::eCSharp;
                    usesNative |= slot.mLanguage == scripting::ScriptLanguage::eNative;
                }
            }

            for ( const auto [used, language]: { eastl::make_pair( usesCSharp, scripting::ScriptBuilder::Language::eCSharp ), eastl::make_pair( usesNative, scripting::ScriptBuilder::Language::eNative ) } ) {
                const auto &builder{ scripting::ScriptBuilder::Get( language ) };

                if ( used && builder.IsBuilding() ) {
                    MKT_THROW_RUNTIME_ERROR( MKT_LOC( "editor_layer_scripts_still_building" ).c_str() );
                }

                if ( used && builder.GetLastResult() && !builder.GetLastResult()->mSucceeded ) {
                    MKT_THROW_RUNTIME_ERROR( MKT_LOC( "editor_layer_script_project_build_failed" ).c_str() );
                }
            }

            // Play owns a deserialized scene; stopping discards simulation and
            // script edits while retaining the untouched editor scene.
            ClearPlayFolder();
            const filesystem::Path snapshot{ GetPlayFolder() / "PlaySnapshot.mktscn" };
            auto file{ filesystem::FileService::Get()->CreateNewFile( snapshot ) };

            if ( !file ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot create the Play snapshot." );
            }

            file->Write( mContext.mEditorState->mActiveScene->SerializeText( snapshot, true ) );
            auto runtime{ WorldHandle::New( "Play" ) };
            runtime->Deserialize( snapshot );

            // Same origin as the editor's scene, so the editor camera keeps its place.
            runtime->SetOrigin( mContext.mEditorState->mActiveScene->GetOrigin() );
            runtime->SetSourcePath( mContext.mEditorState->mActiveScene->GetSourcePath() );
            mEditScene = mContext.mEditorState->mActiveScene;
            mEditScene->SetState( scene::WorldState::eIdle );
            mEditorAnimatorSuspensions.clear();

            for ( auto [entity, component]: mEditScene->GetRegistry().view<scene::AnimatorComponent>().each() ) {
                if ( auto *animator{ mEditScene->GetAnimation().Find( component.GetAnimatorID() ) } ) {
                    mEditorAnimatorSuspensions.emplace( component.GetAnimatorID(), animator->IsSuspended() );
                    animator->SetSuspended( true );
                }
            }

            // The snapshot preserves GUIDs, but its entities have new addresses.
            // Clear outgoing highlights/picks, then select the matching runtime
            // entities by ID so the Inspector and multi-selection stay in sync.
            const auto selectedEntities{ mContext.mEditorState->mSelectedEntityIDs };
            mContext.mEditorState->SelectEntity( nullptr );
            mRuntimeScene = eastl::move( runtime );

            // The editor's world doesn't update during Play: its probe capture views ( whole scene
            // renderers ) go until its next capture after Stop.
            mEditScene->GetRenderState()->ReleaseReflectionCaptureViews();
            mContext.mEditorState->mActiveScene = mRuntimeScene.GetPtr();
            mContext.mEditorState->SelectEntities( selectedEntities );
            mContext.mEditorState->mRuntimeActive = true;
            // The editor copy remains alive during Play. Silence its preview
            // voices and listeners so they cannot mix with the runtime scene.
            mEditorAudioPreviews.clear();

            for ( auto [entity, voice]: mEditScene->GetRegistry().view<scene::AudioVoice>().each() ) {
                if ( auto source{ voice.GetSource() }; source && source->IsPlaying() ) {
                    mEditorAudioPreviews.push_back( source );
                    source->Pause();
                }
            }

            for ( auto [entity, slot]: mEditScene->GetRegistry().view<scene::AudioListenerSlot>().each() ) {
                if ( auto *listener{ slot.GetListener() } ) {
                    listener->SetEnabled( false );
                }
            }

            // The game layer takes the project's classes and the scene's path.
            scripting::GameFlowWorldSystem::SetProjectClasses( mContext.mProject->GetGameClasses() );
            scripting::GameFlowWorldSystem::SetStartScene( mContext.mEditorState->mActiveScenePath.GetC_Str() );

            // The player's settings as a settings menu would leave them; in the
            // editor only the quality and volumes apply.
            scripting::GameControls::Begin();
            scripting::GameSettings::SetProject( mContext.mEditorRenderer->GetSettings() );
            scripting::GameSettings::Load();
            scripting::GameRendering::SetProject( mContext.mEditorRenderer->GetSettings() );

            {
                const EditorDebugging::Moment moment{ *mContext.mDebugging };
                mRuntimeScene->SetState( scene::WorldState::ePlaying );
            }

            StartGuests( snapshot );
            mContext.mWorkspace->ApplySceneLook( *mRuntimeScene );
            mContext.mEditorCamera->EnableCamera( false );
            mContext.mWindow->SetCursorMode( platform::CursorMode::eNormal );
            scripting::ScriptingService::Get()->GetCursor().End( *mContext.mWindow );
            ShowGame();
        } catch ( const std::exception &error ) {
            StopPlay();
            mContext.mWorkflowError = error.what();
        }
    }

    // Whoever presses Play wants to play: the game comes to the front with the keyboard.
    auto EditorPlaySession::ShowGame() -> void {
        const auto &state{ *mContext.mEditorState };
        mViewBefore = state.mLastView;

        if ( state.mScreenPresentTarget == ScreenPresentTarget::eScene ) {
            mContext.mChrome->ToggleViewportPresentation( ScreenPresentTarget::eGame );
        }

        auto *game{ mContext.mPanelRegistry.Get<GamePreviewPanel>() };
        mContext.mLayouts->ShowForNow( *game );
        game->Focus();
    }

    auto EditorPlaySession::ShowViewBefore() -> void {
        mContext.mLayouts->EndShowForNow();

        if ( eastl::exchange( mViewBefore, ScreenPresentTarget::eGame ) != ScreenPresentTarget::eScene ) {
            return;
        }

        if ( mContext.mEditorState->mScreenPresentTarget == ScreenPresentTarget::eGame ) {
            mContext.mChrome->ToggleViewportPresentation( ScreenPresentTarget::eScene );
        }

        mContext.mPanelRegistry.Get<ViewportPanel>()->Focus();
    }

    auto EditorPlaySession::StopPlay() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mContext.mEditorState->mRuntimeActive ) {
            return;
        }

        mRuntimeScene->SetState( scene::WorldState::eIdle );
        scripting::GameRecorder::Stop();
        scripting::ScriptingService::Get()->GetCursor().End( *mContext.mWindow );
        scripting::GameControls::End();
        platform::InputSystem::Get()->StopRumble();
        mContext.mWindow->SetCursorMode( platform::CursorMode::eNormal );
        mContext.mEditorCamera->EnableCamera( false );
        mContext.mDevice->WaitIdle();
        StopGuests();

        // Rebind selection before releasing the runtime scene. Runtime-only
        // entities are omitted by SelectEntities when absent from the edit scene.
        const auto selectedEntities{ mContext.mEditorState->mSelectedEntityIDs };
        mContext.mEditorState->SelectEntity( nullptr );

        // The runtime's origin may have moved during Play: bring the editor camera back to the
        // editor scene's origin.
        mContext.mEditorCamera->TranslateView( core::float3{ mRuntimeScene->GetOrigin() - mEditScene->GetOrigin() } );
        mContext.mEditorState->mActiveScene = mEditScene;
        mContext.mEditorState->SelectEntities( selectedEntities );
        mContext.mEditorState->mRuntimeActive = false;
        mContext.mEditorState->mActiveCamera = mContext.mEditorCamera.get();
        mContext.mWorkspace->ApplySceneLook( *mEditScene );

        for ( const auto &[id, suspended]: mEditorAnimatorSuspensions ) {
            if ( auto *animator{ mEditScene->GetAnimation().Find( id ) } ) {
                animator->SetSuspended( suspended );
            }
        }

        mEditorAnimatorSuspensions.clear();
        mRuntimeScene = WorldHandle::CreateEmpty();
        ClearPlayFolder();

        for ( auto [entity, component, slot, tag]: mEditScene->GetRegistry().view<scene::AudioListenerComponent, scene::AudioListenerSlot, scene::TagComponent>().each() ) {
            if ( auto *listener{ slot.GetListener() } ) {
                listener->SetEnabled( component.IsEnabled() && tag.IsActive() );
            }
        }

        for ( auto &source: mEditorAudioPreviews ) {
            source->Continue();
        }

        mEditorAudioPreviews.clear();
        mEditScene = nullptr;
        ShowViewBefore();
    }
}// namespace mikoto::editor
