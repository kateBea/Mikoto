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


#include <filesystem>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <implot.h>

#include <Core/DateTime.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/TimeService.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>

#include <Math/Math.hh>

#include <Text/LocalizationService.hh>

#include <Application/RendererRows.hh>

#include <Panels/StatsPanel.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    // The history of a whole pool ( MemoryOwners::GetHistory ).
    static constexpr cstr kWholePool{ "/" };
    static constexpr usize kShownBlocks{ 5 };

    // A change that is worth a second look.
    static constexpr i64 kNoticeableChange{ 64 * 1024 * 1024 };

    // In font sizes.
    static constexpr f32 kBarHeight{ 1.6f };
    static constexpr f32 kBarGap{ 0.15f };
    static constexpr f32 kDotSize{ 0.65f };
    static constexpr f32 kShareHeight{ 0.45f };
    static constexpr f32 kDetailsHeight{ 10.5f };
    static constexpr f32 kRowPadding{ 0.25f };
    static constexpr f32 kColumnPadding{ 0.45f };
    static constexpr f32 kSmallestTable{ 12.0f };

    MKT_NODISCARD static auto GetColor( const MemoryOwner &owner ) -> ImU32 {
        return ImGui::GetColorU32( ImVec4{ owner.mColor.r, owner.mColor.g, owner.mColor.b, 1.0f } );
    }

    MKT_NODISCARD static auto GetShare( const u64 part, const u64 whole ) -> f32 {
        return whole ? static_cast<f32>( static_cast<f64>( part ) / static_cast<f64>( whole ) ) : 0.0f;
    }

    // The table and the details lie in boxes a little darker than the panel, with a thin edge.
    static constexpr int kBoxColorCount{ 3 };

    static auto PushBoxColors() -> void {
        const auto &field{ ImGui::GetStyleColorVec4( ImGuiCol_FrameBg ) };
        ImGui::PushStyleColor( ImGuiCol_ChildBg, ImLerp( ImGui::GetStyleColorVec4( ImGuiCol_WindowBg ), field, 0.4f ) );
        ImGui::PushStyleColor( ImGuiCol_Border, field );
        ImGui::PushStyleColor( ImGuiCol_TableBorderStrong, field );
    }

    // =================================================
    // Reading

    auto StatsPanel::CaptureMemory() -> void {
        memory::MemoryProfiler::GetSnapshot( mMemory );
        mOwners.Update( mMemory, mSystem.mUptime );
        mRecording = memory::MemoryProfiler::GetCaptureStatistics();
        mScopes.clear();
        mSamples.clear();

        if ( mRecording.mStartedNs != 0 ) {
            mScopes.resize( memory::kMemoryScopeCapacity );
            mScopes.resize( memory::MemoryProfiler::GetScopes( { mScopes.data(), mScopes.size() } ) );
            mSamples.resize( memory::kMemorySampleCapacity );
            mSamples.resize( memory::MemoryProfiler::GetSamples( { mSamples.data(), mSamples.size() } ) );
        }

        const auto elapsed{ mSystem.mUptime - mHeapTime };

        for ( usize kind{}; kind < memory::kAllocationKindCount; ++kind ) {
            const auto &counters{ mMemory.mHeap.mKinds[kind] };
            auto &rates{ mHeapRates[kind] };

            if ( mHeapTime > 0.0 && elapsed > 0.0 ) {
                rates.mAllocationsPerSecond = static_cast<f64>( counters.mAllocations - rates.mLastAllocations ) / elapsed;
                rates.mBytesPerSecond = static_cast<f64>( counters.mAllocatedBytes - rates.mLastBytes ) / elapsed;
            }

            rates.mLastAllocations = counters.mAllocations;
            rates.mLastBytes = counters.mAllocatedBytes;
            rates.mPeak = eastl::max( rates.mPeak, counters.mLiveBytes );
        }

        mHeapTime = mSystem.mUptime;
        const auto *owner{ mOwners.Find( mPool, mSelectedOwner ) };
        mLargestBlocks = owner ? mOwners.GetLargestBlocks( mPool, *owner, kShownBlocks ) : eastl::vector<MemoryBlock>{};
    }

    auto StatsPanel::SelectOwner( const eastl::string &name ) -> void {
        mSelectedOwner = name.empty() ? eastl::string{ kWholePool } : name;
        const auto *owner{ mOwners.Find( mPool, mSelectedOwner ) };
        mLargestBlocks = owner ? mOwners.GetLargestBlocks( mPool, *owner, kShownBlocks ) : eastl::vector<MemoryBlock>{};
    }

    // =================================================
    // Tab

    auto StatsPanel::DrawMemory() -> void {
        DrawMemoryPool();
        DrawMemoryBar();
        ImGui::Spacing();

        // Search, and what to compare with.
        const auto compare{ mOwners.IsComparing() ? string::Format( fmt::runtime( MKT_LOC( "memory_stop_comparing" ).c_str() ), mComparedSince )
                                                  : MKT_LOC( "memory_compare" ) };
        const auto width{ ImGui::CalcTextSize( compare.c_str() ).x + ImGui::GetStyle().FramePadding.x * 2.0f + ImGui::GetStyle().ItemSpacing.x };
        imgui::widget::SearchFilter( "##OwnerSearch", mOwnerSearch, MKT_LOC( "memory_search_owners" ), -width );
        ImGui::SameLine();

        if ( ImGui::Button( compare.c_str() ) ) {
            if ( mOwners.IsComparing() ) {
                mOwners.StopComparing();
            } else {
                mMemoryBaseline = mMemory;
                mOwners.StartComparing();
                const auto now{ DateTime::Now() };
                mComparedSince = string::Format( "{:02}:{:02}", now.GetHour(), now.GetMinute() );
            }
        }

        imgui::widget::TooltipText( MKT_LOC( "memory_compare_help" ) );

        // The table takes what the rest leaves.
        const auto &style{ ImGui::GetStyle() };
        const auto details{ ImGui::GetFontSize() * kDetailsHeight };
        const auto below{ details + ImGui::GetFrameHeightWithSpacing() * 2.0f + style.ItemSpacing.y * 2.0f };
        DrawOwners( glm::max( ImGui::GetContentRegionAvail().y - below, ImGui::GetFontSize() * kSmallestTable ) );

        PushBoxColors();

        if ( ImGui::BeginChild( "OwnerDetails", { 0.0f, details }, ImGuiChildFlags_Borders ) ) {
            DrawOwnerDetails();
        }

        ImGui::EndChild();
        ImGui::PopStyleColor( kBoxColorCount );
        DrawMemoryActions();

        if ( imgui::widget::Section( "memory_more_numbers" ) ) {
            DrawMemoryNumbers();
        }
    }

    auto StatsPanel::DrawMemoryPool() -> void {
        const auto &main{ MKT_LOC( "memory_pool_main" ) };
        const auto &graphics{ MKT_LOC( "memory_pool_graphics" ) };
        const eastl::array<imgui::widget::Segment, 2> pools{
            imgui::widget::Segment{ .mName = main.c_str() },
            imgui::widget::Segment{ .mName = graphics.c_str() },
        };
        auto pool{ static_cast<usize>( mPool ) };
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() };

        if ( imgui::widget::SegmentedControl( "Pool", pools, pool ) ) {
            mPool = static_cast<MemoryPool>( pool );
            SelectOwner( {} );
        }

        const auto used{ FormatMemory( mOwners.GetUsedBytes( mPool ) ) };
        const auto total{ mOwners.GetTotalBytes( mPool ) };
        const auto of{ total ? string::Format( fmt::runtime( MKT_LOC( "stats_of" ).c_str() ), FormatMemory( total ) ) : eastl::string{} };
        const auto spacing{ ImGui::GetStyle().ItemInnerSpacing.x };
        const auto usedWidth{ ImGui::CalcTextSize( used.c_str() ).x };
        const auto ofWidth{ spacing + ImGui::CalcTextSize( of.c_str() ).x };

        // At the right end. Where not all of it fits, what is used is what counts.
        ImGui::SameLine();
        const auto room{ ImGui::GetContentRegionAvail().x };
        const bool showsAll{ usedWidth + ofWidth <= room };
        ImGui::SetCursorPosX( ImGui::GetCursorPosX() + glm::max( room - usedWidth - ( showsAll ? ofWidth : 0.0f ), 0.0f ) );
        ImGui::AlignTextToFramePadding();
        imgui::widget::StrongText( used.c_str() );

        if ( showsAll ) {
            ImGui::SameLine( 0.0f, spacing );
            ImGui::TextDisabled( "%s", of.c_str() );
        }

        ImGui::Spacing();
    }

    // Everything that is held, a piece for each owner. A click picks one.
    auto StatsPanel::DrawMemoryBar() -> void {
        const auto owners{ mOwners.GetOwners( mPool ) };
        const auto start{ ImGui::GetCursorScreenPos() };
        const auto width{ ImGui::GetContentRegionAvail().x };
        const auto height{ ImGui::GetFontSize() * kBarHeight };
        const auto gap{ ImGui::GetFontSize() * kBarGap };
        const auto room{ width - gap * static_cast<f32>( owners.empty() ? 0 : owners.size() - 1 ) };
        auto *draw{ ImGui::GetWindowDrawList() };
        auto x{ start.x };

        for ( usize index{}; index < owners.size(); ++index ) {
            const auto &owner{ owners[index] };
            const auto size{ glm::max( room * GetShare( owner.mBytes, mOwners.GetUsedBytes( mPool ) ), 1.0f ) };
            const ImVec2 minimum{ x, start.y };
            const ImVec2 maximum{ x + size, start.y + height };
            draw->AddRectFilled( minimum, maximum, GetColor( owner ), ImGui::GetStyle().FrameRounding * 0.5f );

            ImGui::PushID( static_cast<int>( index ) );
            imgui::widget::PlacedButton( "Owner", minimum, maximum );
            imgui::widget::ItemTooltip( "%s, %s", owner.mTitle.c_str(), FormatMemory( owner.mBytes ).c_str() );

            if ( ImGui::IsItemActivated() ) {
                SelectOwner( owner.mName );
            }

            ImGui::PopID();
            x = maximum.x + gap;
        }

        ImGui::Dummy( { width, height } );
    }

    auto StatsPanel::DrawOwners( const f32 height ) -> void {
        constexpr ImGuiTableFlags kFlags{ ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_NoSavedSettings };

        const auto roomForOwners{ ImGui::GetContentRegionAvail().x };
        PushBoxColors();
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_CellPadding, ImVec2{ ImGui::GetFontSize() * kColumnPadding, ImGui::GetFontSize() * kRowPadding } };
        const bool isOpen{ ImGui::BeginTable( "Owners", 5, kFlags, { 0.0f, height } ) };
        ImGui::PopStyleColor( kBoxColorCount );

        if ( !isOpen ) {
            return;
        }

        ImGui::TableSetupScrollFreeze( 0, 1 );

        // The numbers take what they need, and the names get the rest: in a narrow panel the shares give way to them.
        // Without a comparison there is no change to show.
        static constexpr f32 kRoomForShares{ 26.0f }; /**< in font sizes */
        const auto shares{ roomForOwners < ImGui::GetFontSize() * kRoomForShares ? ImGuiTableColumnFlags_Disabled : ImGuiTableColumnFlags_None };
        const auto number{ []( const cstr titleKey, const cstr widest, const ImGuiTableColumnFlags flags = ImGuiTableColumnFlags_None ) {
            const auto &title{ MKT_LOC( titleKey ) };
            const auto width{ glm::max( ImGui::CalcTextSize( title.c_str() ).x, ImGui::CalcTextSize( widest ).x ) };
            ImGui::TableSetupColumn( title.c_str(), ImGuiTableColumnFlags_WidthFixed | flags, width );
        } };
        ImGui::TableSetupColumn( MKT_LOC( "memory_column_owner" ).c_str(), ImGuiTableColumnFlags_WidthStretch, 4.0f );
        number( "memory_column_used", "888.8 MB" );
        ImGui::TableSetupColumn( MKT_LOC( "memory_column_share" ).c_str(), ImGuiTableColumnFlags_WidthStretch | shares, 1.0f );
        number( "memory_column_blocks", "88888" );
        number( "memory_column_change", "+888.8 MB", mOwners.IsComparing() ? ImGuiTableColumnFlags_None : ImGuiTableColumnFlags_Disabled );
        DrawNumberTitles();

        // Shares are of the largest, so that small ones can still be told apart.
        const auto owners{ mOwners.GetOwners( mPool ) };
        u64 largest{};

        for ( const auto &owner: owners ) {
            largest = eastl::max( largest, owner.mBytes );
        }

        for ( const auto &owner: owners ) {
            DrawOwner( owner, largest, false );
        }

        ImGui::EndTable();
    }

    auto StatsPanel::DrawOwner( const MemoryOwner &owner, const u64 largest, const bool isPart ) -> void {
        const bool isSearching{ mOwnerSearch.IsActive() };
        const auto isFound{ [&]( const MemoryOwner &candidate ) { return mOwnerSearch.PassFilter( candidate.mTitle.c_str() ); } };
        const bool hasFoundPart{ isSearching && eastl::any_of( owner.mParts.begin(), owner.mParts.end(), isFound ) };

        if ( isSearching && !isFound( owner ) && !hasFoundPart ) {
            return;
        }

        // One part says no more than its owner.
        const bool hasParts{ owner.mParts.size() > 1 };
        auto flags{ ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick };
        flags |= hasParts ? ImGuiTreeNodeFlags_None : ImGuiTreeNodeFlags_Leaf;
        flags |= mSelectedOwner == owner.mName ? ImGuiTreeNodeFlags_Selected : ImGuiTreeNodeFlags_None;

        if ( hasFoundPart ) {
            ImGui::SetNextItemOpen( true );
        }

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const bool isOpen{ ImGui::TreeNodeEx( ( "##" + owner.mName ).c_str(), flags ) };

        if ( ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen() ) {
            SelectOwner( mSelectedOwner == owner.mName ? eastl::string{} : owner.mName );
        }

        // Its color, then its name. Parts have their owner's, so theirs is left out.
        ImGui::SameLine( 0.0f, 0.0f );
        const auto dot{ ImGui::GetFontSize() * kDotSize };
        const auto cursor{ ImGui::GetCursorScreenPos() };
        const ImVec2 corner{ cursor.x, cursor.y + ( ImGui::GetTextLineHeight() - dot ) * 0.5f };

        if ( !isPart ) {
            ImGui::GetWindowDrawList()->AddRectFilled( corner, { corner.x + dot, corner.y + dot }, GetColor( owner ), dot * 0.2f );
        }

        ImGui::Dummy( { dot, ImGui::GetTextLineHeight() } );
        ImGui::SameLine();
        imgui::widget::FittedText( owner.mTitle.c_str() );

        ImGui::TableNextColumn();
        RendererMetricValue( FormatMemory( owner.mBytes ).c_str() );

        ImGui::TableNextColumn();
        const auto bar{ ImGui::GetCursorScreenPos() };
        const auto width{ ImGui::GetContentRegionAvail().x };
        const auto height{ ImGui::GetFontSize() * kShareHeight };
        const auto top{ bar.y + ( ImGui::GetTextLineHeight() - height ) * 0.5f };
        ImGui::GetWindowDrawList()->AddRectFilled( { bar.x, top }, { bar.x + width, top + height }, ImGui::GetColorU32( ImGuiCol_FrameBg ), height * 0.3f );
        ImGui::GetWindowDrawList()->AddRectFilled( { bar.x, top }, { bar.x + glm::max( width * GetShare( owner.mBytes, largest ), 1.0f ), top + height },
            GetColor( owner ), height * 0.3f );

        ImGui::TableNextColumn();
        RendererMetricValue( owner.mHasBlocks ? FormatCount( owner.mBlocks ).c_str() : "-" );

        ImGui::TableNextColumn();

        if ( mOwners.IsComparing() ) {
            const auto change{ mOwners.GetChange( mPool, owner ) };
            const bool isNoticeable{ change >= kNoticeableChange };
            ImGui::PushStyleColor( ImGuiCol_Text, isNoticeable ? imgui::GetColor( imgui::ThemeColor::eWarning ) : ImGui::GetStyleColorVec4( ImGuiCol_Text ) );
            RendererMetricValue( change == 0 ? "-" : FormatMemoryChange( change ).c_str() );
            ImGui::PopStyleColor();
        }

        if ( !isOpen ) {
            return;
        }

        if ( hasParts ) {
            for ( const auto &part: owner.mParts ) {
                DrawOwner( part, largest, true );
            }
        }

        ImGui::TreePop();
    }

    // How the picked owner changed over time, and its largest pieces.
    auto StatsPanel::DrawOwnerDetails() -> void {
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_CellPadding, ImVec2{ ImGui::GetFontSize() * kColumnPadding, ImGui::GetStyle().CellPadding.y } };

        if ( !ImGui::BeginTable( "Details", 2, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoSavedSettings ) ) {
            return;
        }

        const auto *owner{ mOwners.Find( mPool, mSelectedOwner ) };
        const auto history{ mOwners.GetHistory( mPool, mSelectedOwner ) };

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        imgui::widget::StrongText( owner ? owner->mTitle.c_str() : MKT_LOC( "memory_everything" ).c_str() );

        const auto plotHeight{ ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeightWithSpacing() - ImGui::GetStyle().CellPadding.y };
        ImPlot::PushStyleColor( ImPlotCol_PlotBg, ImGui::GetStyleColorVec4( ImGuiCol_FrameBg ) );
        ImPlot::PushStyleVar( ImPlotStyleVar_PlotBorderSize, 0.0f );
        ImPlot::PushStyleVar( ImPlotStyleVar_PlotPadding, ImVec2{} );
        ImPlot::PushStyleVar( ImPlotStyleVar_PlotMinSize, ImVec2{} );

        if ( !history.empty() && ImPlot::BeginPlot( "##OwnerHistory", { -1.0f, plotHeight }, ImPlotFlags_CanvasOnly | ImPlotFlags_NoInputs ) ) {
            constexpr ImPlotAxisFlags kHidden{ ImPlotAxisFlags_NoDecorations };
            const auto highest{ glm::max( *eastl::max_element( history.begin(), history.end() ), 1.0f ) };
            ImPlot::SetupAxes( nullptr, nullptr, kHidden, kHidden );
            ImPlot::SetupAxesLimits( 0.0, static_cast<f64>( MemoryOwners::kHistoryLength - 1 ), 0.0, highest * 1.15f, ImPlotCond_Always );

            // The newest is at the right end from the start.
            ImPlotSpec line{};
            line.LineWeight = 2.0f;
            line.FillAlpha = 0.35f;
            line.Flags = ImPlotLineFlags_Shaded;
            line.LineColor = owner ? ImVec4{ owner->mColor.r, owner->mColor.g, owner->mColor.b, 1.0f } : ImGui::GetStyleColorVec4( ImGuiCol_Text );
            line.FillColor = line.LineColor;
            ImPlot::PlotLine( "##History", history.data(), static_cast<int>( history.size() ), 1.0, static_cast<f64>( MemoryOwners::kHistoryLength - history.size() ), line );
            ImPlot::EndPlot();
        }

        ImPlot::PopStyleVar( 3 );
        ImPlot::PopStyleColor();

        // The two ends of the time.
        ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
        ImGui::TextUnformatted( MKT_LOC( "memory_history_start" ).c_str() );
        ImGui::SameLine();
        RendererMetricValue( MKT_LOC( "memory_history_end" ).c_str() );
        ImGui::PopStyleColor();

        ImGui::TableNextColumn();
        ImGui::TextDisabled( "%s", MKT_LOC( "memory_largest_blocks" ).c_str() );

        for ( const auto &block: mLargestBlocks ) {
            const auto size{ FormatMemory( block.mBytes ) };
            const auto room{ ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize( size.c_str() ).x - ImGui::GetStyle().ItemSpacing.x };
            const auto start{ ImGui::GetCursorScreenPos() };

            // Of a path its file, and long names end where their size starts.
            const auto folder{ block.mName.rfind( '/' ) };
            const auto name{ block.mName.empty() ? eastl::string{ "-" } : folder == eastl::string::npos ? block.mName : block.mName.substr( folder + 1 ) };
            ImGui::PushClipRect( start, { start.x + glm::max( room, 0.0f ), start.y + ImGui::GetTextLineHeight() }, true );
            ImGui::TextUnformatted( name.c_str() );
            ImGui::PopClipRect();
            imgui::widget::TooltipText( block.mName );
            ImGui::SameLine();
            ImGui::SetCursorScreenPos( { start.x + glm::max( room, 0.0f ), start.y } );
            RendererMetricValue( size.c_str() );
        }

        if ( mLargestBlocks.empty() ) {
            const bool needsRecording{ owner && owner->mHasBlocks && mPool == MemoryPool::eMain && !mRecording.mCapturing };
            ImGui::TextWrapped( "%s", MKT_LOC( !owner ? "memory_pick_owner" : needsRecording ? "memory_record_for_blocks" : "memory_no_blocks" ).c_str() );
        }

        ImGui::EndTable();
    }

    // =================================================
    // Recording and files

    auto StatsPanel::ToggleRecording() -> void {
        if ( mRecording.mCapturing ) {
            memory::MemoryProfiler::StopCapture();
            mHasMemoryError = false;
            mTab = Tab::eRecording;
        } else {
            mHasMemoryError = !memory::MemoryProfiler::StartCapture( "Editor capture" );
            mLiveOffset = 0;
        }

        mRecording = memory::MemoryProfiler::GetCaptureStatistics();
    }

    auto StatsPanel::ExportSnapshot() -> void {
        if ( const auto path{ filesystem::SaveFileDialog( "MemorySnapshot.csv", { { "CSV", "csv" } } ) }; !path.IsEmpty() ) {
            mHasMemoryError = !memory::MemoryProfiler::ExportSnapshotCSV( path.GetPathTyped<std::filesystem::path>(), mMemory );
        }
    }

    auto StatsPanel::ExportRecording() -> void {
        if ( const auto path{ filesystem::SaveFileDialog( "MemoryCapture.json", { { "JSON", "json" } } ) }; !path.IsEmpty() ) {
            mHasMemoryError = !memory::MemoryProfiler::ExportCaptureJSON( path.GetPathTyped<std::filesystem::path>() );
        }
    }

    auto StatsPanel::DrawMemoryActions() -> void {
        const auto &label{ MKT_LOC( mRecording.mCapturing ? "memory_stop_recording" : "memory_start_recording" ) };
        const auto *icon{ mRecording.mCapturing ? ICON_MD_STOP : ICON_MD_FIBER_MANUAL_RECORD };

        if ( imgui::widget::IconLabelButton( "Record", icon, label, false, { 0.0f, ImGui::GetFrameHeight() }, imgui::GetColor( imgui::ThemeColor::eError ) ) ) {
            ToggleRecording();
        }

        imgui::widget::TooltipText( MKT_LOC( "memory_recording_help" ) );
        ImGui::SameLine();

        if ( mHasMemoryError ) {
            ImGui::PushStyleColor( ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eError ) );
            ImGui::TextUnformatted( MKT_LOC( "memory_operation_failed" ).c_str() );
            ImGui::PopStyleColor();
            ImGui::SameLine();
        }

        if ( mTab == Tab::eRecording ) {
            ImGui::BeginDisabled( mRecording.mCapturing );

            if ( ImGui::Button( imgui::widget::LocalizedLabel( "memory_clear_capture" ).c_str() ) ) {
                ( void )memory::MemoryProfiler::ClearCapture();
                mRecording = memory::MemoryProfiler::GetCaptureStatistics();
                mLiveOffset = 0;
                mSamples.clear();
                mScopes.clear();
            }

            ImGui::EndDisabled();
            ImGui::SameLine();
        }

        // At the right end.
        const auto exporting{ imgui::widget::LocalizedLabel( "memory_export" ) };
        const auto width{ ImGui::CalcTextSize( exporting.c_str(), nullptr, true ).x + ImGui::GetStyle().FramePadding.x * 2.0f };
        ImGui::SetCursorPosX( ImGui::GetCursorPosX() + glm::max( ImGui::GetContentRegionAvail().x - width, 0.0f ) );

        if ( ImGui::Button( exporting.c_str() ) ) {
            ImGui::OpenPopup( "Export" );
        }

        if ( ImGui::BeginPopup( "Export" ) ) {
            if ( ImGui::MenuItem( MKT_LOC( "memory_export_owners" ).c_str() ) ) {
                ExportSnapshot();
            }

            ImGui::BeginDisabled( mRecording.mCapturing || mRecording.mStartedNs == 0 );

            if ( ImGui::MenuItem( MKT_LOC( "memory_export_recording" ).c_str() ) ) {
                ExportRecording();
            }

            ImGui::EndDisabled();
            ImGui::EndPopup();
        }
    }

    // What the system and the engine's heap say.
    auto StatsPanel::DrawMemoryNumbers() -> void {
        const auto &unavailable{ MKT_LOC( "stats_unavailable" ) };
        const auto drawRow{ [&]( const cstr nameKey, const u64 bytes, const bool isKnown, const cstr helpKey = nullptr ) {
            RendererMetricRow( MKT_LOC( nameKey ).c_str(), isKnown ? FormatMemory( bytes ).c_str() : unavailable.c_str(), helpKey ? MKT_LOC( helpKey ).c_str() : nullptr );
        } };

        if ( BeginRendererRows( "SystemMemory" ) ) {
            const auto &process{ mMemory.mProcess };
            drawRow( "memory_private_commit", process.mPrivateBytes, process.mAvailable );
            drawRow( "stats_process_ram_resident", mSystem.mProcessRam, true );
            drawRow( "stats_available_system_ram", mSystem.mAvailableRam, mSystem.mTotalRam > 0 );
            drawRow( "stats_total_system_ram", mSystem.mTotalRam, mSystem.mTotalRam > 0 );
            drawRow( "stats_process_vram_local", mSystem.mProcessVram, mSystem.mHasGpuMemory );
            drawRow( "stats_process_gpu_shared_ram", mSystem.mProcessSharedRam, mSystem.mHasGpuMemory );
            drawRow( "stats_gpu_usage_backend_estimate", mSystem.mGpuHeap, !mSystem.mGpu.empty(), "stats_backend_dependent_heap_accounting_this_is_not_the_process_vram" );
            EndNumberTable();
        }

        DrawHeapKind();
        DrawHeapNumbers();
        DrawHeapSizes();
    }

}// namespace mikoto::editor
