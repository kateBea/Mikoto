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


#include <cmath>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <implot.h>

#include <Core/String.hh>

#include <ImGui/ImGuiWidget.hh>

#include <Math/Math.hh>

#include <Text/LocalizationService.hh>

#include <Application/RendererRows.hh>

#include <Panels/StatsPanel.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    static constexpr f64 kNanosecondsPerSecond{ 1e9 };
    static constexpr f64 kNanosecondsPerMillisecond{ 1e6 };
    static constexpr f64 kBytesPerMegabyte{ 1024.0 * 1024.0 };

    // In font sizes.
    static constexpr f32 kTableHeight{ 16.0f };
    static constexpr f32 kPlotHeight{ 13.0f };

    struct ListColumn {
        cstr mNameKey{};
        f32 mWidth{}; /**< in font sizes */
    };

    // Names stay on one line: the table scrolls to the side instead of squeezing them in a narrow panel.
    MKT_NODISCARD static auto BeginList( const cstr id, const eastl::span<const ListColumn> columns ) -> bool {
        constexpr ImGuiTableFlags kFlags{ ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_ScrollX | ImGuiTableFlags_Resizable |
                                          ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings };

        if ( !ImGui::BeginTable( id, static_cast<int>( columns.size() ), kFlags, { 0.0f, ImGui::GetFontSize() * kTableHeight } ) ) {
            return false;
        }

        ImGui::TableSetupScrollFreeze( 0, 1 );

        for ( const auto &column: columns ) {
            ImGui::TableSetupColumn( MKT_LOC( column.mNameKey ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * column.mWidth );
        }

        ImGui::TableHeadersRow();
        return true;
    }

    static auto DrawCell( const eastl::string &text ) -> void {
        ImGui::TableNextColumn();
        ImGui::TextUnformatted( text.c_str() );
    }

    auto StatsPanel::GetCategoryName( const u32 category ) const -> cstr {
        return category < mMemory.mHeap.mCategoryCount ? mMemory.mHeap.mCategories[category].mName.data() : "?";
    }

    // =================================================
    // The engine's heap

    auto StatsPanel::DrawHeapKind() -> void {
        if ( !BeginRendererRows( "HeapKind" ) ) {
            return;
        }

        const eastl::array<imgui::widget::Segment, memory::kAllocationKindCount> kinds{
            imgui::widget::Segment{ .mName = "EASTL" },
            imgui::widget::Segment{ .mName = MKT_LOC( "stats_allocations_arrays" ).c_str() },
        };
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() };
        RendererControlRow( MKT_LOC( "stats_allocations_source" ).c_str() );

        if ( imgui::widget::SegmentedControl( "HeapKind", kinds, mHeapKind ) ) {
            mLiveOffset = 0;
        }

        imgui::widget::TooltipText( MKT_LOC( "stats_allocations_scope" ) );
        EndNumberTable();
    }

    auto StatsPanel::DrawHeapNumbers() -> void {
        const auto kind{ mHeapKind };
        const auto &counters{ mMemory.mHeap.mKinds[kind] };
        const auto &rates{ mHeapRates[kind] };

        if ( !BeginRendererRows( "HeapNumbers" ) ) {
            return;
        }

        const auto drawRow{ []( const cstr nameKey, const eastl::string &value, const cstr helpKey = nullptr ) {
            RendererMetricRow( MKT_LOC( nameKey ).c_str(), value.c_str(), helpKey ? MKT_LOC( helpKey ).c_str() : nullptr );
        } };

        drawRow( "stats_allocations_live_bytes", FormatMemory( counters.mLiveBytes ) );
        drawRow( "stats_allocations_backing", FormatMemory( counters.mLiveBackingBytes ), "stats_allocations_backing_help" );
        drawRow( "stats_allocations_overhead", FormatMemory( counters.mLiveBackingBytes - counters.mLiveBytes ) );
        drawRow( "stats_allocations_live_blocks", string::Format( "{}", counters.mLiveAllocations ) );
        drawRow( "stats_allocations_sampled_peak", FormatMemory( rates.mPeak ), "stats_allocations_peak_help" );
        drawRow( "stats_allocations_rate", string::Format( "{:.0f}/s", rates.mAllocationsPerSecond ) );
        drawRow( "stats_allocations_byte_rate", string::Format( "{}/s", FormatMemory( static_cast<u64>( rates.mBytesPerSecond ) ) ) );
        drawRow( "stats_allocations_total", string::Format( "{} / {}", counters.mAllocations, counters.mFrees ) );
        drawRow( "stats_allocations_volume", string::Format( "{} / {}", FormatMemory( counters.mAllocatedBytes ), FormatMemory( counters.mFreedBytes ) ) );
        drawRow( "stats_allocations_failures", string::Format( "{}", counters.mFailures ) );
        drawRow( "stats_allocations_tracker", FormatMemory( mMemory.mHeap.mTrackerBytes ) );

        if ( mOwners.IsComparing() ) {
            const auto difference{ memory::MemoryProfiler::GetDifference( mMemoryBaseline, mMemory ) };
            const auto &change{ difference.mKinds[kind] };
            drawRow( "memory_private_delta", difference.mProcessAvailable ? FormatMemoryChange( difference.mPrivateBytes ) : eastl::string{ "-" } );
            drawRow( "memory_retained_delta", FormatMemoryChange( change.mLiveBytes ) );
            drawRow( "memory_allocated_freed", string::Format( "{} / {}", FormatMemoryChange( change.mAllocatedBytes ), FormatMemoryChange( change.mFreedBytes ) ) );
        }

        EndNumberTable();
    }

    auto StatsPanel::DrawHeapSizes() -> void {
        if ( !imgui::widget::Section( "stats_allocations_sizes" ) ) {
            return;
        }

        imgui::widget::TooltipText( MKT_LOC( "stats_allocations_sizes_help" ) );

        if ( BeginRendererRows( "HeapSizes" ) ) {
            const auto &limits{ memory::kAllocationSizeLimits };

            for ( usize bucket{}; bucket < limits.size(); ++bucket ) {
                const auto &values{ mMemory.mHeap.mSizes[mHeapKind][bucket] };
                const auto label{ bucket + 1 == limits.size() ? string::Format( "> {}", FormatMemory( limits[bucket - 1] ) ) :
                    string::Format( "{} - {}", FormatMemory( bucket ? limits[bucket - 1] + 1 : 0 ), FormatMemory( limits[bucket] ) ) };
                RendererMetricRow( label.c_str(), string::Format( "{} / {}", values.mLiveAllocations, FormatMemory( values.mLiveBytes ) ).c_str() );
            }

            EndNumberTable();
        }
    }

    // =================================================
    // The recording

    auto StatsPanel::DrawRecording() -> void {
        DrawMemoryActions();
        DrawRecordingHistory();
        DrawRecordingNumbers();
        DrawHeapKind();

        if ( imgui::widget::Section( "memory_live_allocations", true ) ) {
            DrawLiveAllocations();
        }

        if ( imgui::widget::Section( "memory_allocation_history" ) ) {
            DrawAllocationEvents();
        }

        if ( imgui::widget::Section( "memory_scopes" ) ) {
            DrawScopes();
        }
    }

    auto StatsPanel::DrawRecordingNumbers() -> void {
        if ( !BeginRendererRows( "RecordingNumbers" ) ) {
            return;
        }

        const auto &help{ MKT_LOC( "memory_capture_limits_help" ) };
        RendererMetricRow( MKT_LOC( "memory_capture_live" ).c_str(), string::Format( "{} / {}", mRecording.mLiveAllocations, FormatMemory( mRecording.mLiveBytes ) ).c_str() );
        RendererMetricRow( MKT_LOC( "memory_capture_storage" ).c_str(), FormatMemory( mRecording.mStorageBytes ).c_str() );
        RendererMetricRow( MKT_LOC( "memory_overwritten" ).c_str(), string::Format( "{} / {}", mRecording.mOverwrittenEvents, mRecording.mOverwrittenScopes ).c_str(), help.c_str() );
        RendererMetricRow( MKT_LOC( "memory_live_overflow" ).c_str(),
            string::Format( "{} / {} / {}", mRecording.mLiveTrackingOverflow, mRecording.mUnmatchedFrees, mRecording.mIncompleteScopes ).c_str(), help.c_str() );
        EndNumberTable();
    }

    auto StatsPanel::DrawRecordingHistory() -> void {
        if ( mSamples.size() < 2 || !ImPlot::BeginPlot( "##Recording", { -1.0f, ImGui::GetFontSize() * kPlotHeight }, ImPlotFlags_NoMenus ) ) {
            return;
        }

        eastl::vector<f64> times( mSamples.size() );
        eastl::vector<f64> process( mSamples.size() );
        eastl::vector<f64> tracked( mSamples.size() );
        f64 highest{ 1.0 };

        for ( usize index{}; index < mSamples.size(); ++index ) {
            const auto &sample{ mSamples[index] };
            times[index] = static_cast<f64>( sample.mTimestampNs - mRecording.mStartedNs ) / kNanosecondsPerSecond;
            process[index] = static_cast<f64>( sample.mPrivateBytes ) / kBytesPerMegabyte;
            tracked[index] = static_cast<f64>( sample.mTrackedBytes ) / kBytesPerMegabyte;
            highest = glm::max( highest, glm::max( process[index], tracked[index] ) );
        }

        const auto count{ static_cast<int>( mSamples.size() ) };
        ImPlot::SetupAxes( MKT_LOC( "memory_capture_seconds" ).c_str(), "MB", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_None );
        ImPlot::SetupAxisLimits( ImAxis_Y1, 0.0, highest * 1.1, ImPlotCond_Always );

        if ( mSamples.back().mProcessAvailable ) {
            ImPlot::PlotLine( MKT_LOC( "memory_private_commit" ).c_str(), times.data(), process.data(), count );
        }

        ImPlot::PlotLine( MKT_LOC( "memory_tracked" ).c_str(), times.data(), tracked.data(), count );
        ImPlot::EndPlot();
    }

    auto StatsPanel::DrawLiveAllocations() -> void {
        ImGui::TextWrapped( "%s", MKT_LOC( "memory_capture_coverage" ).c_str() );
        memory::MemoryAllocationQuery query{
            .mOffset = mLiveOffset,
            .mKind = static_cast<memory::AllocationKind>( mHeapKind ),
            .mFilterKind = true,
        };
        const auto read{ [&] {
            mLiveAllocations.resize( kPageSize );
            const auto result{ memory::MemoryProfiler::GetLiveAllocations( { mLiveAllocations.data(), mLiveAllocations.size() }, query ) };
            mLiveAllocations.resize( result.mWritten );
            return result;
        } };
        auto result{ read() };

        // The list got shorter than where the page starts.
        if ( mLiveOffset != 0 && mLiveOffset >= result.mTotal ) {
            mLiveOffset = 0;
            query.mOffset = 0;
            result = read();
        }

        ImGui::BeginDisabled( mLiveOffset == 0 );

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "memory_previous" ).c_str() ) ) {
            mLiveOffset -= eastl::min( mLiveOffset, kPageSize );
        }

        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled( query.mOffset + result.mWritten >= result.mTotal );

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "memory_next" ).c_str() ) ) {
            mLiveOffset += kPageSize;
        }

        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::Text( "%zu / %zu", query.mOffset + result.mWritten, result.mTotal );

        constexpr eastl::array kColumns{
            ListColumn{ "memory_address", 12.0f },
            ListColumn{ "stats_allocations_live_bytes", 8.0f },
            ListColumn{ "memory_column_owner", 20.0f },
            ListColumn{ "memory_thread", 8.0f },
        };

        if ( !BeginList( "LiveAllocations", kColumns ) ) {
            return;
        }

        for ( const auto &allocation: mLiveAllocations ) {
            ImGui::TableNextRow();
            DrawCell( string::Format( "0x{:x}", allocation.mAddress ) );
            DrawCell( FormatMemory( allocation.mRequestedBytes ) );
            DrawCell( GetCategoryName( allocation.mCategory ) );
            DrawCell( string::Format( "{}", allocation.mThread ) );
        }

        ImGui::EndTable();
    }

    auto StatsPanel::DrawAllocationEvents() -> void {
        mEvents.resize( kPageSize );
        mEvents.resize( memory::MemoryProfiler::GetAllocationEvents( { mEvents.data(), mEvents.size() } ) );

        constexpr eastl::array kColumns{
            ListColumn{ "memory_operation", 8.0f },
            ListColumn{ "memory_address", 12.0f },
            ListColumn{ "stats_allocations_live_bytes", 8.0f },
            ListColumn{ "memory_column_owner", 20.0f },
            ListColumn{ "memory_thread", 8.0f },
        };

        if ( !BeginList( "AllocationEvents", kColumns ) ) {
            return;
        }

        for ( const auto &event: mEvents ) {
            if ( event.mAllocation.mKind != static_cast<memory::AllocationKind>( mHeapKind ) ) {
                continue;
            }

            ImGui::TableNextRow();
            DrawCell( MKT_LOC( event.mOperation == memory::MemoryAllocationOperation::eAllocate ? "memory_allocate" : "memory_free" ) );
            DrawCell( string::Format( "0x{:x}", event.mAllocation.mAddress ) );
            DrawCell( FormatMemory( event.mAllocation.mRequestedBytes ) );
            DrawCell( GetCategoryName( event.mAllocation.mCategory ) );
            DrawCell( string::Format( "{}", event.mThread ) );
        }

        ImGui::EndTable();
    }

    auto StatsPanel::DrawScopes() -> void {
        imgui::widget::SearchFilter( "##ScopeSearch", mScopeSearch, MKT_LOC( "memory_search_scopes" ), -1.0f );
        imgui::widget::TooltipText( MKT_LOC( "memory_scopes_help" ) );

        constexpr eastl::array kColumns{
            ListColumn{ "memory_scope", 30.0f },
            ListColumn{ "memory_allocated", 8.0f },
            ListColumn{ "memory_freed", 8.0f },
            ListColumn{ "memory_private_delta", 10.0f },
            ListColumn{ "memory_duration", 8.0f },
        };

        if ( !BeginList( "Scopes", kColumns ) ) {
            return;
        }

        for ( const auto &scope: mScopes ) {
            if ( !mScopeSearch.PassFilter( scope.mName.data() ) ) {
                continue;
            }

            ImGui::TableNextRow();
            DrawCell( scope.mName.data() );
            imgui::widget::ItemTooltip( "%s\n%s | %llu", scope.mName.data(), scope.mPhase.data(), static_cast<unsigned long long>( scope.mThread ) );
            DrawCell( FormatMemory( scope.mThreadAllocatedBytes ) );
            DrawCell( FormatMemory( scope.mThreadFreedBytes ) );
            DrawCell( scope.mProcessSampled ? FormatMemoryChange( scope.mPrivateBytes ) : eastl::string{ "-" } );
            DrawCell( string::Format( "{:.3f} ms", static_cast<f64>( scope.mDurationNs ) / kNanosecondsPerMillisecond ) );
        }

        ImGui::EndTable();
    }

}// namespace mikoto::editor
