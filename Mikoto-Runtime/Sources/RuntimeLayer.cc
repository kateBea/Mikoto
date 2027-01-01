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

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Gui/CanvasInput.hh>

#include <Scene/GameView.hh>
#include <Scene/SceneManager.hh>
#include <Scene/World.hh>

#include <Scripting/ScriptingService.hh>
#include <Scripting/Game/GameFlow.hh>
#include <Scripting/Game/GameRecorder.hh>
#include <Scripting/Game/GameRendering.hh>
#include <Scripting/Game/GameSaves.hh>
#include <Scripting/Game/GameControls.hh>
#include <Scripting/Game/GameSettings.hh>
#include <Scripting/Game/GameTouch.hh>

#include <Ui/RmlUiService.hh>
#include <Ui/UiPanels.hh>

#include <Layers/RuntimeLayer.hh>

namespace mikoto::runtime {
    using namespace core;
    using namespace scene;
    using namespace renderer;
    using namespace renderer::rhi;

    RuntimeLayer::RuntimeLayer( platform::IWindow* window, project::Project& project, const NetworkStart &network, const DebugStart &debug )
        : mName{ "Game" },
          mWindow{ window },
          mProject{ &project },
          mNetwork{ network },
          mDebug{ debug } {
    }

    auto RuntimeLayer::OnCreate() -> void {
        MKT_BEGIN_PROFILER();

        mScene = LoadFirstScene( *mProject );

        // The player's saved settings: the window and VSync now, quality below.
        scripting::GameControls::Begin();
        scripting::GameSettings::SetProject( mProject->GetSceneRendererSettings() );
        scripting::GameSettings::Load();
        scripting::GameRendering::SetProject( mProject->GetSceneRendererSettings() );
        scripting::GameSettings::SetWindow( mWindow );

        mRenderer = ISceneRenderer::Create()
            .SetName( "Game view" )
            .SetDevice( renderer::RenderSystem::Get()->GetGpuDevice() )
            .SetQuality( mProject->GetSceneRendererSettings().mQuality )
            .Build();
        ApplyRendererSettings();
        mRenderer->Initialize();

        // Resolve the initial world transforms and camera before simulation starts.
        mScene->Update( 0.0f );
        UpdateCamera();
        mScene->SetState( scene::WorldState::ePlaying );
        StartNetwork( *mScene, mNetwork );
        mWindow->SetTitle( mProject->GetName() );
    }

    auto RuntimeLayer::ApplyRendererSettings() -> void {
        auto settings{ mProject->GetSceneRendererSettings() };
        scripting::GameSettings::ApplyTo( settings );
        scripting::GameRendering::ApplyTo( settings );

        // Last, and only when asked for: a game can have the overlay in a menu of its own.
        if ( mDebug.mShowsPerformance ) {
            settings.mView.mGpuOverlay = GpuOverlayDetail::eGroups;
        }

        settings.mView.mFinalImage = mDebug.mView.value_or( settings.mView.mFinalImage );

        // Scripts can show other outputs too. Once a game has, it stays able to, instead of building its graph anew each time.
        if ( settings.mView.mFinalImage != FinalImageType::eTonemap_Output ) {
            mRenderer->SetFlags( mRenderer->GetFlags() | SceneRendererFlagsBits::EnableDebugInfo );
        }

        mRenderer->ApplySettings( settings );
        mSettingsRevision = scripting::GameSettings::GetRevision() + scripting::GameRendering::GetRevision();
    }

    auto RuntimeLayer::UpdateCamera() -> void {
        MKT_BEGIN_PROFILER();

        if ( !scene::UpdateGameView( *mScene, { core::as<core::f32>( mWindow->GetWidth() ), core::as<core::f32>( mWindow->GetHeight() ) }, mCamera ) ) {
            MKT_THROW_RUNTIME_ERROR( "No active Main Camera in the game scene." );
        }
    }

    auto RuntimeLayer::OnUpdate( float timeStep ) -> void {
        MKT_BEGIN_PROFILER();

        auto* input{ platform::InputSystem::GetPtr() };
        const auto mouse{ input->GetMousePos() };
        const bool down{ input->IsMouseKeyPressed( platform::MouseButton::Mouse_Button_Left ) };
        auto& cursor{ scripting::ScriptingService::Get()->GetCursor() };

        const platform::WindowArea area{
            .mSize = { mWindow->GetWidth(), mWindow->GetHeight() },
        };

        cursor.Update( *mWindow, area, true );

        // A locked cursor stays in the middle, whatever its movement adds up to.
        const core::float2 uv{ cursor.IsLocked() ? core::float2{ 0.5f } : core::float2{
            core::as<core::f32>( mouse.first ) / eastl::max( mWindow->GetWidth(), 1 ),
            core::as<core::f32>( mouse.second ) / eastl::max( mWindow->GetHeight(), 1 )
        } };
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
        scripting::ScriptingService::Get()->SetGameView( uv, { core::as<core::f32>( mWindow->GetWidth() ), core::as<core::f32>( mWindow->GetHeight() ) } );

        renderer::UpdateCanvasInput( *mScene, mCamera, uv, down, down && !mPointerDown && !scripting::GameControls::IsRebinding(), !down && mPointerDown, inside && !ui.mPointer );
        scripting::UpdateGameTouch( *mScene, mCamera, {
            .mSize = { core::as<core::f32>( mWindow->GetWidth() ), core::as<core::f32>( mWindow->GetHeight() ) },
            .mPointer = uv,
            .mIsPointerDown = down,
            .mIsPointerNew = down && !mPointerDown && inside && !ui.mPointer,
        } );
        mPointerDown = down;
        // Keys and the gamepad navigate the canvases from the game itself ( scripting::GameUiInput ).

        // Camera-relative rendering: keep the origin near last frame's camera; the
        // update republishes every transform relative to it before the camera is read again.
        ( void )mScene->FollowOrigin( mScene->GetOrigin() + core::double3{ mCamera.GetPosition() } );

        mScene->Update( timeStep );
        UpdateCamera();

        // Lay out the game UI with what this frame's scripts set, before the view draws it.
        ui::RmlUiService::Get()->UpdateInterfaces();

        // Render from the pose produced by this frame's scripts and physics.
        scripting::GameSaves::CapturePicture( *mRenderer );
        mRenderer->PrepareView( { .mWorld = mScene, .mCamera = &mCamera, .mUiTarget = ui::kScreenTarget } );
        mRenderer->Render();
        renderer::RenderSystem::Get()->SetPresentTarget( mRenderer->GetFinalImage() );
        scripting::GameRecorder::Submit( mRenderer->GetFinalImage() );

        // A settings menu's changes reach the renderer the frame after.
        if ( mSettingsRevision != scripting::GameSettings::GetRevision() + scripting::GameRendering::GetRevision() ) {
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

        scripting::CancelGameTouch();
        mPointerDown = false;
    }

    auto RuntimeLayer::OnDestroy() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mScene && !mRenderer ) {
            return;
        }

        CancelInput();
        scripting::ScriptingService::Get()->GetCursor().End( *mWindow );
        platform::InputSystem::Get()->StopRumble();
        scripting::GameRecorder::Stop();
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