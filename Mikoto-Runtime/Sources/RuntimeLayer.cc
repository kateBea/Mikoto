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

#include <EASTL/algorithm.h>

#include <Core/Profiler.hh>
#include <Core/Exception.hh>

#include <Platform/InputSystem.hh>

#include <Physics/PhysicSystem.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Gui/CanvasInput.hh>

#include <Scene/SceneManager.hh>
#include <Scene/TagsAndLayers.hh>
#include <Scene/World.hh>

#include <Scripting/ScriptingService.hh>
#include <Scripting/Behaviour/ExecutionOrder.hh>
#include <Scripting/Game/GameFlow.hh>
#include <Scripting/Game/GameSettings.hh>

#include <Ui/RmlUiService.hh>
#include <Ui/UiPanels.hh>

#include <Layers/RuntimeLayer.hh>

namespace mikoto::runtime {
    using namespace core;
    using namespace scene;
    using namespace renderer;
    using namespace renderer::rhi;

    RuntimeLayer::RuntimeLayer( platform::IWindow* window, project::Project& project )
        : mName{ "Game" }, mWindow{ window }, mProject{ &project } {
    }

    auto RuntimeLayer::OnCreate() -> void {
        MKT_BEGIN_PROFILER();

        // Before the scene: its behaviours name scripts relative to the project.
        scripting::ScriptingService::Get()->SetProject( mProject->GetLocation().GetDirectory(), mProject->GetAssetsDirectory(), mProject->GetCacheDirectory(), false );

        if ( mProject->GetScenePath().IsEmpty() ) {
            MKT_THROW_RUNTIME_ERROR( "The project has no startup scene. Save a scene in the editor first." );
        }

        // Streamed hierarchies come from cooked cell files when the scene has a current cook.
        scene::World::SetCookedCellsEnabled( true );
        mScene = scene::SceneManager::Get()->Load( mProject->GetScenePath() );

        if ( !mScene ) {
            MKT_THROW_RUNTIME_ERROR( "Could not load the project's startup scene." );
        }

        physics::PhysicSystem::Get()->SetFixedStepRate( mProject->GetPhysicsStepRate() );

        if ( auto *input{ platform::InputSystem::GetPtr() } ) {
            input->SetActionMap( mProject->GetInputActions() );
        }

        scripting::ExecutionOrderTable::Set( mProject->GetExecutionOrder() );
        scene::ProjectTagsAndLayers::Set( mProject->GetTagsAndLayers() );
        scripting::GameFlowWorldSystem::SetProjectClasses( mProject->GetGameClasses() );
        scripting::GameFlowWorldSystem::SetStartScene( mProject->GetScenePath().GetC_Str() );

        // The player's saved settings: the window and VSync now, quality below.
        scripting::GameSettings::Load();
        scripting::GameSettings::SetWindow( mWindow );

        const auto& settings{ mProject->GetSceneRendererSettings() };
        mRenderer = ISceneRenderer::Create()
            .SetName( "GameRenderer" )
            .SetDevice( renderer::RenderSystem::Get()->GetGpuDevice() )
            .SetRenderResolution( settings.mResolution )
            .SetMultisampling( settings.mMultisampling )
            .Build();
        ApplyRendererSettings();
        mRenderer->Initialize();

        // Resolve the initial world transforms and camera before simulation starts.
        mScene->Update( 0.0f );
        UpdateCamera();
        mScene->SetState( scene::WorldState::ePlaying );
        mWindow->SetTitle( mProject->GetName() );
    }

    auto RuntimeLayer::ApplyRendererSettings() -> void {
        auto settings{ mProject->GetSceneRendererSettings() };
        scripting::GameSettings::ApplyTo( settings );
        mRenderer->ApplySettings( settings );
        mSettingsRevision = scripting::GameSettings::GetRevision();
    }

    auto RuntimeLayer::UpdateCamera() -> void {
        MKT_BEGIN_PROFILER();

        scene::CameraComponent* selected{};
        const scene::TransformComponent* transform{};
        core::u64 selectedID{};

        // Multiple Main Cameras are resolved deterministically by entity ID.
        for ( auto [entity, camera, pose, tag]: mScene->GetRegistry().view<scene::CameraComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            if ( tag.IsActive() && camera.HasCamera() && camera.IsMainCamera() && ( !selected || tag.GetGuid() < selectedID ) ) {
                selected = &camera;
                transform = &pose;
                selectedID = tag.GetGuid();
            }
        }

        if ( !selected ) {
            MKT_THROW_RUNTIME_ERROR( "No active Main Camera in the game scene." );
        }

        // The lens, look ( gamma, exposure, background ) and pose come with the camera.
        static_cast<scene::Camera&>( mCamera ) = selected->GetCamera();

        if ( !selected->IsAspectRatioFixed() ) {
            mCamera.SetViewportSize( mWindow->GetWidth(), mWindow->GetHeight() );
        }

        // Share the editor/renderer's orthonormal pose extraction: nested
        // nonuniformly scaled nodes must not introduce camera scale or shear.
        // Camera shakes move the view only, on top of the camera actor's pose.
        const auto pose{ scene::Camera::ExtractRenderPose( transform->GetWorldTransform() ) };
        scene::ApplyCameraShake( mCamera, pose, mScene->GetCameraShakes().GetOffset() );

    }

    auto RuntimeLayer::OnUpdate( float timeStep ) -> void {
        MKT_BEGIN_PROFILER();

        auto* input{ platform::InputSystem::GetPtr() };
        const auto mouse{ input->GetMousePos() };
        const bool down{ input->IsMouseKeyPressed( platform::MouseButton::Mouse_Button_Left ) };
        const core::float2 uv{
            core::as<core::f32>( mouse.first ) / eastl::max( mWindow->GetWidth(), 1 ),
            core::as<core::f32>( mouse.second ) / eastl::max( mWindow->GetHeight(), 1 )
        };
        const bool inside{ uv.x >= 0.0f && uv.y >= 0.0f && uv.x <= 1.0f && uv.y <= 1.0f };

        // UI documents take the pointer and keys first: over a button, or typing into a field,
        // the game and its canvases don't also react.
        const auto ui{ ui::FeedViewInput( mScene, &mCamera, ui::UiInputFrame{
            .mPointer = uv,
            .mInside = inside,
            .mKeyboard = true,
            .mButtonsDown = {
                down,
                input->IsMouseKeyPressed( platform::MouseButton::Mouse_Button_Right ),
                input->IsMouseKeyPressed( platform::MouseButton::Mouse_Button_Middle ),
            },
            .mWheel = input->GetMouseScrollDelta().second,
        } ) };

        scripting::ScriptingService::Get()->SetInputFocus( !ui.mKeyboard, inside && !ui.mPointer );

        renderer::UpdateCanvasInput( *mScene, mCamera, uv, down, down && !mPointerDown, !down && mPointerDown, inside && !ui.mPointer );
        mPointerDown = down;
        // Keys and the gamepad navigate the canvases from the game itself ( scripting::GameUiInput ).

        // Camera-relative rendering: keep the origin near last frame's camera; the
        // update republishes every transform relative to it before the camera is read again.
        ( void )mScene->FollowOrigin( mScene->GetOrigin() + core::double3{ mCamera.GetPosition() } );

        mScene->Update( timeStep );
        UpdateCamera();

        // Lay out the game UI with what this frame's scripts set, before the view draws it.
        renderer::RenderSystem::Get()->UpdateInterfaces();

        // Render from the pose produced by this frame's scripts and physics.
        mRenderer->PrepareView( { .mWorld = mScene, .mCamera = &mCamera, .mUiTarget = ui::kScreenTarget } );
        mRenderer->Render();
        renderer::RenderSystem::Get()->SetPresentTarget( mRenderer->GetFinalImage() );

        // A settings menu's changes reach the renderer the frame after.
        if ( mSettingsRevision != scripting::GameSettings::GetRevision() ) {
            ApplyRendererSettings();
        }

        scripting::GameSettings::WaitForFrameCap();
    }

    auto RuntimeLayer::OnRender( float ) -> void {
    }

    auto RuntimeLayer::GetName() const -> eastl::string_view {
        return mName;
    }

    auto RuntimeLayer::OnEvent( platform::Event& event ) -> void {
        if ( auto *ui{ ui::RmlUiService::GetPtr() } ) {
            ui->QueueEvent( event );
        }
    }

    auto RuntimeLayer::CancelInput() -> void {
        scripting::ScriptingService::Get()->SetInputFocus( false, false );

        if ( mScene ) {
            renderer::CancelCanvasInput( *mScene );
        }

        mPointerDown = false;
    }

    auto RuntimeLayer::OnDestroy() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mScene && !mRenderer ) {
            return;
        }

        CancelInput();
        scripting::GameSettings::SetWindow( nullptr );

        if ( mScene ) {
            mScene->SetState( scene::WorldState::eIdle );
        }

        if ( auto* render{ renderer::RenderSystem::GetPtr() } ) {
            if ( auto device{ render->GetGpuDevice() } ) {
                device->WaitIdle();
            }

            render->SetPresentTarget( {} );
        }

        if ( mRenderer ) {
            mRenderer->Shutdown();
            mRenderer.reset();
        }

        if ( mScene ) {
            scene::SceneManager::Get()->Unload( mScene );
            mScene = nullptr;
            scene::SceneManager::Get()->CollectRetiredScenes();
        }
    }
}// namespace mikoto::runtime