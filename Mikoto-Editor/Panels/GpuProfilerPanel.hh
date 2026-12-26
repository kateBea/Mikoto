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

#ifndef MIKOTO_PANELS_GPU_PROFILER_PANEL_HH
#define MIKOTO_PANELS_GPU_PROFILER_PANEL_HH

#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameDebugger.hh>
#include <Renderer/Core/GpuProfileSummary.hh>

#include <Panels/Panel.hh>

#include <Application/GpuProfileFile.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the GPU profiler is made with. */
    struct GpuProfilerPanelCreateInfo {
        EditorState *mState{};
        renderer::rhi::IGpuDevice *mGpuDevice{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /**
     * What each frame costs on the graphics card: the last frames, one frame on a time line by
     * queue, and every pass with the middle, slow and worst of many frames. A state can be
     * pinned to compare later ones with, and saved to a file.
     */
    class GpuProfilerPanel final : public Panel {
    public:
        explicit GpuProfilerPanel( const GpuProfilerPanelCreateInfo &info );

        auto OnRender( core::f32 timestep ) -> void override;

    private:
        // [Internal types]

        /** What the passes are sorted by. */
        enum class Order : core::u8 {
            eFrame,
            eName,
            eTime,
        };

        /** A pass is known by its name, group and queue. */
        struct Selection {
            eastl::string_view mName{};
            eastl::string_view mGroup{};
            renderer::GpuQueue mQueue{};

            auto operator==( const Selection & ) const -> bool = default;
        };

    private:
        // [Internal usage]
        auto Refresh() -> void;
        auto Pause() -> void;
        auto Resume() -> void;

        /** Pauses at a frame that took much longer than the others. */
        auto PauseOnSpike() -> void;

        auto DrawToolbar() -> void;
        auto DrawFrameDebuggers() -> void;
        auto DrawRestartQuestion() -> void;
        auto DrawSummary() -> void;
        auto DrawClocks() const -> void;
        auto DrawHistory() -> void;
        auto DrawTimeline() -> void;
        auto DrawPasses() -> void;
        auto DrawDetails() -> void;
        auto DrawCapabilities() const -> void;

        auto DrawGroupRow( const renderer::GpuGroupSummary &group ) -> void;
        auto DrawTimes( const renderer::GpuTiming &timing, const renderer::GpuTiming *pinned ) const -> void;

        /** Where the frames shown were taken. */
        MKT_NODISCARD auto DescribeSource() const -> GpuProfileDocument;

        /** How long the chosen view, or the whole frame, took. */
        MKT_NODISCARD auto GetMilliseconds( const renderer::GpuFrameCapture &frame ) const -> core::f64;

        /** The frames shown, newest first. */
        MKT_NODISCARD auto GetFrames() const -> eastl::vector<const renderer::GpuFrameCapture *>;

    private:
        EditorState *mEditorState{};
        renderer::rhi::IGpuDevice *mGpuDevice{};

        // What is shown. Frames are only kept here while paused or read from a file.
        GpuProfileDocument mDocument{};
        bool mIsPaused{};
        bool mWantsCounters{};
        bool mMeasuresAlone{};
        bool mPausesOnSpike{};
        core::u64 mCheckedFrame{}; /**< The newest one that PauseOnSpike has seen. */
        core::u32 mView{ renderer::GpuView::kNone };
        core::u32 mFrameCount{ 64 };

        renderer::GpuFrameCapture mFrame{};
        core::u32 mFrameAge{};
        renderer::GpuProfileSummary mSummary{};
        core::f64 mRefreshTime{};
        bool mIsOutdated{ true };

        eastl::optional<renderer::GpuProfileSummary> mPinned{};
        eastl::optional<Selection> mSelection{};
        Order mOrder{ Order::eFrame };
        bool mIsAscending{};

        // The part of the frame the time line shows, in milliseconds. Empty: all of it.
        core::f64 mTimelineBegin{};
        core::f64 mTimelineEnd{};

        // Which debuggers are installed, looked up when their menu opens.
        eastl::array<bool, static_cast<core::usize>( renderer::FrameDebuggerType::eCount )> mInstalledDebuggers{};
        renderer::FrameDebuggerType mWantedDebugger{ renderer::FrameDebuggerType::eNone };
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_GPU_PROFILER_PANEL_HH
