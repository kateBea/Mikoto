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

#include <mutex>
#include <string>

#include <imgui.h>

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#include <Core/SystemStats.hh>

#include <Filesystem/CacheCleaner.hh>
#include <Filesystem/CacheDirectories.hh>
#include <Filesystem/FileSystem.hh>

#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Text/LocalizationService.hh>

#include <Threading/TaskService.hh>

#include <Application/CacheSettings.hh>
#include <Application/EditorState.hh>
#include <Application/PartColors.hh>
#include <Application/SettingsForm.hh>

#include <Diagnostics/MemoryOwners.hh>

namespace mikoto::editor {

    using filesystem::CacheDirectories;
    using filesystem::CacheKind;

    static constexpr core::u32 kLargestLimitGigabytes{ 200 };
    static constexpr core::u64 kBytesPerGigabyte{ core::u64{ 1 } << 30 };

    // The sizes are measured again after this long while the page is shown.
    static constexpr std::chrono::seconds kRefreshInterval{ 30 };

    // In font sizes.
    static constexpr core::f32 kTotalScale{ 1.7f };
    static constexpr core::f32 kBarHeight{ 1.0f };
    static constexpr core::f32 kColorSize{ 0.75f };

    // In pixels, between two parts of the bar.
    static constexpr core::f32 kGap{ 2.0f };

    struct CacheRow {
        core::cstr mLabelKey{};
        core::float3 mColor{};
        filesystem::Path mFolder{};

        // Whether clearing it costs only time: compiled scripts are in use, and materials name the
        // images extracted from models.
        bool mIsClearable{};
        filesystem::CacheUsage mUsage{};
    };

    struct CacheSettings::Report {
        std::mutex mMutex{};
        eastl::vector<CacheRow> mProject{};
        eastl::vector<CacheRow> mUser{};
        bool mIsMeasuring{};
    };

    static auto GetChild( const filesystem::Path &folder, eastl::string_view name ) -> filesystem::Path {
        return filesystem::Path{ folder.GetPathTyped<std::filesystem::path>() / std::string{ name.data(), name.size() } };
    }

    static auto MakeProjectRows( const filesystem::Path &cache ) -> eastl::vector<CacheRow> {
        if ( cache.IsEmpty() ) {
            return {};
        }

        const auto row{ [&]( const core::cstr label, const CacheKind kind, const core::float3 &color, const bool isClearable ) {
            return CacheRow{ .mLabelKey = label, .mColor = color, .mFolder = GetChild( cache, CacheDirectories::GetKindName( kind ) ), .mIsClearable = isClearable };
        } };

        return {
            row( "cache_models", CacheKind::eModels, part_color::kBlue, true ),
            row( "cache_textures", CacheKind::eTextures, part_color::kAmber, true ),
            row( "cache_thumbnails", CacheKind::eThumbnails, part_color::kGreen, true ),
            row( "cache_animations", CacheKind::eAnimations, part_color::kPink, true ),
            row( "cache_metadata", CacheKind::eMetadata, part_color::kTeal, true ),
            row( "cache_embedded", CacheKind::eEmbedded, part_color::kOrange, false ),
            row( "cache_scripts", CacheKind::eScripts, part_color::kViolet, false ),
        };
    }

    static auto MakeUserRows() -> eastl::vector<CacheRow> {
        const auto row{ []( const core::cstr label, const eastl::string_view folder, const core::float3 &color, const bool isClearable ) {
            return CacheRow{ .mLabelKey = label, .mColor = color, .mFolder = CacheDirectories::GetUserDirectory( folder ), .mIsClearable = isClearable };
        } };

        return {
            row( "cache_shaders", CacheDirectories::kShadersFolder, part_color::kBlue, true ),
            row( "cache_pipelines", CacheDirectories::kPipelinesFolder, part_color::kAmber, false ),
            row( "cache_shared", CacheDirectories::kSharedFolder, part_color::kGreen, false ),
            row( "cache_bundled_projects", CacheDirectories::kProjectsFolder, part_color::kPink, false ),
        };
    }

    // All kinds in one bar, each as wide as its share.
    static auto DrawBar( const eastl::span<const CacheRow> rows, const core::u64 total ) -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto minimum{ ImGui::GetCursorScreenPos() };
        const ImVec2 size{ glm::max( ImGui::GetContentRegionAvail().x, 1.0f ), fontSize * kBarHeight };
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->AddRectFilled( minimum, { minimum.x + size.x, minimum.y + size.y }, ImGui::GetColorU32( ImGuiCol_FrameBg ), ImGui::GetStyle().FrameRounding );
        ImGui::Dummy( size );
        auto x{ minimum.x };

        for ( const auto &row: rows ) {
            const auto width{ total == 0 ? 0.0f : size.x * static_cast<core::f32>( static_cast<core::f64>( row.mUsage.mBytes ) / static_cast<core::f64>( total ) ) };

            if ( width > kGap ) {
                draw->AddRectFilled( { x, minimum.y }, { x + width - kGap, minimum.y + size.y }, ImGui::GetColorU32( ImVec4{ row.mColor.x, row.mColor.y, row.mColor.z, 1.0f } ) );
            }

            x += width;
        }
    }

    // The kinds with their size. Returns the folder to clear, or an empty path.
    static auto DrawRows( const eastl::span<const CacheRow> rows ) -> filesystem::Path {
        filesystem::Path cleared{};

        if ( !ImGui::BeginTable( "##Kinds", 4, ImGuiTableFlags_NoSavedSettings ) ) {
            return cleared;
        }

        const auto fontSize{ ImGui::GetFontSize() };
        const auto &clear{ MKT_LOC( "cache_clear" ) };
        ImGui::TableSetupColumn( "Kind", ImGuiTableColumnFlags_WidthStretch, 2.0f );
        ImGui::TableSetupColumn( "Files", ImGuiTableColumnFlags_WidthStretch );
        ImGui::TableSetupColumn( "Size", ImGuiTableColumnFlags_WidthStretch );
        ImGui::TableSetupColumn( "Clear", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize( clear.c_str() ).x + ImGui::GetStyle().FramePadding.x * 2.0f );

        for ( const auto &row: rows ) {
            ImGui::PushID( row.mLabelKey );
            ImGui::TableNextRow();
            ImGui::TableNextColumn();

            // Its color in the bar.
            const auto edge{ fontSize * kColorSize };
            const auto corner{ ImGui::GetCursorScreenPos() };
            const auto top{ corner.y + ( ImGui::GetFrameHeight() - edge ) * 0.5f };
            ImGui::GetWindowDrawList()->AddRectFilled( { corner.x, top }, { corner.x + edge, top + edge }, ImGui::GetColorU32( ImVec4{ row.mColor.x, row.mColor.y, row.mColor.z, 1.0f } ), edge * 0.25f );
            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + fontSize * 1.2f );
            ImGui::AlignTextToFramePadding();
            imgui::widget::FittedText( MKT_LOC( row.mLabelKey ).c_str() );

            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled( "%s", string::Format( fmt::runtime( MKT_LOC( "cache_file_count" ).c_str() ), row.mUsage.mFiles ).c_str() );
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( FormatMemory( row.mUsage.mBytes ).c_str() );
            ImGui::TableNextColumn();

            if ( row.mIsClearable ) {
                ImGui::BeginDisabled( row.mUsage.mFiles == 0 );

                if ( ImGui::Button( clear.c_str() ) ) {
                    cleared = row.mFolder;
                }

                ImGui::EndDisabled();
            }

            ImGui::PopID();
        }

        ImGui::EndTable();
        return cleared;
    }

    /** Folders that lie in one. */
    struct CacheStore {
        filesystem::Path mFolder{};
        eastl::span<const CacheRow> mRows{};
        eastl::string mNote{}; /**< beside the total */
    };

    // Returns the folders to clear.
    static auto DrawStore( const CacheStore &store ) -> eastl::vector<filesystem::Path> {
        core::u64 total{};

        for ( const auto &row: store.mRows ) {
            total += row.mUsage.mBytes;
        }

        eastl::vector<filesystem::Path> cleared{};
        ImGui::PushID( store.mFolder.GetC_Str() );
        ImGui::PushFont( nullptr, ImGui::GetStyle().FontSizeBase * kTotalScale );
        ImGui::TextUnformatted( FormatMemory( total ).c_str() );
        ImGui::PopFont();

        if ( !store.mNote.empty() ) {
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled( "%s", store.mNote.c_str() );
        }

        // The buttons at the right end, below the total where there isn't room.
        const auto &style{ ImGui::GetStyle() };
        const auto &open{ MKT_LOC( "cache_open_folder" ) };
        const auto &clearAll{ MKT_LOC( "cache_clear_all" ) };
        const auto width{ ImGui::CalcTextSize( open.c_str() ).x + ImGui::CalcTextSize( clearAll.c_str() ).x + style.FramePadding.x * 4.0f + style.ItemSpacing.x };
        const auto right{ ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x };

        if ( ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <= right ) {
            ImGui::SameLine( ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - width );
        }

        if ( ImGui::Button( open.c_str() ) ) {
            ( void )filesystem::CreateIfNotExistsDirectory( store.mFolder );
            filesystem::OpenInExplorer( store.mFolder );
        }

        imgui::widget::TooltipText( store.mFolder.GetC_Str() );
        ImGui::SameLine();

        if ( ImGui::Button( clearAll.c_str() ) ) {
            for ( const auto &row: store.mRows ) {
                if ( row.mIsClearable ) {
                    cleared.push_back( row.mFolder );
                }
            }
        }

        imgui::widget::TooltipText( MKT_LOC( "cache_clear_all_help" ) );
        DrawBar( store.mRows, total );

        if ( auto folder{ DrawRows( store.mRows ) }; !folder.IsEmpty() ) {
            cleared.push_back( eastl::move( folder ) );
        }

        ImGui::PopID();
        return cleared;
    }

    auto CacheSettings::Refresh() -> void {
        if ( !mReport ) {
            mReport = eastl::make_shared<Report>();
        }

        {
            const std::lock_guard lock{ mReport->mMutex };

            if ( mReport->mIsMeasuring ) {
                return;
            }

            mReport->mIsMeasuring = true;
        }

        mMeasured = std::chrono::steady_clock::now();

        threading::TaskService::Get()->ExecuteWorkerTask( [report = mReport, cache = CacheDirectories::GetRoots().mCache] {
            auto project{ MakeProjectRows( cache ) };
            auto user{ MakeUserRows() };

            for ( auto *rows: { &project, &user } ) {
                for ( auto &row: *rows ) {
                    row.mUsage = filesystem::CacheCleaner::Measure( row.mFolder );
                }
            }

            const std::lock_guard lock{ report->mMutex };
            report->mProject = eastl::move( project );
            report->mUser = eastl::move( user );
            report->mIsMeasuring = false;
        } );
    }

    auto CacheSettings::Clear( eastl::vector<filesystem::Path> folders ) -> void {
        {
            const std::lock_guard lock{ mReport->mMutex };
            mReport->mIsMeasuring = true;
        }

        // Measured again on the next frame after the worker is done.
        mMeasured = {};
        threading::TaskService::Get()->ExecuteWorkerTask( [report = mReport, folders = eastl::move( folders )] {
            for ( const auto &folder: folders ) {
                ( void )filesystem::CacheCleaner::Clear( folder );
            }

            const std::lock_guard lock{ report->mMutex };
            report->mIsMeasuring = false;
        } );
    }

    auto CacheSettings::Draw( SettingsForm &form, core::u32 &limitGigabytes, core::u32 &memoryGigabytes ) -> void {
        eastl::vector<CacheRow> project{};
        eastl::vector<CacheRow> user{};
        eastl::vector<filesystem::Path> cleared{};
        bool isMeasuring{};

        // Only while the page is shown.
        form.Block( [&] {
            if ( !mReport || std::chrono::steady_clock::now() - mMeasured > kRefreshInterval ) {
                Refresh();
            }

            const std::lock_guard lock{ mReport->mMutex };
            project = mReport->mProject;
            user = mReport->mUser;
            isMeasuring = mReport->mIsMeasuring;
        } );

        const auto drawStore{ [&]( const CacheStore &store ) {
            ImGui::BeginDisabled( isMeasuring );

            if ( auto folders{ DrawStore( store ) }; !folders.empty() ) {
                cleared = eastl::move( folders );
            }

            ImGui::EndDisabled();
        } };

        form.Heading( "cache_project" );
        form.Block( [&] {
            const auto cache{ CacheDirectories::GetRoots().mCache };

            if ( cache.IsEmpty() ) {
                ImGui::TextDisabled( "%s", MKT_LOC( "preferences_project_required" ).c_str() );
                return;
            }

            drawStore( {
                .mFolder = cache,
                .mRows = project,
                .mNote = limitGigabytes == 0 ? eastl::string{} : string::Format( fmt::runtime( MKT_LOC( "cache_of_limit" ).c_str() ), limitGigabytes ),
            } );
        } );

        // Zero has a name.
        const auto drawGigabytes{ [&]( const core::cstr key, core::u32 &value, const core::u32 standard, const core::u32 largest, const core::cstr zeroKey, const core::cstr helpKey ) {
            const SettingCountRange range{
                .mMaximum = largest,
                .mFormat = value == 0 ? MKT_LOC( zeroKey ).c_str() : "%.0f GB",
            };
            ( void )form.Count( key, value, standard, range, helpKey );
        } };

        const auto mostMemory{ static_cast<core::u32>( core::GetMemoryState().mTotal / kBytesPerGigabyte ) };
        form.Heading( "cache_limits" );
        drawGigabytes( "cache_limit", limitGigabytes, EditorState::kDefaultCacheLimitGigabytes, kLargestLimitGigabytes, "cache_no_limit", "cache_limit_help" );
        drawGigabytes( "cache_import_memory", memoryGigabytes, 0, glm::max( mostMemory, 1u ), "cache_import_memory_automatic", "cache_import_memory_help" );

        form.Heading( "cache_user" );
        form.Block( [&] { drawStore( { .mFolder = CacheDirectories::GetUserRoot(), .mRows = user } ); } );

        if ( !cleared.empty() ) {
            Clear( eastl::move( cleared ) );
        }
    }
}// namespace mikoto::editor
