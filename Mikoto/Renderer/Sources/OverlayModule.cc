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

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <EASTL/utility.h>

#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/SystemStats.hh>
#include <Core/TimeService.hh>

#include <Assets/AssetRegistryService.hh>
#include <Assets/FontFactory.hh>

#include <Text/LocalizationService.hh>
#include <Text/TextLayout.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/RenderContext.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/OverlayModule.hh>
#include <Renderer/ForwardRenderer/Passes/PostProcessModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>
#include <Renderer/Rhi/Utility.hh>

namespace mikoto::renderer {
    using namespace mikoto::core;

    // Everything is laid out in 1080p pixels and scaled to the render target: compact frosted
    // panels, the scene behind them blurred and darkened, with light text, so they read over
    // bright and dark scenes.
    static constexpr f32 kReferenceHeight{ 1080.0f };

    static constexpr f32 kBlurRadius{ 14.0f };
    static constexpr f32 kPanelOpacity{ .45f };// Black, over the blur.
    static constexpr f32 kPanelRounding{ 6.0f };
    static constexpr float2 kPadding{ 9.0f, 7.0f };
    static constexpr float2 kMargin{ 8.0f, 8.0f };

    static constexpr f32 kRowGap{ 1.0f };
    static constexpr f32 kColumnGap{ 16.0f };
    static constexpr f32 kMinimumWidth{ 182.0f };

    static constexpr f32 kRuleMargin{ 3.0f };
    static constexpr float4 kRuleColor{ 1.0f, 1.0f, 1.0f, .14f };

    static constexpr float4 kTextColor{ .94f, .95f, .97f, .95f };
    static constexpr float4 kSecondaryColor{ .94f, .95f, .97f, .6f };
    static constexpr float4 kOverBudgetColor{ 1.0f, .62f, .3f, 1.0f };

    // The panels are laid out again at most this often: numbers that change every frame are
    // unreadable, and the layout's cost ( formatting, shaping, glyph lookups ) then leaves most frames.
    static constexpr std::chrono::milliseconds kRefreshInterval{ 250 };

    // By OverlayModule::Font.
    static constexpr cstr kFontPaths[]{
        "Resources/Fonts/JetBrains_Mono/static/JetBrainsMono-Light.ttf",
        "Resources/Fonts/JetBrains_Mono/static/JetBrainsMono-SemiBold.ttf",
    };

    // GPU overlay.
    static constexpr u32 kSummaryFrames{ 64 };
    static constexpr f32 kGpuWidth{ 240.0f };

    static constexpr u32 kHistoryBars{ 120 };
    static constexpr f32 kHistoryHeight{ 30.0f };
    static constexpr f32 kHistoryGap{ 4.0f };
    static constexpr f64 kHistoryHeadroom{ 1.25 };// Above the budget line.
    static constexpr float4 kHistoryColor{ .94f, .95f, .97f, .45f };
    static constexpr float4 kBudgetLineColor{ .94f, .95f, .97f, .35f };

    static constexpr f32 kSectionGap{ 5.0f };
    static constexpr f32 kChipSize{ 6.0f };
    static constexpr f32 kChipRounding{ 1.5f };
    static constexpr f32 kNameLeft{ 12.0f };
    static constexpr f32 kPassLeft{ 22.0f };
    static constexpr f32 kBarLeft{ 134.0f };
    static constexpr f32 kBarWidth{ 62.0f };
    static constexpr f32 kBarHeight{ 5.0f };
    static constexpr f32 kBarOpacity{ .85f };

    static constexpr usize kMaximumPasses{ 3 };// Per group.
    static constexpr usize kMaximumNameCharacters{ 17 };
    static constexpr usize kMaximumPassCharacters{ 27 };
    static constexpr usize kMaximumGroups[]{ 9, 4 };// By GpuQueue.

    // A group moves up once it is this much larger than the one above.
    static constexpr f64 kReorderShare{ 1.15 };
    static constexpr f64 kReorderMilliseconds{ 0.02 };

    MKT_NODISCARD static auto Shorten( const eastl::string_view text, const usize length ) -> eastl::string {
        eastl::string result{ text.substr( 0, length ) };

        if ( text.size() > length ) {
            result += "…";
        }

        return result;
    }

    OverlayModule::OverlayModule( const rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto OverlayModule::SetInfo( const bool isShown, const OverlayCorner corner ) -> void {
        // Shown again, or elsewhere, it is laid out at once.
        mIsLaidOut &= mInfo.mIsShown == isShown && mInfo.mCorner == corner;
        mInfo.mIsShown = isShown;
        mInfo.mCorner = corner;
    }

    auto OverlayModule::SetGpu( const GpuOverlayDetail detail, const OverlayCorner corner ) -> void {
        mIsLaidOut &= mGpuDetail == detail && mGpu.mCorner == corner;
        mGpuDetail = detail;
        mGpu.mCorner = corner;
        mGpu.mIsShown = detail != GpuOverlayDetail::eOff;
    }

    auto OverlayModule::SetDisplayAspect( const f32 aspect ) -> void {
        mDisplayAspect = aspect;
    }

    // =================================================
    // Contents
    // =================================================

    /**
     * The overlay's rows, top to bottom: a title and the GPU, frame timing, instance culling,
     * then the frame graph, command and memory counts.
     */
    auto OverlayModule::BuildInfoRows( const FrameGraph &graph ) const -> eastl::vector<InfoOverlayRow> {
        static constexpr f64 kBytesPerMebibyte{ 1024.0 * 1024.0 };
        static constexpr f64 kMillisecondsPerSecond{ 1000.0 };
        static constexpr usize kMaxLabelCharacters{ 30 };
        static constexpr eastl::string_view kUnavailable{ "-" };
        static constexpr f64 kGpuBoundFraction{ .85 };// GPU time over frametime above which the GPU is the limit.

        const auto mebibytes{ []( auto bytes ) {
            return as<f64>( bytes ) / kBytesPerMebibyte;
        } };

        const auto statistics{ graph.GetStatistics() };
        const auto &commands{ statistics.mCommands };
        const auto &transients{ graph.GetTransientStatistics() };
        const auto &system{ *core::SystemStats::GetPtr() };
        const auto &time{ *core::TimeService::GetPtr() };

        const auto frameTime{ time.GetTimeStep( core::TimeUnit::eMilliseconds ) };
        const auto fps{ frameTime > 0.0 ? kMillisecondsPerSecond / frameTime : 0.0 };
        const auto budget{ time.GetFrameBudget() };
        const auto [width, height]{ rhi::InferDimensions( mResolution ) };

        // This view's share of the last finished frame, when the device has timestamps.
        const auto* profiler{ graph.GetGpuProfiler() };
        const auto gpuTime{ profiler ? profiler->GetViewMilliseconds( graph.GetGpuView() ) : 0.0 };
        const bool isTimed{ gpuTime > 0.0 };

        // The OS's count for this process when it has one, the engine's allocations otherwise.
        const auto gpuUsed{ statistics.mProcessGpuMemory.mAvailable ? statistics.mProcessGpuMemory.mLocalBytes : statistics.mGpuMemoryAllocated };

        // GPU culling counts of a finished frame ( zero until the first readback ).
        const auto cull{ graph.GetBlackboard().Contains<GeometryViewInfo>() ? graph.GetBlackboard().Get<GeometryViewInfo>().mCullCounts : GeometryCullCounts{} };

        // Clusters count their own triangles.
        const auto *clusters{ graph.GetBlackboard().Contains<GeometryViewInfo>() ? graph.GetBlackboard().Get<GeometryViewInfo>().mClusters : nullptr };
        const bool hasClusters{ clusters && clusters->IsActive() };
        const auto drawn{ hasClusters ? clusters->GetCounts() : VirtualCullCounts{} };

        eastl::vector<InfoOverlayRow> rows{};
        const auto add{ [&]( InfoOverlayRowStyle style, eastl::string label, eastl::string value = {} ) {
            rows.push_back( { .mStyle = style, .mLabel = eastl::move( label ), .mValue = eastl::move( value ) } );
        } };
        const auto label{ []( cstr key ) {
            return MKT_LOC( key );
        } };

        add( InfoOverlayRowStyle::eTitle, string::Format( "Mikoto · {}", rhi::GetGraphicsApiName( statistics.mGraphicsApi ) ) );
        add( InfoOverlayRowStyle::eSubtitle, eastl::string{ statistics.mGraphicsDeviceName.data(), statistics.mGraphicsDeviceName.size() } );
        add( InfoOverlayRowStyle::eRule, {} );

        add( InfoOverlayRowStyle::eRow, label( "renderer_info_fps" ), string::Format( "{:.1f}", fps ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_cpu_frame" ), string::Format( "{:.2f} ms", frameTime ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_gpu_frame" ),
            isTimed ? string::Format( "{:.2f} ms", gpuTime ) : eastl::string{ kUnavailable } );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_budget" ), string::Format( "{:.2f} ms ({:.0f} Hz)", budget, kMillisecondsPerSecond / budget ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_resolution" ), string::Format( "{}×{}", width, height ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_output" ), eastl::string{ "SDR · BGRA8" } );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_cpu" ), Shorten( system.GetCpuName(), kMaxLabelCharacters ) );

        // The CPU frametime is the whole frame, waits included. When the GPU is the limit the CPU
        // waits on it, so the two times meet; when the CPU is the limit the GPU idles and finishes
        // well before the frame does. GPU bound when the GPU is busy for most of the frame.
        if ( isTimed && frameTime > 0.0 ) {
            const bool gpuBound{ gpuTime >= frameTime * kGpuBoundFraction };
            rows.push_back( {
                .mStyle = InfoOverlayRowStyle::eRow,
                .mLabel = label( "renderer_info_bound_by" ),
                .mValue = eastl::string{ gpuBound ? "GPU" : "CPU" },
                .mAccent = gpuBound ? InfoOverlayAccent::eGpuBound : InfoOverlayAccent::eCpuBound,
            } );
        }

        add( InfoOverlayRowStyle::eRule, {} );

        add( InfoOverlayRowStyle::eHeading, label( "renderer_info_culling" ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_instances" ), string::Format( "{} / {}", cull.mVisible, cull.mCandidates ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_outside_view" ), string::Format( "{}", cull.mCandidates - cull.mInside ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_occluded" ), string::Format( "{}", cull.mOccluded ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_triangles" ), string::Format( "{}", cull.mTriangles + drawn.mTriangles ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_full_triangles" ), string::Format( "{}", cull.mFullTriangles ) );

        if ( hasClusters ) {
            const auto world{ clusters->GetWorldStatistics() };
            add( InfoOverlayRowStyle::eRow, label( "renderer_info_clusters" ), string::Format( "{} / {}", drawn.mClusters, world.mClusters ) );
            add( InfoOverlayRowStyle::eRow, label( "renderer_info_cluster_memory" ),
                string::Format( "{:.0f} / {:.0f} MiB", mebibytes( world.mUsedBytes ), mebibytes( world.mTotalBytes ) ) );

            // The meshes beside their clusters, and what they would take with every triangle.
            const auto meshes{ clusters->GetMeshMemory() };
            add( InfoOverlayRowStyle::eRow, label( "renderer_info_mesh_memory" ),
                string::Format( "{:.0f} / {:.0f} MiB", mebibytes( meshes.mUsedBytes ), mebibytes( meshes.mFullBytes ) ) );
        }

        if ( const auto *rays{ graph.GetBlackboard().TryGet<RayTracingInfo>() } ) {
            if ( rays->mClusters.mClusters != 0 ) {
                add( InfoOverlayRowStyle::eRow, label( "renderer_info_ray_clusters" ),
                    string::Format( "{} · {:.0f} / {:.0f} MiB", rays->mClusters.mClusters, mebibytes( rays->mClusters.mUsedBytes ), mebibytes( rays->mClusters.mCapacityBytes ) ) );
            }

            if ( rays->mPartitions.mInstances != 0 ) {
                add( InfoOverlayRowStyle::eRow, label( "renderer_info_ray_partitions" ),
                    string::Format( "{} · {} / {}", rays->mPartitions.mPartitions, rays->mPartitions.mWrittenInstances, rays->mPartitions.mInstances ) );
            }
        }

        add( InfoOverlayRowStyle::eRule, {} );

        add( InfoOverlayRowStyle::eHeading, label( "renderer_info_graph" ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_passes" ), string::Format( "{} / {}", statistics.mExecutedPassCount, statistics.mPassCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_idle_passes" ), string::Format( "{}", statistics.mIdlePassCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_culled_passes" ), string::Format( "{}", statistics.mCulledPassCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_batches" ), string::Format( "{}", statistics.mGraphicsBatchCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_async_compute" ),
            string::Format( "{} / {}", statistics.mAsyncComputePassCount, statistics.mAsyncComputeWindowCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_switches" ), string::Format( "{}", statistics.mWorkloadSwitchCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_cpu_plan" ), string::Format( "{:.2f} ms", statistics.mPlanMilliseconds ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_cpu_record" ), string::Format( "{:.2f} ms", statistics.mRecordMilliseconds ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_cpu_submit" ), string::Format( "{:.2f} ms", statistics.mSubmitMilliseconds ) );
        add( InfoOverlayRowStyle::eRule, {} );

        add( InfoOverlayRowStyle::eHeading, label( "renderer_info_commands" ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_pipelines" ), string::Format( "{} / {}", statistics.mPipelineCount, commands.mPipelineBindCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_draws" ), string::Format( "{} + {}", commands.mDrawCallCount, commands.mIndirectDrawCallCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_dispatches" ), string::Format( "{} + {}", commands.mDispatchCallCount, commands.mRayDispatchCallCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_barriers" ),
            string::Format( "{} · {} · {}", commands.mBarriers.mImageCount, commands.mBarriers.mBufferCount, commands.mBarriers.mMemoryCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_barrier_batches" ), string::Format( "{}", commands.mBarriers.mCallCount ) );
        add( InfoOverlayRowStyle::eRule, {} );

        add( InfoOverlayRowStyle::eHeading, label( "renderer_info_memory" ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_resources" ), string::Format( "{} · {}", statistics.mImageCount, statistics.mBufferCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_transients" ),
            string::Format( "{:.1f} / {:.1f} MiB", mebibytes( transients.mCommittedBytes ), mebibytes( transients.mRequestedBytes ) ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_transient_blocks" ), string::Format( "{} · {}", transients.mTextureCount, transients.mBlockCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_vram" ),
            string::Format( "{:.0f} MiB · {:.0f} / {:.0f}", mebibytes( gpuUsed ), mebibytes( statistics.mGpuMemoryAvailable ), mebibytes( statistics.mGpuMemoryTotal ) ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_ram" ),
            string::Format( "{:.0f} MiB · {:.0f} / {:.0f}", mebibytes( system.GetProcessRamUsage() ), mebibytes( system.GetFreeRam() ), mebibytes( system.GetTotalRam() ) ) );

        return rows;
    }

    auto OverlayModule::LayoutInfo( const FrameGraph &graph, const f32 scale ) -> void {
        MKT_BEGIN_PROFILER();

        // By InfoOverlayRowStyle; rules draw no text.
        static constexpr TextStyle kStyles[]{
            { Font::eHeading, 14.0f, kTextColor },
            { Font::eBody, 11.5f, kSecondaryColor },
            { Font::eHeading, 12.0f, kTextColor },
            { Font::eBody, 11.5f, kTextColor },
            { Font::eBody, 10.5f, kSecondaryColor },
            {},
        };

        f32 top{};
        f32 width{ kMinimumWidth * scale };
        eastl::vector<usize> rules{};

        for ( const auto &row: BuildInfoRows( graph ) ) {
            if ( row.mStyle == InfoOverlayRowStyle::eRule ) {
                rules.push_back( mInfo.mBoxes.size() );
                mInfo.mBoxes.push_back( {
                    .mOrigin = { 0.0f, top + kRuleMargin * scale },
                    .mSize = { 0.0f, glm::max( 1.0f, scale ) },
                    .mColor = kRuleColor,
                } );
                top += kRuleMargin * 2.0f * scale;
                continue;
            }

            const auto &style{ kStyles[static_cast<usize>( row.mStyle )] };
            f32 rowWidth{ AddText( mInfo, row.mLabel, style, { 0.0f, top }, scale ) };

            if ( !row.mValue.empty() ) {
                // Accented values are bold and colored; the label keeps the row's style.
                auto valueStyle{ style };

                if ( row.mAccent != InfoOverlayAccent::eNone ) {
                    valueStyle.mFont = Font::eHeading;
                    valueStyle.mColor = row.mAccent == InfoOverlayAccent::eCpuBound ? kInfoCpuBoundColor : kInfoGpuBoundColor;
                }

                rowWidth += kColumnGap * scale + AddText( mInfo, row.mValue, valueStyle, { 0.0f, top }, scale, true );
            }

            width = glm::max( width, rowWidth );
            top += GetLineHeight( style, scale );
        }

        for ( const auto rule: rules ) {
            mInfo.mBoxes[rule].mSize.x = width;
        }

        mInfo.mSize = { width, top };
    }

    auto OverlayModule::LayoutGpu( const f32 scale ) -> void {
        MKT_BEGIN_PROFILER();

        static constexpr TextStyle kTitle{ Font::eHeading, 14.0f, kTextColor };
        static constexpr TextStyle kNote{ Font::eBody, 10.5f, kSecondaryColor };
        static constexpr f64 kMillisecondsPerSecond{ 1000.0 };

        const auto &profiler{ RenderSystem::Get()->GetContext()->GetGpuProfiler() };
        const auto summary{ SummarizeGpuProfile( GetNewestGpuCaptures( profiler, kSummaryFrames ) ) };
        const auto budget{ core::TimeService::Get()->GetFrameBudget() };
        const auto frame{ summary.mFrame.mMedian };

        auto timeStyle{ kTitle };
        timeStyle.mColor = frame > budget ? kOverBudgetColor : kTextColor;

        f32 top{};
        AddText( mGpu, MKT_LOC( "gpu_overlay_title" ), kTitle, { 0.0f, top }, scale );
        AddText( mGpu, summary.mFrameCount != 0 ? string::Format( "{:.2f} ms", frame ) : eastl::string{ "-" }, timeStyle, { 0.0f, top }, scale, true );
        top += GetLineHeight( kTitle, scale );

        AddText( mGpu, MKT_LOC( "renderer_info_budget" ), kNote, { 0.0f, top }, scale );
        AddText( mGpu, string::Format( "{:.2f} ms ({:.0f} Hz)", budget, kMillisecondsPerSecond / budget ), kNote, { 0.0f, top }, scale, true );
        top += GetLineHeight( kNote, scale );
        top = LayoutHistory( profiler, budget, top, scale );

        if ( mGpuDetail >= GpuOverlayDetail::eGroups ) {
            top = LayoutGroups( summary, GpuQueue::eGraphics, top, scale );
            top = LayoutGroups( summary, GpuQueue::eCompute, top, scale );
        }

        mGpu.mSize = { kGpuWidth * scale, top };
    }

    auto OverlayModule::LayoutHistory( const GpuProfiler &profiler, const f64 budget, f32 top, const f32 scale ) -> f32 {
        top += kHistoryGap * scale;

        const auto step{ kGpuWidth / kHistoryBars * scale };
        const auto highest{ budget * kHistoryHeadroom };
        const auto count{ glm::min( kHistoryBars, profiler.GetCaptureCount() ) };

        // The newest frame on the right.
        for ( u32 age{}; age < count; ++age ) {
            const auto milliseconds{ profiler.GetCapture( age ).mMilliseconds };
            const auto height{ static_cast<f32>( glm::clamp( milliseconds / highest, 0.0, 1.0 ) ) * kHistoryHeight * scale };

            mGpu.mBoxes.push_back( {
                .mOrigin = { static_cast<f32>( kHistoryBars - 1 - age ) * step, top + kHistoryHeight * scale - height },
                .mSize = { step * .75f, height },
                .mColor = milliseconds > budget ? kOverBudgetColor : kHistoryColor,
            } );
        }

        mGpu.mBoxes.push_back( {
            .mOrigin = { 0.0f, top + kHistoryHeight * scale * static_cast<f32>( 1.0 - 1.0 / kHistoryHeadroom ) },
            .mSize = { kGpuWidth * scale, glm::max( 1.0f, scale ) },
            .mColor = kBudgetLineColor,
        } );

        return top + ( kHistoryHeight + kHistoryGap ) * scale;
    }

    auto OverlayModule::UpdateOrder( const GpuProfileSummary &summary, const GpuQueue queue, GroupOrder &order ) -> void {
        const auto getTime{ [&]( const eastl::string_view name ) -> f64 {
            const auto found{ eastl::find_if( summary.mGroups.begin(), summary.mGroups.end(), [&]( const GpuGroupSummary &group ) {
                return group.mQueue == queue && group.mName == name;
            } ) };

            return found != summary.mGroups.end() ? found->mTiming.mMedian : 0.0;
        } };

        eastl::erase_if( order, [&]( const eastl::string_view name ) {
            return getTime( name ) <= 0.0;
        } );

        for ( const auto &group: summary.mGroups ) {
            if ( group.mQueue == queue && group.mTiming.mMedian > 0.0 && eastl::find( order.begin(), order.end(), group.mName ) == order.end() ) {
                order.push_back( group.mName );
            }
        }

        for ( usize index{ 1 }; index < order.size(); ++index ) {
            const auto time{ getTime( order[index] ) };

            for ( auto place{ index }; place > 0 && time > getTime( order[place - 1] ) * kReorderShare + kReorderMilliseconds; --place ) {
                eastl::swap( order[place], order[place - 1] );
            }
        }
    }

    auto OverlayModule::LayoutGroups( const GpuProfileSummary &summary, const GpuQueue queue, f32 top, const f32 scale ) -> f32 {
        static constexpr TextStyle kHeading{ Font::eHeading, 11.5f, kTextColor };
        static constexpr TextStyle kRow{ Font::eBody, 11.5f, kTextColor };
        static constexpr TextStyle kDetail{ Font::eBody, 10.5f, kSecondaryColor };

        const auto queueIndex{ static_cast<usize>( queue ) };
        auto &order{ mGroupOrder[queueIndex] };
        UpdateOrder( summary, queue, order );

        if ( order.empty() ) {
            return top;
        }

        const auto addTime{ [&]( const f64 milliseconds, const TextStyle &style ) {
            AddText( mGpu, string::Format( "{:.2f}", milliseconds ), style, { 0.0f, top }, scale, true );
        } };

        // Compute work overlaps with graphics, so it has a list of its own and is never added to it.
        top += kSectionGap * scale;
        AddText( mGpu, MKT_LOC( queue == GpuQueue::eGraphics ? "gpu_overlay_graphics" : "gpu_overlay_compute" ), kHeading, { 0.0f, top }, scale );
        addTime( summary.mBusy[queueIndex].mMedian, kHeading );
        top += GetLineHeight( kHeading, scale );

        const auto shown{ glm::min( order.size(), kMaximumGroups[queueIndex] ) };
        f64 longest{};
        f64 rest{};

        for ( const auto &group: summary.mGroups ) {
            if ( group.mQueue == queue ) {
                longest = glm::max( longest, group.mTiming.mMedian );
                rest += eastl::find( order.begin(), order.begin() + shown, group.mName ) == order.begin() + shown ? group.mTiming.mMedian : 0.0;
            }
        }

        for ( usize index{}; index < shown; ++index ) {
            const auto &group{ *eastl::find_if( summary.mGroups.begin(), summary.mGroups.end(), [&]( const GpuGroupSummary &candidate ) {
                return candidate.mQueue == queue && candidate.mName == order[index];
            } ) };
            const auto lineHeight{ GetLineHeight( kRow, scale ) };
            const float4 color{ GetGpuGroupColor( group.mName ), kBarOpacity };

            mGpu.mBoxes.push_back( {
                .mOrigin = { 0.0f, top + ( lineHeight - kChipSize * scale ) * .5f },
                .mSize = float2{ kChipSize * scale },
                .mColor = color,
                .mRounding = kChipRounding * scale,
            } );
            mGpu.mBoxes.push_back( {
                .mOrigin = { kBarLeft * scale, top + ( lineHeight - kBarHeight * scale ) * .5f },
                .mSize = { glm::max( 1.0f, static_cast<f32>( group.mTiming.mMedian / longest ) * kBarWidth * scale ), kBarHeight * scale },
                .mColor = color,
                .mRounding = kChipRounding * scale,
            } );

            AddText( mGpu, Shorten( group.mName, kMaximumNameCharacters ), kRow, { kNameLeft * scale, top }, scale );
            addTime( group.mTiming.mMedian, kRow );
            top += lineHeight;

            if ( mGpuDetail != GpuOverlayDetail::ePasses ) {
                continue;
            }

            auto passes{ group.mPasses };
            eastl::erase_if( passes, []( const GpuPassSummary &pass ) {
                return pass.mDepth != 0 || pass.mTiming.mMedian < kReorderMilliseconds;
            } );
            eastl::sort( passes.begin(), passes.end(), []( const GpuPassSummary &left, const GpuPassSummary &right ) {
                return left.mTiming.mMedian > right.mTiming.mMedian;
            } );

            for ( usize pass{}; pass < glm::min( passes.size(), kMaximumPasses ); ++pass ) {
                AddText( mGpu, Shorten( passes[pass].mName, kMaximumPassCharacters ), kDetail, { kPassLeft * scale, top }, scale );
                addTime( passes[pass].mTiming.mMedian, kDetail );
                top += GetLineHeight( kDetail, scale );
            }
        }

        if ( shown < order.size() ) {
            AddText( mGpu, string::Format( fmt::runtime( MKT_LOC( "gpu_overlay_more" ).c_str() ), order.size() - shown ), kDetail, { kNameLeft * scale, top }, scale );
            addTime( rest, kDetail );
            top += GetLineHeight( kDetail, scale );
        }

        return top;
    }

    // =================================================
    // Drawing
    // =================================================

    auto OverlayModule::GetLineHeight( const TextStyle &style, const f32 scale ) const -> f32 {
        return ( mFonts[static_cast<usize>( style.mFont )]->GetLineHeight() * style.mSize + kRowGap ) * scale;
    }

    auto OverlayModule::AddText( Panel &panel, const eastl::string &contents, const TextStyle &style, const float2 origin, const f32 scale, const bool isRight ) -> f32 {
        eastl::vector<u32> codepoints{};
        text::ForEachUtf8CodePoint( contents, [&]( const u32 point ) {
            codepoints.push_back( point );
        } );

        auto &font{ *mFonts[static_cast<usize>( style.mFont )] };
        asset::FontFactory::Get()->EnsureGlyphs( font, { codepoints.data(), codepoints.size() } );

        const auto size{ style.mSize * scale };
        const auto alignment{ isRight ? text::Alignment::eRight : text::Alignment::eLeft };
        const auto &run{ panel.mText.emplace_back( TextRun{
            .mLayout = text::LayoutText( font, std::span<const u32>{ codepoints.data(), codepoints.size() }, { size, 0, 1.0f, alignment, true }, kMaximumQuads / 2 ),
            .mStyle = { style.mFont, size, style.mColor },
            .mOrigin = origin,
            .mIsRight = isRight,
        } ) };

        return run.mLayout.mMaximum.x - glm::min( run.mLayout.mMinimum.x, 0.0f );
    }

    auto OverlayModule::LoadFonts() -> bool {
        for ( usize index{}; index < mFonts.size(); ++index ) {
            if ( mFonts[index].IsEmpty() ) {
                mFonts[index] = asset::AssetRegistryService::Get()->LoadNow<asset::Font>( filesystem::Path{ kFontPaths[index] } ).GetResource();
            }

            if ( mFonts[index].IsEmpty() ) {
                return false;
            }
        }

        return true;
    }

    /**
     * The scene behind the panel, blurred in the canvas shader itself ( CanvasQuadKind::eBlurred ),
     * one rounded quad of black over it, then the panel's boxes and text.
     */
    auto OverlayModule::DrawPanel( TransferContext &context, const Panel &panel, const float2 origin, const float2 screen, const f32 scale ) -> void {
        const auto projection{ text::ScreenTextProjection( screen.x, screen.y ) };
        const float2 size{ panel.mSize + kPadding * scale * 2.0f };
        const float2 content{ origin + kPadding * scale };

        // Read from the tone-mapped image the presented one is made from ( the target being drawn
        // cannot be read ), so other output views show the scene.
        if ( mBackdrop.mHandle ) {
            if ( auto *backdrop{ mStream.AddRectangle( projection, { origin, size }, float4{ 1.0f } ) } ) {
                backdrop->mRounding = kPanelRounding * scale;
                backdrop->mKind = CanvasQuadKind::eBlurred;
                backdrop->mTexture = context.GetSRV( mBackdrop );
                backdrop->mUV = float4{ origin / screen, ( origin + size ) / screen };
                backdrop->mBlur = kBlurRadius * scale;
            }
        }

        if ( auto *shade{ mStream.AddRectangle( projection, { origin, size }, { 0.0f, 0.0f, 0.0f, kPanelOpacity } ) } ) {
            shade->mRounding = kPanelRounding * scale;
        }

        for ( const auto &box: panel.mBoxes ) {
            if ( auto *quad{ mStream.AddRectangle( projection, { content + box.mOrigin, box.mSize }, box.mColor ) } ) {
                quad->mRounding = box.mRounding;
            }
        }

        for ( const auto &run: panel.mText ) {
            const auto &font{ *mFonts[static_cast<usize>( run.mStyle.mFont )] };
            auto position{ content + run.mOrigin };
            position.x += run.mIsRight ? panel.mSize.x : 0.0f;
            position.y = text::SnapToPixelRow( font, position.y, run.mStyle.mSize );

            mStream.AddText( context, CanvasText{
                .mFont = &font,
                .mLayout = &run.mLayout,
                .mTransform = projection * glm::translate( float4x4{ 1.0f }, float3{ position, 0.0f } ),
                .mSize = run.mStyle.mSize,
                .mStyle = { .mColor = run.mStyle.mColor },
            } );
        }
    }

    /**
     * Lays the panels out when it is time, and puts them in their corners. The quads are rebuilt
     * every frame, since the glyph textures' descriptors belong to the frame.
     */
    auto OverlayModule::Gather( TransferContext &context, const FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        mStream.Begin();

        if ( ( !mInfo.mIsShown && !mGpu.mIsShown ) || !LoadFonts() ) {
            return;
        }

        if ( mGpuDetail >= GpuOverlayDetail::eGroups ) {
            RenderSystem::Get()->GetContext()->GetGpuProfiler().Request( GpuDetail::ePasses );
        }

        const auto [targetWidth, height]{ rhi::InferDimensions( mResolution ) };

        // The target is stretched to the viewport. Laying out in a space of the viewport's shape,
        // as tall as the target, keeps glyphs square on screen; the projection squeezes it back.
        const float2 screen{ mDisplayAspect > 0.0f ? height * mDisplayAspect : targetWidth, height };

        // Keep the apparent size when the render target is scaled into the viewport.
        const auto scale{ height / kReferenceHeight };

        // Laid out before this pass's upload and draw add their own commands to the counts.
        const auto now{ std::chrono::steady_clock::now() };

        if ( !mIsLaidOut || mScale != scale || now - mTime >= kRefreshInterval ) {
            for ( auto *panel: { &mInfo, &mGpu } ) {
                panel->mText.clear();
                panel->mBoxes.clear();
            }

            if ( mInfo.mIsShown ) {
                LayoutInfo( graph, scale );
            }

            if ( mGpu.mIsShown ) {
                LayoutGpu( scale );
            }

            mTime = now;
            mScale = scale;
            mIsLaidOut = true;
        }

        // Panels in the same corner stand one behind the other.
        eastl::array<f32, static_cast<usize>( OverlayCorner::eCount )> used{};
        const float2 margin{ kMargin * scale };

        for ( const auto *panel: { &mInfo, &mGpu } ) {
            if ( !panel->mIsShown ) {
                continue;
            }

            const float2 size{ panel->mSize + kPadding * scale * 2.0f };
            const bool isRight{ panel->mCorner == OverlayCorner::eTopRight || panel->mCorner == OverlayCorner::eBottomRight };
            const bool isBottom{ panel->mCorner == OverlayCorner::eBottomLeft || panel->mCorner == OverlayCorner::eBottomRight };
            auto &offset{ used[static_cast<usize>( panel->mCorner )] };

            DrawPanel( context, *panel, {
                isRight ? glm::max( margin.x, screen.x - size.x - margin.x ) : margin.x,
                isBottom ? glm::max( margin.y, screen.y - size.y - margin.y - offset ) : margin.y + offset,
            }, screen, scale );
            offset += size.y + margin.y;
        }

        mStream.Upload( context );
    }

    auto OverlayModule::RegisterPasses( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        mStream.CreateBuffers( graph, "Overlay" );

        const auto sampler{ graph.Create( FGSamplerDescription{}
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) ) };

        const auto pipeline{ graph.Create( CanvasStream::DescribePipeline( "Overlay", rhi::Format::eBGRA8_UNORM ) ) };

        // The frosted backdrop's source, where the graph has one.
        mBackdrop = graph.Exists<PostProcessModuleInfo>() ? graph.GetData<PostProcessModuleInfo>().mAfterToneMapping.mColorImage : FGTextureHandle{};

        // The upload must follow independent compute/debug branches as well as final-image writers.
        eastl::vector<eastl::string> precedingPasses{};

        for ( const auto &[name, pass]: graph.GetNodeControl().mNodes ) {
            precedingPasses.push_back( name );
        }

        auto gather{ FGTask::Transfer( "Overlay_Upload", kPassGroup ) };
        mStream.DeclareUpload( gather );
        graph.AddTask( gather.Executes( [this, &graph]( TransferContext &ctx, Blackboard & ) {
                Gather( ctx, graph );
            } ) );

        auto &upload{ graph.GetNodeControl().mNodes.at( "Overlay_Upload" ) };

        for ( const auto &name: precedingPasses ) {
            upload.mDependsOn.insert( name );
        }

        auto overlay{ FGTask::Raster( "Overlay_Draw", kPassGroup ) };
        mStream.DeclareReads( overlay );
        overlay.ColorAttachment( graph.GetData<PresentationPassData>().mColorImage );

        if ( mBackdrop.mHandle ) {
            overlay.Reads( FGPipelineStage::ePixelShader, mBackdrop );
        }

        graph.AddTask( overlay.Executes( [this, sampler, pipeline]( RasterContext &ctx, Blackboard &b ) {
                if ( mStream.GetCount() == 0 ) {
                    return;
                }

                const auto [width, height]{ rhi::InferDimensions( mResolution ) };

                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ as<i32>( width ), as<i32>( height ) } )
                    .AddRenderTarget( b.Get<PresentationPassData>().mColorImage, rhi::Color{}, rhi::LoadOp::eLoad ) );
                ctx.SetViewport( rhi::ViewportState{}
                    .AddViewportAndScissorRect( rhi::Viewport( width, height ) ) );

                mStream.Draw( ctx, CanvasDraw{
                    .mPipeline = pipeline,
                    .mSampler = sampler,
                    .mCount = mStream.GetCount(),
                    .mTargetSize = { width, height },
                } );

                ctx.EndRender();
            } ) );
    }
}// namespace mikoto::renderer
