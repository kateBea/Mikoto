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

#ifndef MIKOTO_RENDERER_CORE_GPU_PROFILER_HH
#define MIKOTO_RENDERER_CORE_GPU_PROFILER_HH

#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/GpuDevice.hh>

namespace mikoto::renderer {

    /** The queues whose work is timed. */
    enum class GpuQueue : core::u8 {
        eGraphics,
        eCompute,
        eCount
    };

    inline constexpr core::usize kGpuQueueCount{ static_cast<core::usize>( GpuQueue::eCount ) };

    /** What can be measured beyond the frame and its views. */
    enum class GpuDetail : core::u8 {
        ePasses,   /**< Each pass and its parts. */
        eCounters, /**< What the pipeline counted in each pass. Asks for the passes too. */
        eAlone,    /**< Each pass waits until all work before it is done, and nothing runs beside it. The frame takes longer. */
        eCount
    };

    /** A part of the frame that was recorded on its own: a view, the world, the interface, presenting. */
    struct GpuView {
        static constexpr core::u32 kNone{ ~core::u32{} };

        core::u32 mID{ kNone };
        eastl::string_view mName{};

        core::f64 mBegin{};
        core::f64 mMilliseconds{};
    };

    /** A named range of GPU work: a pass, or a part of one. */
    struct GpuScope {
        static constexpr core::u32 kNoParent{ ~core::u32{} };

        eastl::string_view mName{};
        eastl::string_view mGroup{}; /**< The step of the pipeline, for example "Shadows". */

        core::u32 mView{};              /**< GpuView::mID. */
        core::u32 mParent{ kNoParent }; /**< Index of the scope it lies in. */
        GpuQueue mQueue{ GpuQueue::eGraphics };

        core::f64 mBegin{}; /**< Milliseconds since the frame's first timestamp, on any queue. */
        core::f64 mMilliseconds{};
        core::f64 mSelf{};   /**< Without the scopes inside. */
        core::f64 mShared{}; /**< While the other queue worked too. */

        core::uint2 mSize{}; /**< Of the largest texture a pass writes; zero for one that writes none. */
        rhi::CommandListStatistics mCommands{};
    };

    /** A time in which the graphics queue had nothing to do although the frame wasn't over. */
    struct GpuWait {
        core::f64 mBegin{};
        core::f64 mMilliseconds{};
        core::u32 mFor{ GpuScope::kNoParent }; /**< The compute scope that ended as the wait did, by index. */
    };

    using GpuCounters = eastl::array<core::u64, static_cast<core::usize>( rhi::PipelineStatistic::eCount )>;

    /** One frame as the graphics card ran it. Names stay valid for the whole run of the program. */
    struct GpuFrameCapture {
        core::u64 mFrame{};
        core::f64 mMilliseconds{}; /**< From the first timestamp to the last. */

        eastl::array<core::f64, kGpuQueueCount> mBusy{}; /**< Time with work, by queue. */
        core::f64 mOverlap{};                            /**< Time both queues had work. */
        core::f64 mWaiting{};                            /**< Sum of the waits. */

        eastl::vector<GpuView> mViews{};
        eastl::vector<GpuScope> mScopes{};

        eastl::vector<GpuCounters> mCounters{}; /**< By scope; empty when they weren't asked for. */
        core::u64 mCounterMask{};               /**< The PipelineStatistic bits the device has. */

        eastl::vector<GpuWait> mWaits{};
        rhi::GpuClocks mClocks{}; /**< Read a few times a second. */

        bool mHasPasses{};
        bool mIsAlone{}; /**< Taken with GpuDetail::eAlone. */

        MKT_NODISCARD auto FindView( core::u32 id ) const -> const GpuView *;
    };

    /**
     * Measures what a frame costs on the graphics card.
     *
     * One per render context. Everything that records work in a frame writes into the same
     * capture, on every queue, so the parts lie on one time line. Results come as many frames
     * late as the context keeps in flight; nothing ever waits for them.
     *
     * The views are always timed. Passes and counters only while somebody asks: Request holds
     * for a few frames, so whoever shows them asks each time it draws.
     */
    class GpuProfiler final {
    public:
        /** How many captures are kept. */
        static constexpr core::u32 kHistoryFrames{ 300 };

        explicit GpuProfiler( rhi::IGpuDevice &device, core::u32 framesInFlight );

        // By the render context.

        /**
         * @param frame Counts up. The one as many before as the context keeps in flight has to be done.
         */
        auto BeginFrame( core::u64 frame ) -> void;
        auto EndFrame() -> void;

        // By whoever records work. On one thread, between BeginFrame and EndFrame.

        /** Names a view. Its number stays the same from frame to frame. */
        MKT_NODISCARD auto AddView( eastl::string_view name ) -> core::u32;

        auto EndView( rhi::ICommandList &commands ) -> void;
        auto BeginView( rhi::ICommandList &commands, core::u32 view ) -> void;

        /**
         * A pass, or a part of the open one. Every Begin needs its End, on the same command list.
         * @param size GpuScope::mSize.
         */
        auto EndScope( rhi::ICommandList &commands, const rhi::CommandListStatistics &work = {} ) -> void;
        auto BeginScope( rhi::ICommandList &commands, eastl::string_view name, eastl::string_view group = {}, const core::uint2 &size = {} ) -> void;

        // By whoever shows them.

        auto Request( GpuDetail detail ) -> void;

        MKT_NODISCARD auto IsSupported() const -> bool;

        /** Whether the frame being recorded times its passes. */
        MKT_NODISCARD auto IsMeasuringPasses() const -> bool;

        /** Whether the frame being recorded keeps its passes apart ( GpuDetail::eAlone ). */
        MKT_NODISCARD auto IsMeasuringAlone() const -> bool;

        MKT_NODISCARD auto GetCaptureCount() const -> core::u32;

        /** A capture by its age: zero is the newest. */
        MKT_NODISCARD auto GetCapture( core::u32 age = 0 ) const -> const GpuFrameCapture &;

        MKT_NODISCARD auto GetViewName( core::u32 view ) const -> eastl::string_view;

        /** Time of a view in the newest capture; zero when it wasn't drawn. */
        MKT_NODISCARD auto GetViewMilliseconds( core::u32 view ) const -> core::f64;

    private:
        // [Internal types]
        static constexpr core::u32 kNothing{ ~core::u32{} };

        struct QueueStamps {
            rhi::QueryPoolHandle mPool{};
            core::u32 mUsed{};
        };

        struct ViewRecord {
            core::u32 mView{};
            core::u32 mBegin{ kNothing };
            core::u32 mEnd{ kNothing };
        };

        struct ScopeRecord {
            eastl::string_view mName{};
            eastl::string_view mGroup{};
            core::u32 mView{};
            core::u32 mParent{ GpuScope::kNoParent };
            GpuQueue mQueue{ GpuQueue::eGraphics };
            core::u32 mBegin{ kNothing };
            core::u32 mEnd{ kNothing };
            core::u32 mCounters{ kNothing };
            core::uint2 mSize{};
            rhi::CommandListStatistics mCommands{};
        };

        /** What was recorded for a frame, until the graphics card is done with it. */
        struct Slot {
            core::u64 mFrame{};
            eastl::array<QueueStamps, kGpuQueueCount> mStamps{};
            QueueStamps mCounters{};

            eastl::vector<ViewRecord> mViews{};
            eastl::vector<ScopeRecord> mScopes{};

            bool mHasPasses{};
            bool mHasCounters{};
            bool mIsAlone{};
            bool mIsSubmitted{};
        };

    private:
        // [Internal usage]
        auto Collect( Slot &slot ) -> void;
        auto ReadCounters( const Slot &slot, GpuFrameCapture &capture ) const -> void;

        MKT_NODISCARD auto IsRequested( GpuDetail detail ) const -> bool;
        MKT_NODISCARD auto Stamp( rhi::ICommandList &commands ) -> core::u32;
        MKT_NODISCARD auto TakeQuery( QueueStamps &stamps, const rhi::QueryPoolDescription &description ) const -> core::u32;

        /** The moments of a queue's timestamps in milliseconds; false while they aren't there. */
        MKT_NODISCARD auto ReadStamps( const Slot &slot, GpuQueue queue, eastl::vector<core::f64> &moments ) const -> bool;

    private:
        rhi::IGpuDevice *mDevice{};
        bool mIsSupported{};

        core::u64 mFrame{};
        Slot *mRecording{};
        eastl::vector<Slot> mSlots{};

        core::u32 mOpenView{ kNothing };
        eastl::fixed_vector<core::u32, 8> mOpenScopes{};
        eastl::vector<eastl::string_view> mViewNames{};

        eastl::array<core::u64, static_cast<core::usize>( GpuDetail::eCount )> mRequestedUntil{};
        rhi::GpuClocks mClocks{};

        core::u64 mCaptureCount{};
        eastl::vector<GpuFrameCapture> mCaptures{};
    };

    /** Keeps a name for the whole run of the program, so captures can refer to it. */
    MKT_NODISCARD auto KeepGpuName( eastl::string_view name ) -> eastl::string_view;

    /** Works out what depends on the whole frame: busy times, overlaps, waits, and the time without inner scopes. */
    auto CompleteGpuCapture( GpuFrameCapture &capture ) -> void;

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_GPU_PROFILER_HH
