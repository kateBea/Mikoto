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

#include <EASTL/memory.h>
#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Diagnostics/FrameHistory.hh>
#include <Memory/MemoryProfiler.hh>

#include <Panels/Panel.hh>

#include <Renderer/ForwardRenderer/Passes/ClusterLists.hh>
#include <Renderer/ForwardRenderer/Passes/DecalModule.hh>
#include <Renderer/ForwardRenderer/Passes/SurfaceModule.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Stats panel is made with. */
    struct StatsPanelCreateInfo {
        EditorState *mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** Frame times, memory and what the scene holds. */
    class StatsPanel final : public Panel {
    public:
        explicit StatsPanel( const StatsPanelCreateInfo &info );

        auto OnRender( float timeStep ) -> void override;

    private:
        // [Internal types]
        struct Snapshot {
            eastl::string cpu, gpu, api, scene, sceneState;
            double processVram{};
            double processSharedGpuRam{};
            double streamingCpu{};
            double streamingGpu{};
            double streamingReservedCpu{};
            double streamingReservedGpu{};

            core::usize streamingQueued{};
            core::usize streamingLoading{};
            core::usize streamingEvicted{};

            bool streamingOverBudget{};
            bool processGpuMemoryAvailable{};

            core::f64 cpuPercent{};
            core::f64 totalRam{};
            core::f64 availableRam{};
            core::f64 processRam{};
            core::f64 gpuHeapUsage{};
            core::usize gpuSubmissions{};
            core::usize gpuObjectsWaiting{};
            core::u32 shaderTextures{};
            core::u32 shaderTextureCapacity{};
            asset::ResidencyStatistics textureResidency{};
            core::usize rayClusterBytes{};
            core::usize rayClusterLimit{};
            core::f64 uptime{};

            core::usize entities{};
            core::usize meshes{};
            core::usize lights{};
            core::usize texts{};
            core::usize decals{};       // decal components
            core::usize spawnedDecals{};// the decal pool's, spawned by scripts
            core::usize reflectionProbes{};
            core::usize savedReflectionProbes{};// baked, with an up-to-date file
            renderer::DecalDiagnostics decalBinning{};// the renderer's last raster frame
            renderer::ClusterListStatistics lightGrid{};
            renderer::SurfaceStatistics surfaces{};
            core::usize rigidBodies{};
            core::usize destructibles{};
            core::usize loosePieces{};
            core::usize colliders{};
            core::usize audioSources{};
            core::usize playingAudio{};
            core::u32 renderWidth{};
            core::u32 renderHeight{};
        };

        static constexpr core::usize kMemoryUiPageSize{ 512 };

    private:
        // [Internal usage]
        auto Capture() -> void;
        auto DrawSceneInfo() -> void;
        auto DrawCrashTests() -> void;
        auto DrawSystemInfo() -> void;
        auto DrawPerformance() -> void;
        auto DrawAllocations() -> void;
        auto CaptureAllocations() -> void;
        auto DrawMemoryProfiler() -> void;
        auto CaptureFrameTimings() -> void;

    private:
        EditorState *mState{};

        // Whole frames.
        FrameHistory mHistory{};
        FrameSummary mFrames{};

        // Processor and graphics time.
        FrameHistory mCpuHistory{};
        FrameHistory mGpuHistory{};
        FrameSummary mCpuFrames{};
        FrameSummary mGpuFrames{};

        // The view and frame last read.
        core::u32 mTimedView{};
        core::u64 mTimedFrame{};
        core::f64 mLastGpuSampleTime{};

        core::f32 mElapsed{};
        core::f32 mIntervalUpdate{ 0.5f };

        bool mPaused{};
        bool mCrashTestsUnlocked{};
        bool mCaptured{};

        core::i32 mTargetIndex{ 1 };

        Snapshot mSnapshot{};

        // Snapshots: now, the baseline and what changed since.
        memory::MemorySnapshot mMemorySnapshot{};
        memory::MemorySnapshot mMemoryBaseline{};
        memory::MemorySnapshot mMemoryComparison{};

        // The last capture.
        memory::MemoryCaptureStatistics mMemoryCaptureStatistics{};
        eastl::vector<memory::MemoryAllocation> mMemoryLive{};
        eastl::vector<memory::MemoryAllocationEvent> mMemoryEvents{};
        eastl::vector<memory::MemoryScopeRecord> mMemoryScopes{};

        // Samples over time, for the plots.
        eastl::vector<memory::MemorySample> mMemorySamples{};
        std::array<double, memory::kMemorySampleCapacity> mMemorySampleTimes{};
        std::array<double, memory::kMemorySampleCapacity> mMemorySamplePrivate{};
        std::array<double, memory::kMemorySampleCapacity> mMemorySampleTracked{};

        // Allocation list.
        ImGuiTextFilter mMemoryScopeFilter{};
        core::usize mMemoryLiveOffset{};

        bool mMemoryHasBaseline{};
        bool mMemoryHasComparison{};
        bool mMemoryError{};

        // Per allocation kind: peaks and rates.
        std::array<core::u64, memory::kAllocationKindCount> mHeapSampledPeaks{};
        std::array<core::u64, memory::kAllocationKindCount> mHeapPreviousAllocations{};
        std::array<core::u64, memory::kAllocationKindCount> mHeapPreviousBytes{};
        std::array<core::f64, memory::kAllocationKindCount> mHeapAllocationRates{};
        std::array<core::f64, memory::kAllocationKindCount> mHeapByteRates{};

        // Per allocation kind: history for the plots.
        std::array<std::array<float, FrameHistory::kCapacity>, memory::kAllocationKindCount> mHeapHistory{};
        ImGuiTextFilter mHeapCategoryFilter{};
        core::usize mHeapHistoryWrite{};
        core::usize mHeapHistoryCount{};

        core::f64 mHeapCapturedAt{};
        core::i32 mHeapKind{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_STATS_PANEL_HH

