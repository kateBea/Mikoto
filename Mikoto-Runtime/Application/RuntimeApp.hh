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

#ifndef MIKOTO_RUNTIME_APPLICATION_HH
#define MIKOTO_RUNTIME_APPLICATION_HH

#include <chrono>

#include <EASTL/vector.h>
#include <EASTL/unique_ptr.h>

#include <Core/Types.hh>

#include <Engine/Engine.hh>
#include <Engine/Application.hh>
#include <Engine/RuntimeConsole.hh>

#include <Platform/EventSystem.hh>

#include <Layers/RuntimeLayer.hh>

namespace mikoto::runtime {

    /**
     * Standalone player application without editor UI.
     * Borrows the window and project; both must outlive this application.
     * Owns the engine and game layer. Shutdown releases the game layer while
     * engine services are still alive and also handles a partially completed Init.
     */
    class RuntimeApp final : public engine::Application, public platform::Subscriber {
    public:
        /** Without a window it is a dedicated server. */
        RuntimeApp( platform::IWindow* window, project::Project& project, const NetworkStart &network, const DebugStart &debug );

        auto Run() -> void override;
        auto Init() -> void override;
        auto Update() -> void override;
        auto Shutdown() -> void override;

    private:
        // [Internal usage]
        auto InitEventCallbacks() -> void;

        /** A phone shows something else, or the game again. */
        auto SetInBackground( bool isInBackground ) -> void;

        /** Waits for the server's next step: nothing else slows it down. */
        auto WaitForStep() -> void;

        /** Adds what the engine and the scripts have said since the last call to this run's file in Logs. */
        auto WriteLog() -> void;

    private:
        platform::IWindow* mWindow{};
        project::Project* mProject{};
        NetworkStart mNetwork{};
        DebugStart mDebug{};
        eastl::unique_ptr<engine::Engine> mEngine{};
        RuntimeLayer* mGame{};
        std::chrono::steady_clock::time_point mNextStep{};

        // What of the log is written.
        core::u64 mNextLogID{};
        eastl::vector<engine::ConsoleLogEntry> mLogEntries{};
    };
}// namespace mikoto::runtime

#endif// MIKOTO_RUNTIME_APPLICATION_HH
