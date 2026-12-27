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

#ifndef MIKOTO_CORE_SYSTEM_STATS_HH
#define MIKOTO_CORE_SYSTEM_STATS_HH

#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Service.hh>
#include <Core/Singleton.hh>

#include <Platform/Windows/Windows.hh>

namespace mikoto::core {

    /** The computer's main memory, in bytes. */
    struct MemoryState {
        core::u64 mTotal{};
        core::u64 mAvailable{}; /**< without pushing other programs out */
        core::u64 mShared{};    /**< Windows doesn't say */
    };

    /** Asks the system right now. Any thread. */
    MKT_NODISCARD auto GetMemoryState() -> MemoryState;

    /** Processor and memory use of the machine and of this process, sampled every so often. */
    class SystemStats final : public core::SubsystemBase, public core::Singleton<SystemStats> {
    public:
        auto Shutdown() -> void override;
        auto Initialize() -> void override;

        /**
         * Can be called by background thread every x time
         * to avoid overhead spinning cpu
         */
        auto Update( core::f32 ts ) -> void override;

        /** Tells how often we fetch system stats (in seconds) */
        auto SetUpdateFrequency( core::f32 seconds ) -> void;

        /** CPU */
        MKT_NODISCARD auto GetCpuUsage() const -> core::f64;
        MKT_NODISCARD auto GetCpuName() const -> eastl::string_view;
        MKT_NODISCARD auto GetProcessRamUsage() const -> core::f64;

        /** In bytes */
        MKT_NODISCARD auto GetSharedRam() const -> core::f64;
        MKT_NODISCARD auto GetFreeRam() const -> core::f64;
        MKT_NODISCARD auto GetTotalRam() const -> core::f64;

    private:
        core::f64 mSharedRam{ 0.0 };
        core::f64 mFreeRam{ 0.0 };
        core::f64 mTotalRam{ 0.0 };
        core::f64 mCpuUsage{ 0.0 };

        core::f64 mProcessRamUsage{ 0.0 };

        eastl::string mCpuName{};
        eastl::string mGpuName{ "Unknown GPU" };

#if defined( _WIN32 )
        ULARGE_INTEGER mLastIdleTime{};
        ULARGE_INTEGER mLastKernelTime{};
        ULARGE_INTEGER mLastUserTime{};
#endif

        core::f32 mUpdateFrequency{ 0.5f };
        core::f32 mElapsedSinceUpdate{};
    };
}// namespace mikoto::core

#endif// MIKOTO_CORE_SYSTEM_STATS_HH
