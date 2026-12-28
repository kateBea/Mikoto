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

#ifndef MIKOTO_ENGINE_ENGINE_HH
#define MIKOTO_ENGINE_ENGINE_HH

#include <atomic>
#include <exception>
#include <thread>

#include <EASTL/functional.h>
#include <EASTL/string_view.h>

#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Engine/ServiceDependencies.hh>
#include <Core/Singleton.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#if MIKOTO_MODULE_TEXT
#include <Text/LocalizationService.hh>
#endif
#include <Engine/ServiceSchedule.hh>

namespace mikoto::platform {
    class IWindow;
}

namespace mikoto::engine {

    /** How far Initialize has come: services started out of the total, and the one starting. */
    struct EngineProgress {
        core::usize mStarted{};
        core::usize mTotal{};
        eastl::string_view mService{}; /**< its class name without namespaces; empty before the first */
    };

    /** Which parts of the engine to start, and with what. */
    struct EngineDescription {
        bool mEnableAllServices{ false };
        bool mEnableAllSubsystems{ false };

        /** None for a dedicated server: the same services run, without a graphics card, speakers or input. */
        platform::IWindow* mWindow{ nullptr };

        /** Whether to start the interface service, which draws an editor's panels, and its files. */
        bool mEnableImGui{ true };
        filesystem::Path mInterfaceFonts{};  /**< ImGuiServiceDescription::mFontDirectory */
        filesystem::Path mInterfaceLayout{}; /**< ImGuiServiceDescription::mLayoutFile */

        bool mCompressTextures{ false };
        core::u32 mTextureCompressionWorkerCount{};

#if MIKOTO_MODULE_TEXT
        text::ISOLanguage mIsoLanguage{ text::ISOLanguage::EN_US };
#endif

        /** Called on the calling thread while Initialize runs ( a splash window's progress ). */
        eastl::function<void( const EngineProgress& )> mProgress{};
    };

    /**
     * Starts the engine's services in the order they depend on each other, updates them each frame and shuts them
     * down in reverse.
     */
    class Engine final : public core::Singleton<Engine> {
    public:
        explicit Engine( const EngineDescription& config );

        auto Initialize() -> void;

        /** Stops asynchronous producers and waits for outstanding jobs.
         *
         * Call on the owning thread before destroying application layers. Disables
         * engine updates, but retains service objects for dependent cleanup. Repeated
         * calls do not shut services down again; they still join outstanding jobs.
         * Service shutdown failures are retained and reported by Shutdown after cleanup.
         */
        auto StopBackgroundWork() -> void;

        /** Stops background work and destroys services in dependency order.
         *
         * Call on the owning thread after releasing application resources. Calls
         * StopBackgroundWork internally, so engine-only shutdown is also supported.
         * Reports service shutdown failures after releasing all service objects.
         */
        auto Shutdown() -> void;

        auto Update( float timeStep ) -> void;

        /** Join jobs before destroying layers/clients captured by background work. */
        auto WaitForBackgroundTasks() -> void;

    private:
        // [Internal types]
        struct ServiceNode {
            std::type_index mType{ typeid( void ) };

            core::SubsystemBase* mSubsystem{};
            eastl::unique_ptr<core::ServiceBase> mService{};
            eastl::string mMemoryOwner{}; /**< what it allocates counts to this, unless it names something closer */

            // Service dependencies
            eastl::vector<std::type_index> mUpdateAfter{};
            eastl::vector<std::type_index> mInitialization{};

            // Cleared when Shutdown is attempted; ownership lasts until the
            // dependency-ordered destruction pass, including on shutdown failure.
            bool mStarted{ false };
            bool mRunsOnMainThread{ false };
        };

        static constexpr core::usize kNoService{ ~core::usize{} };

    private:
        // [Internal usage]
        template<ServiceType Type, typename... Args>
            requires std::constructible_from<Type, Args...>
        auto PushService( bool mainThread, Args&&... args ) -> Type*;

        auto BuildSchedules() -> void;

        auto ShutdownService( core::usize index ) -> void;
        auto InitializeService( core::usize index ) -> void;

        /** Reports mProgress; called on the owning thread while services start. */
        auto ReportProgress() const -> void;

        auto CheckOwnerThread() const -> void;

        auto ClearServices() -> void;

    private:
        // Stable registration indices keep task callbacks independent of map
        // iteration/rehashing. Type lookup is only needed while building graphs.
        eastl::vector<ServiceNode> mNodes{};
        ankerl::unordered_dense::map<std::type_index, core::usize> mNodeIndices{};

        eastl::vector<std::exception_ptr> mShutdownErrors{};

        ServiceSchedule mInitialization{};
        ServiceSchedule mExecution{};
        ServiceSchedule mShutdown{};

        // Destroy the executor before the services captured by background work.
        tf::Executor mExecutor{};
        std::thread::id mOwnerThread{};

        // Startup progress: workers write, the owning thread reads.
        eastl::function<void( const EngineProgress& )> mProgress{};
        std::atomic<core::usize> mStartedServices{};
        std::atomic<core::usize> mStartingService{ kNoService };

        core::f32 mTimeStep{};

#if MIKOTO_MODULE_TEXT
        text::ISOLanguage mIsoLanguage{ text::ISOLanguage::EN_US };
#endif

        bool mInitialized{ false };
        bool mEnableAllServices{ false };
        bool mEnableAllSubsystems{ false };

        bool mEnableImGui{ true };
        filesystem::Path mInterfaceFonts{};
        filesystem::Path mInterfaceLayout{};

        bool mCompressTextures{ false };
        core::u32 mTextureCompressionWorkerCount{};

        platform::IWindow* mWindow{};
    };
}// namespace mikoto::engine
#include <Engine/Engine.inl>

#endif// MIKOTO_ENGINE_ENGINE_HH
