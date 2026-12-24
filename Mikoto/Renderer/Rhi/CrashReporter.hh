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

#ifndef MIKOTO_RENDERER_RHI_CRASH_REPORTER_HH
#define MIKOTO_RENDERER_RHI_CRASH_REPORTER_HH

#include <atomic>
#include <mutex>
#include <source_location>

#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>

#include <Renderer/Rhi/AftermathTracker.hh>
#include <Renderer/Rhi/CrashDiagnostics.hh>
#include <Renderer/Rhi/CrashLog.hh>

namespace mikoto::renderer::rhi {

    /**
     * A device's crash diagnostics. The backend records the labels in the log, calls Report when an
     * API call says the device is lost, and fills in what only its API knows.
     */
    class CrashReporter final : public ICrashDiagnostics {
    public:
        /** Adds the backend's part. Files of its own start with @p stem, as the report does. */
        using CollectFunction = eastl::function<void( CrashLog::ReportInfo& info, eastl::string_view stem )>;

    public:
        explicit CrashReporter( GraphicsAPI api, CrashDiagnosticsLevel level );

        DISABLE_COPY_AND_MOVE_FOR( CrashReporter );

        /** Before the device is created. */
        auto Start() -> void;

        auto RegisterShader( eastl::span<const core::ubyte> binary, eastl::string_view name ) -> void override;
        auto SetReportSection( eastl::string_view name, CrashReportSection section ) -> void override;
        auto RemoveReportSection( eastl::string_view name ) -> void override;

        /**
         * Writes the report the first time, and never again: several queues can see one crash.
         * Never throws, so that the caller's own error stays the one the application sees.
         */
        auto Report( eastl::string_view operation, const std::source_location& location, const CollectFunction& collect ) noexcept -> void;

        /** Before the native device goes away: another thread may still be writing. */
        auto WaitForReport() -> void;

        MKT_NODISCARD auto IsEnabled() const -> bool;
        MKT_NODISCARD auto IsDeviceLost() const noexcept -> bool;

        MKT_NODISCARD auto GetLog() -> CrashLog&;
        MKT_NODISCARD auto GetAftermath() -> AftermathTracker&;

        MKT_NODISCARD auto GetSummary() const -> eastl::optional<CrashSummary> override;
        MKT_NODISCARD auto GetReportDirectory() const -> filesystem::Path override;

    private:
        GraphicsAPI mApi{ GraphicsAPI::eInvalid };
        CrashDiagnosticsLevel mLevel{ CrashDiagnosticsLevel::eOff };

        CrashLog mLog{};
        AftermathTracker mAftermath;

        std::atomic_bool mDeviceLost{};
        mutable std::mutex mReportMutex{};
        eastl::optional<CrashSummary> mSummary{};
    };

    /** The labels of one command list recording, as markers for the GPU. */
    class CrashLabels final {
    public:
        /** Opens a label. @returns The marker to record, or kNoMarker when diagnostics are off. */
        auto Begin( CrashReporter& reporter, eastl::string_view name ) -> CrashLog::Marker;

        /** Closes the innermost one. */
        auto End() -> CrashLog::Marker;

        auto Clear() -> void;

        MKT_NODISCARD auto GetMarkers() const -> eastl::span<const CrashLog::Marker>;

    private:
        eastl::vector<CrashLog::Marker> mOpen{};
        eastl::vector<CrashLog::Marker> mMarkers{};
    };
}// namespace mikoto::renderer::rhi

#endif// MIKOTO_RENDERER_RHI_CRASH_REPORTER_HH
