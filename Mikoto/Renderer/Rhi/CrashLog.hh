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

#ifndef MIKOTO_RENDERER_RHI_CRASH_LOG_HH
#define MIKOTO_RENDERER_RHI_CRASH_LOG_HH

#include <filesystem>
#include <mutex>
#include <source_location>

#include <EASTL/deque.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/CrashDiagnostics.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer::rhi {

    /**
     * The part of crash diagnostics every backend shares: which passes were submitted to which
     * queue, the sections modules add, and the report file.
     *
     * A label's begin and end are each a marker. Backends hand the marker to the GPU, which tells
     * them after a crash the last one it reached.
     */
    class CrashLog final {
    public:
        /** A label's serial number; kEndBit is set on its end. */
        using Marker = core::u64;

        static constexpr Marker kNoMarker{ 0 };
        static constexpr Marker kEndBit{ Marker{ 1 } << 63 };

        /** The furthest markers a queue reached; kNoMarker when the backend cannot tell. */
        struct QueueProgress {
            QueueType mQueue{ QueueType::eInvalid };
            Marker mStarted{ kNoMarker };
            Marker mFinished{ kNoMarker };
        };

        /** What is known about a crash when the report is written. */
        struct ReportInfo {
            eastl::string_view mApi{};
            eastl::string_view mGpu{};
            eastl::string_view mDriver{};

            eastl::string_view mOperation{};
            std::source_location mLocation{};

            /** One line, and the backend's own details below the passes. */
            eastl::string mFault{};
            eastl::string mDetails{};

            /** The pass a backend names itself, instead of from mProgress. */
            eastl::string mPass{};
            eastl::vector<QueueProgress> mProgress{};

            // From a crash dump.
            eastl::string mShader{};
            std::filesystem::path mDump{};
        };

    public:
        MKT_NODISCARD auto AddMarker( eastl::string_view name ) -> Marker;

        /** Remembers @p markers as the next work of @p queue. */
        auto Submit( QueueType queue, eastl::span<const Marker> markers ) -> void;

        auto SetSection( eastl::string_view name, CrashReportSection section ) -> void;
        auto RemoveSection( eastl::string_view name ) -> void;

        /** Writes "<stem>.txt" and returns what it says in short. */
        MKT_NODISCARD auto WriteReport( const ReportInfo& info, eastl::string_view stem ) -> CrashSummary;

        MKT_NODISCARD auto GetMarkerName( Marker marker ) const -> eastl::string;

        /** A new name for the files of one crash, sorted by time. */
        MKT_NODISCARD static auto MakeStem() -> eastl::string;

        /** The per-user folder; created when missing, or one in the temporary folder. */
        MKT_NODISCARD static auto GetDirectory() -> std::filesystem::path;

    private:
        // [Internal types]
        struct Label {
            Marker mMarker{ kNoMarker };
            eastl::string mName{};
        };

        enum struct PassState : core::u8 {
            eSubmitted,
            eFinished,
            eRunning,
            eWaiting
        };

        struct Pass {
            Marker mMarker{ kNoMarker };
            core::u32 mDepth{};
            PassState mState{ PassState::eSubmitted };
        };

    private:
        // [Internal constants]

        // Enough for several frames, so that names outlive the frames the GPU can be behind.
        static constexpr core::usize kLabelCount{ 8192 };
        static constexpr core::usize kHistoryLength{ 512 };

        // Passes printed around the one that stopped.
        static constexpr core::usize kPassesBefore{ 12 };
        static constexpr core::usize kPassesAfter{ 6 };

    private:
        // [Internal usage]
        MKT_NODISCARD static auto GetQueueName( QueueType queue ) -> eastl::string_view;
        MKT_NODISCARD static auto GetStateName( PassState state ) -> eastl::string_view;

        MKT_NODISCARD auto GetPasses( QueueType queue, const QueueProgress& progress ) const -> eastl::vector<Pass>;
        MKT_NODISCARD auto DescribeQueue( QueueType queue, const QueueProgress& progress, eastl::string& stoppedAt ) const -> eastl::string;

    private:
        mutable std::mutex mMutex{};

        Marker mNextMarker{ kNoMarker + 1 };
        eastl::vector<Label> mLabels{};

        ankerl::unordered_dense::map<QueueType, eastl::deque<Marker>> mHistory{};
        ankerl::unordered_dense::map<eastl::string, CrashReportSection> mSections{};
    };
}// namespace mikoto::renderer::rhi

#endif// MIKOTO_RENDERER_RHI_CRASH_LOG_HH
