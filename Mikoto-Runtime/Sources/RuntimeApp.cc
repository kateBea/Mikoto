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

#include <atomic>
#include <chrono>
#include <csignal>
#include <thread>
#include <exception>

#include <EASTL/algorithm.h>

#include <Core/Profiler.hh>
#include <Core/Exception.hh>

#include <Platform/CoreEvents.hh>

#include <Application/RuntimeApp.hh>

#if MIKOTO_MODULE_NETWORKING
#include <Networking/NetworkService.hh>

#endif
#include <Core/TimeService.hh>

#include <Platform/Event.hh>
#include <Platform/Utility.hh>

#include <Layers/ServerLayer.hh>

#include <Audio/AudioService.hh>

#include <Logging/Logger.hh>

#include <Physics/PhysicSystem.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Rhi/Utility.hh>

#include <Scripting/ScriptingService.hh>
#include <Scripting/Game/GameFlow.hh>

namespace mikoto::runtime {
    using namespace core;
    using namespace renderer;

    // Ctrl+C, or the system asking a server to end.
    static std::atomic<bool> sStopRequested{};

    RuntimeApp::RuntimeApp( platform::IWindow* window, project::Project& project, const NetworkStart &network, const DebugStart &debug )
        : mWindow{ window },
          mProject{ &project },
          mNetwork{ network },
          mDebug{ debug } {
    }

    auto RuntimeApp::Init() -> void {
        MKT_BEGIN_PROFILER();

        const engine::EngineDescription description{
            .mEnableAllServices = true,
            .mEnableAllSubsystems = true,
            .mWindow = mWindow,
            .mEnableImGui = false,
            .mCompressTextures = mProject->GetCompressTextures()
        };

        mEngine = eastl::make_unique<engine::Engine>( description );
        mEngine->Initialize();

        InitEventCallbacks();

        if ( !mWindow ) {
            std::signal( SIGINT, []( int ) { sStopRequested = true; } );
            std::signal( SIGTERM, []( int ) { sStopRequested = true; } );
            mLayers.PushLayer<ServerLayer>( *mProject, mNetwork );
            mNextStep = std::chrono::steady_clock::now();
            return;
        }

        MKT_CORE_LOGGER_INFO( "{} runs with {}.", mProject->GetName(), renderer::rhi::GetGraphicsApiName( renderer::RenderSystem::Get()->GetActiveGraphicsApi() ) );
        mGame = mLayers.PushLayer<RuntimeLayer>( mWindow, *mProject, mNetwork, mDebug );
        platform::SetBackgroundListener( [this]( const bool isInBackground ) { SetInBackground( isInBackground ); } );
    }

    auto RuntimeApp::InitEventCallbacks() -> void {
        AddHandler<platform::WindowCloseEvent>( [this]( platform::Event& event ) {
            mState = engine::ApplicationStatus::eStopped;
            event.SetHandled( true );
            return true;
        } );

        // What is typed, for the game's interface. Everything else is read from the input system.
        const auto forward{ [this]( platform::Event& event ) {
            mLayers.OnEvent( event );
            return event.IsHandled();
        } };

        AddHandler<platform::KeyPressedEvent>( forward );
        AddHandler<platform::KeyReleasedEvent>( forward );
        AddHandler<platform::KeyCharEvent>( forward );
    }

    auto RuntimeApp::SetInBackground( const bool isInBackground ) -> void {
        if ( auto* audio{ audio::AudioService::GetPtr() }; audio && audio->GetDevice() ) {
            audio->GetDevice()->SetSuspended( isInBackground );
        }

        // Scripts hear OnApplicationPause, in which they save.
        if ( isInBackground && mGame ) {
            mGame->CancelInput();
        }

        scripting::ScriptingService::Get()->SetPaused( isInBackground );
    }

    auto RuntimeApp::Run() -> void {
        while ( IsRunning() ) {
            Update();
            MKT_PROFILE_FRAME();
        }
    }

    auto RuntimeApp::Update() -> void {
        MKT_BEGIN_PROFILER();
#if MIKOTO_MODULE_NETWORKING
        // Poll before scene/UI work, including frames when the window is minimized.
        if ( auto* network{ network::NetworkService::GetPtr() } ) {
            network->PollTasks();
        }
#endif

        core::TimeService::Get()->Tick();

        if ( mWindow ) {
            platform::PollWindowEvents();
        }
        else {
            WaitForStep();
        }

        platform::EventSystem::Get()->PollEvents();

        if ( sStopRequested ) {
            mState = engine::ApplicationStatus::eStopped;
        }

        if ( !IsRunning() ) {
            return;
        }

        if ( mGame && ( mWindow->IsMinimized() || mWindow->GetWidth() <= 0 || mWindow->GetHeight() <= 0 ) ) {
            mGame->CancelInput();
            scripting::ScriptingService::Get()->SetPaused( true );
            return;
        }

        scripting::ScriptingService::Get()->SetPaused( false );

        const core::f32 timeStep{ eastl::min( core::as<core::f32>( core::TimeService::Get()->GetTimeStep() ), 0.1f ) };
        auto* render{ renderer::RenderSystem::GetPtr() };

        render->PrepareFrame();
        mLayers.OnUpdate( timeStep );
        mEngine->Update( timeStep );

        // A script's Application.Quit closes the game after this frame.
        if ( scripting::GameFlowWorldSystem::ConsumeQuitRequest() ) {
            mState = engine::ApplicationStatus::eStopped;
        }

        render->SubmitFrame();
        render->PresentFrame();
        WriteLog();
    }

    // The editor shows these lines in its Console, which a game doesn't have.
    auto RuntimeApp::WriteLog() -> void {
        const auto* console{ engine::RuntimeConsole::GetPtr() };

        if ( !console ) {
            return;
        }

        console->ReadLogUpdates( mNextLogID, mLogEntries );

        for ( const auto& entry: mLogEntries ) {
            logging::DefaultLogger::GetPtr()->GetStdFileLog()->info( "{}", entry.mText.c_str() );
        }
    }

    auto RuntimeApp::WaitForStep() -> void {
        const std::chrono::duration<core::f64> step{ 1.0 / physics::PhysicSystem::Get()->GetFixedStepRate() };
        const auto now{ std::chrono::steady_clock::now() };
        mNextStep = eastl::max( mNextStep + std::chrono::duration_cast<std::chrono::steady_clock::duration>( step ), now );
        std::this_thread::sleep_until( mNextStep );
    }

    auto RuntimeApp::Shutdown() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mEngine ) {
            return;
        }

        mState = engine::ApplicationStatus::eStopped;
        platform::SetBackgroundListener( {} );

        // Also what was said before the first frame, when there never was one.
        WriteLog();
        mEngine->StopBackgroundWork();

        std::exception_ptr failure{};

        try {
            // Includes layers whose OnCreate failed partway through.
            mLayers.OnDestroy();
        } catch ( ... ) {
            failure = std::current_exception();
        }

        mGame = nullptr;

        if ( auto* events{ platform::EventSystem::GetPtr() } ) {
            events->UnSubscribe( this );
        }

        // Keep dependency teardown unconditional when layer cleanup fails.
        try {
            mEngine->Shutdown();
        } catch ( ... ) {
            if ( !failure ) {
                failure = std::current_exception();
            }
        }

        mEngine.reset();

        if ( failure ) {
            std::rethrow_exception( failure );
        }
    }
}// namespace mikoto::runtime
