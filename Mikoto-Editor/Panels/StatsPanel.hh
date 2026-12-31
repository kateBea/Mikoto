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


#ifndef MIKOTO_PANELS_STATS_PANEL_HH
#define MIKOTO_PANELS_STATS_PANEL_HH

#include <array>

#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <Assets/ResidencySystem.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Diagnostics/FrameHistory.hh>
#include <Diagnostics/MemoryOwners.hh>

#include <Memory/MemoryProfiler.hh>

#include <Panels/Panel.hh>

#include <Renderer/Core/SceneRenderer.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Stats panel is made with. */
    struct StatsPanelCreateInfo {
        EditorState *mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /**
     * Frame times, memory, streaming and what the scene holds. The four most important numbers always show; the tabs
     * tell where they come from.
     */
    class StatsPanel final : public Panel {
    public:
        explicit StatsPanel( const StatsPanelCreateInfo &info );

        auto OnRender( float timeStep ) -> void override;

    private:
        // [Internal types]
        enum class Tab : core::u8 {
            eFrame,
            eMemory,
            eStreaming,
            eScene,
            eRecording,
            eCount,
        };

        /** One of the lines that always show: how much of something is used. */
        struct Use {
            core::cstr mNameKey{};
            eastl::string mValue{};
            eastl::string mHelp{};
            core::f32 mShare{};

            // The editor's part of it, drawn in front; zero where all of it is the editor's.
            core::f32 mOwnShare{};
            Tab mTab{};
            eastl::optional<MemoryPool> mPool{};
        };

        /** The computer and this process. */
        struct SystemNumbers {
            eastl::string mCpu{};
            eastl::string mGpu{};
            eastl::string mApi{};
            core::f64 mCpuPercent{};
            core::f64 mUptime{};

            // Memory, in bytes.
            core::u64 mTotalRam{};
            core::u64 mAvailableRam{};
            core::u64 mProcessRam{};
            core::u64 mProcessVram{};
            core::u64 mProcessSharedRam{};
            core::u64 mGpuHeap{};
            bool mHasGpuMemory{};

            // What the GPU Device still has to do.
            core::usize mSubmissions{};
            core::usize mWaitingObjects{};
            core::u32 mShaderTextures{};
            core::u32 mShaderTextureCapacity{};
        };

        /** What comes from the disk while the program runs. */
        struct StreamingNumbers {
            core::u64 mResidentCpu{};
            core::u64 mResidentGpu{};
            core::u64 mReservedCpu{};
            core::u64 mReservedGpu{};

            core::usize mQueued{};
            core::usize mLoading{};
            core::usize mEvicted{};
            bool mIsOverBudget{};

            asset::ResidencyStatistics mTextures{};
            renderer::VirtualGeometryStatistics mClusters{};
            core::u64 mRayClusterBytes{};
            core::u64 mRayClusterLimit{};
        };

        /** What the open scene is made of. */
        struct SceneNumbers {
            eastl::string mName{};
            eastl::string mState{};
            core::uint2 mResolution{};

            core::usize mActors{};
            core::usize mMeshes{};
            core::usize mLights{};
            core::usize mTexts{};
            core::usize mDecals{};
            core::usize mSpawnedDecals{}; /**< the decal pool's, spawned by scripts */
            core::usize mProbes{};
            core::usize mSavedProbes{};   /**< baked, with an up-to-date file */
            core::usize mRigidBodies{};
            core::usize mColliders{};
            core::usize mDestructibles{};
            core::usize mLoosePieces{};
            core::usize mAudioSources{};
            core::usize mPlayingAudio{};

            // The renderer's last raster frame.
            renderer::DecalDiagnostics mDecalBinning{};
            renderer::ClusterListStatistics mLightGrid{};
            renderer::SurfaceStatistics mSurfaces{};
        };

        /** How the engine's heap changes, by kind of allocation. */
        struct HeapRates {
            core::u64 mPeak{};
            core::u64 mLastAllocations{};
            core::u64 mLastBytes{};
            core::f64 mAllocationsPerSecond{};
            core::f64 mBytesPerSecond{};
        };

        static constexpr core::usize kPageSize{ 512 };

    private:
        // [Internal usage]

        // Reading.
        auto CaptureFrameTimings() -> void;
        auto Capture() -> void;
        auto CaptureSystem() -> void;
        auto CaptureStreaming() -> void;
        auto CaptureScene() -> void;
        auto CaptureMemory() -> void;
        auto Reset() -> void;

        // The parts that always show.
        auto DrawOverview() -> void;
        auto DrawUse( const Use &use, core::f32 nameWidth, core::f32 valueWidth ) -> void;
        MKT_NODISCARD auto GetUses() const -> eastl::array<Use, 4>;
        auto DrawTabs() -> void;
        auto DrawOptions() -> void;

        // Tabs.
        auto DrawFrame() -> void;
        auto DrawFrameLimit() -> void;
        auto DrawFrameHistory() -> void;
        auto DrawFrameBudget( core::f64 budget ) -> void;
        auto DrawPointedFrame() -> void;
        auto DrawFrameLegend( core::f32 left ) -> void;
        auto DrawFrameTimes() -> void;
        auto DrawRendererNumbers() -> void;
        auto DrawSystem() -> void;
        auto DrawStreaming() -> void;
        auto DrawScene() -> void;

        // Memory ( StatsPanelMemory.cc ).
        auto DrawMemory() -> void;
        auto DrawMemoryPool() -> void;
        auto DrawMemoryBar() -> void;
        auto DrawOwners( core::f32 height ) -> void;
        auto DrawOwner( const MemoryOwner &owner, core::u64 largest, bool isPart ) -> void;
        auto DrawOwnerDetails() -> void;
        auto DrawMemoryActions() -> void;
        auto DrawMemoryNumbers() -> void;
        auto SelectOwner( const eastl::string &name ) -> void;
        auto ToggleRecording() -> void;
        auto ExportSnapshot() -> void;
        auto ExportRecording() -> void;

        // The recorded allocations ( StatsPanelRecording.cc ).
        auto DrawRecording() -> void;
        auto DrawRecordingNumbers() -> void;
        auto DrawRecordingHistory() -> void;
        auto DrawLiveAllocations() -> void;
        auto DrawAllocationEvents() -> void;
        auto DrawScopes() -> void;
        auto DrawHeapKind() -> void;
        auto DrawHeapNumbers() -> void;
        auto DrawHeapSizes() -> void;
        MKT_NODISCARD auto GetCategoryName( core::u32 category ) const -> core::cstr;

    private:
        EditorState *mState{};

        // Frame times.
        FrameHistory mHistory{};
        FrameHistory mCpuHistory{};
        FrameHistory mGpuHistory{};
        FrameSummary mFrames{};
        FrameSummary mCpuFrames{};
        FrameSummary mGpuFrames{};
        core::usize mBudget{ 1 }; /**< a place in the list of frame rates */
        core::f64 mPlotScale{ 1.0 }; /**< how much higher than usual the history of frames is */

        // The view and frame last read.
        core::u32 mTimedView{};
        core::u64 mTimedFrame{};
        core::f64 mLastGpuSampleTime{};

        // When to read again, in seconds.
        core::f32 mElapsed{};
        core::f32 mInterval{ 0.5f };
        bool mIsPaused{};
        bool mIsCaptured{};

        SystemNumbers mSystem{};
        StreamingNumbers mStreaming{};
        SceneNumbers mScene{};

        // What shows.
        Tab mTab{};
        MemoryPool mPool{ MemoryPool::eMain };
        eastl::string mComparedSince{}; /**< a time of day */
        ImGuiTextFilter mOwnerSearch{};
        eastl::string mSelectedOwner{};
        eastl::vector<MemoryBlock> mLargestBlocks{};

        // Memory.
        MemoryOwners mOwners{};
        memory::MemorySnapshot mMemory{};
        memory::MemorySnapshot mMemoryBaseline{};
        std::array<HeapRates, memory::kAllocationKindCount> mHeapRates{};
        core::f64 mHeapTime{};
        core::usize mHeapKind{};
        bool mHasMemoryError{};

        // The recording.
        memory::MemoryCaptureStatistics mRecording{};
        eastl::vector<memory::MemoryAllocation> mLiveAllocations{};
        eastl::vector<memory::MemoryAllocationEvent> mEvents{};
        eastl::vector<memory::MemoryScopeRecord> mScopes{};
        eastl::vector<memory::MemorySample> mSamples{};
        ImGuiTextFilter mScopeSearch{};
        core::usize mLiveOffset{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_STATS_PANEL_HH
