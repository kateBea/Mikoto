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

#ifndef MIKOTO_RENDERER_CORE_GPU_QUERY_PROFILER_HH
#define MIKOTO_RENDERER_CORE_GPU_QUERY_PROFILER_HH

#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Renderer/Rhi/GpuDevice.hh>

namespace mikoto::renderer {

    /** How long a pass took on the graphics card. */
    struct GpuPassTiming {
        eastl::string mName{};
        core::f64 mMilliseconds{};
    };

    /** The graphics card's measurements of a frame, a few frames late. */
    struct GpuQuerySnapshot {
        core::u64 mSubmission{};
        core::f64 mFrameMilliseconds{};

        rhi::QueryResult mStatistics{};

        eastl::vector<GpuPassTiming> mPasses{};

        bool mHasTiming{};
    };

    /**
     * Measures graph submissions using only the RHI. A full ring drops samples
     * instead of waiting for the GPU, including when capture has been paused.
     */
    class GpuQueryProfiler final {
    public:
        explicit GpuQueryProfiler( rhi::IGpuDevice* device );

        /**
         * Detailed per-pass/pipeline queries are optional. Whole-graph timestamps
         * remain available independently for runtime frame-budget diagnostics.
         */
        auto SetEnabled( bool enabled ) -> void;
        auto SetFrameTimingEnabled( bool enabled ) -> void;

        /** Per-pass timestamps alone, without pipeline statistics, on one frame in @p interval ( zero:
         * none ). Frames between keep the last sampled pass list in the snapshot. SetEnabled's full
         * capture still times every frame. */
        auto SetPassSampling( core::u32 interval ) -> void;

        auto EndPass( rhi::ICommandList& commands ) -> void;
        auto EndFrame( rhi::ICommandList& commands ) -> void;
        auto BeginPass( rhi::ICommandList& commands, eastl::string_view name ) -> void;
        auto BeginFrame( rhi::ICommandList& commands, rhi::FenceHandle completion ) -> void;

        /** Opens and closes the statistics range of one graphics command list of the frame. A query
         * cannot span command lists, so a frame split by async compute measures one range per list
         * and the snapshot holds their sum. Call after BeginFrame and before EndFrame. */
        auto BeginStatistics( rhi::ICommandList& commands ) -> void;
        auto EndStatistics( rhi::ICommandList& commands ) -> void;

        auto Submitted( core::u64 value ) -> void;

        MKT_NODISCARD auto IsEnabled() const -> bool;
        MKT_NODISCARD auto GetDroppedSamples() const -> core::u64;
        MKT_NODISCARD auto GetError() const -> eastl::string_view;
        MKT_NODISCARD auto GetSnapshot() const -> const GpuQuerySnapshot&;

    private:
        // [Internal types]
        struct Slot {
            core::u64 mCompletion{};
            rhi::FenceHandle mFence{};

            rhi::QueryPoolHandle mTimestamps{};
            rhi::QueryPoolHandle mStatistics{};
            eastl::vector<eastl::string> mPassNames{};

            core::u32 mStatisticsRanges{};

            bool mPending{};
            bool mPassActive{};
            bool mCaptureDetails{};
            bool mStatisticsActive{};
            bool mStatisticsOpen{};
        };

        static constexpr core::u32 kMaxPasses{ 1023 };

        // Graphics command lists a frame may span and still report statistics.
        static constexpr core::u32 kMaxStatisticsRanges{ 8 };

    private:
        // [Internal usage]
        auto Collect() -> void;
        auto InitializeSlot( Slot& slot ) -> void;

        /** Sums the slot's statistics ranges into @p result; false while any is still pending. */
        MKT_NODISCARD auto ReadStatistics( Slot& slot, rhi::QueryResult& result ) const -> bool;

        MKT_NODISCARD auto CapturesPasses() const -> bool;

    private:
        Slot* mRecording{};
        rhi::IGpuDevice* mDevice{};

        core::u64 mDropped{};

        eastl::array<Slot, 4> mSlots{};

        eastl::string mError{};
        GpuQuerySnapshot mSnapshot{};

        bool mEnabled{};
        bool mFrameTimingEnabled{ true };
        core::u32 mPassSamplingInterval{};
        core::u64 mFrameCount{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_GPU_QUERY_PROFILER_HH

