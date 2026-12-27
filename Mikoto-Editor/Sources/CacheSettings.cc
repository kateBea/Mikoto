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
#include <Application/PropertyWidgets.hh>

namespace mikoto::editor {

    using filesystem::CacheDirectories;
    using filesystem::CacheKind;

    static constexpr core::i32 kMaxLimitGigabytes{ 200 };
    static constexpr core::f64 kBytesPerMegabyte{ 1024.0 * 1024.0 };
    static constexpr core::u64 kBytesPerGigabyte{ core::u64{ 1 } << 30 };

    // The sizes are measured again after this long while the page is shown.
    static constexpr std::chrono::seconds kRefreshInterval{ 30 };

    struct CacheRow {
        core::cstr mLabelKey{};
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

        const auto row{ [&]( core::cstr label, CacheKind kind, bool isClearable ) {
            return CacheRow{ .mLabelKey = label, .mFolder = GetChild( cache, CacheDirectories::GetKindName( kind ) ), .mIsClearable = isClearable };
        } };

        return {
            row( "cache_models", CacheKind::eModels, true ),
            row( "cache_textures", CacheKind::eTextures, true ),
            row( "cache_thumbnails", CacheKind::eThumbnails, true ),
            row( "cache_animations", CacheKind::eAnimations, true ),
            row( "cache_metadata", CacheKind::eMetadata, true ),
            row( "cache_embedded", CacheKind::eEmbedded, false ),
            row( "cache_scripts", CacheKind::eScripts, false ),
        };
    }

    static auto MakeUserRows() -> eastl::vector<CacheRow> {
        const auto row{ []( core::cstr label, eastl::string_view folder, bool isClearable ) {
            return CacheRow{ .mLabelKey = label, .mFolder = CacheDirectories::GetUserDirectory( folder ), .mIsClearable = isClearable };
        } };

        return {
            row( "cache_shaders", CacheDirectories::kShadersFolder, true ),
            row( "cache_pipelines", CacheDirectories::kPipelinesFolder, false ),
            row( "cache_shared", CacheDirectories::kSharedFolder, false ),
            row( "cache_bundled_projects", CacheDirectories::kProjectsFolder, false ),
        };
    }

    // Draws a table of folders; returns the folder to clear, or an empty path.
    static auto DrawRows( core::cstr id, const eastl::vector<CacheRow> &rows ) -> filesystem::Path {
        filesystem::Path cleared{};

        if ( !ImGui::BeginTable( id, 4, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp ) ) {
            return cleared;
        }

        ImGui::TableSetupColumn( MKT_LOC( "cache_kind" ).c_str(), ImGuiTableColumnFlags_WidthStretch );
        ImGui::TableSetupColumn( MKT_LOC( "cache_files" ).c_str(), ImGuiTableColumnFlags_WidthFixed );
        ImGui::TableSetupColumn( MKT_LOC( "cache_size" ).c_str(), ImGuiTableColumnFlags_WidthFixed );
        ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed );
        ImGui::TableHeadersRow();

        for ( const auto &row: rows ) {
            ImGui::PushID( row.mLabelKey );
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( MKT_LOC( row.mLabelKey ).c_str() );
            ImGui::TableNextColumn();
            ImGui::Text( "%zu", row.mUsage.mFiles );
            ImGui::TableNextColumn();
            ImGui::Text( "%.1f MB", static_cast<core::f64>( row.mUsage.mBytes ) / kBytesPerMegabyte );
            ImGui::TableNextColumn();

            if ( row.mIsClearable ) {
                ImGui::BeginDisabled( row.mUsage.mFiles == 0 );

                if ( ImGui::SmallButton( MKT_LOC( "cache_clear" ).c_str() ) ) {
                    cleared = row.mFolder;
                }

                ImGui::EndDisabled();
            }

            ImGui::PopID();
        }

        ImGui::EndTable();
        return cleared;
    }

    static auto DrawOpenFolder( const filesystem::Path &folder ) -> void {
        ImGui::PushID( folder.GetC_Str() );

        if ( ImGui::Button( MKT_LOC( "cache_open_folder" ).c_str() ) ) {
            ( void )filesystem::CreateIfNotExistsDirectory( folder );
            filesystem::OpenInExplorer( folder );
        }

        ImGui::PopID();
        ImGui::SameLine();
        ImGui::TextDisabled( "%s", folder.GetC_Str() );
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

    auto CacheSettings::Draw( core::u32 &limitGigabytes, core::u32 &memoryGigabytes ) -> bool {
        if ( !mReport || std::chrono::steady_clock::now() - mMeasured > kRefreshInterval ) {
            Refresh();
        }

        eastl::vector<CacheRow> project{};
        eastl::vector<CacheRow> user{};
        bool isMeasuring{};

        {
            const std::lock_guard lock{ mReport->mMutex };
            project = mReport->mProject;
            user = mReport->mUser;
            isMeasuring = mReport->mIsMeasuring;
        }

        filesystem::Path cleared{};
        ImGui::BeginDisabled( isMeasuring );
        ImGui::SeparatorText( MKT_LOC( "cache_project" ).c_str() );

        if ( const auto cache{ CacheDirectories::GetRoots().mCache }; cache.IsEmpty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "preferences_project_required" ).c_str() );
        }
        else {
            cleared = DrawRows( "##ProjectCache", project );
            DrawOpenFolder( cache );
        }

        auto limit{ static_cast<core::i32>( limitGigabytes ) };
        bool changed{ ImGui::SliderInt( PropertyLabel( imgui::widget::LocalizedLabel( "cache_limit" ) ).c_str(), &limit, 0, kMaxLimitGigabytes,
            limit == 0 ? MKT_LOC( "cache_no_limit" ).c_str() : "%d GB", ImGuiSliderFlags_AlwaysClamp ) };
        limitGigabytes = static_cast<core::u32>( limit );
        ImGui::TextWrapped( "%s", MKT_LOC( "cache_limit_help" ).c_str() );

        auto memory{ static_cast<core::i32>( memoryGigabytes ) };
        const auto mostMemory{ static_cast<core::i32>( core::GetMemoryState().mTotal / kBytesPerGigabyte ) };
        changed |= ImGui::SliderInt( PropertyLabel( imgui::widget::LocalizedLabel( "cache_import_memory" ) ).c_str(), &memory, 0, glm::max( mostMemory, 1 ),
            memory == 0 ? MKT_LOC( "cache_import_memory_automatic" ).c_str() : "%d GB", ImGuiSliderFlags_AlwaysClamp );
        memoryGigabytes = static_cast<core::u32>( memory );
        ImGui::TextWrapped( "%s", MKT_LOC( "cache_import_memory_help" ).c_str() );

        ImGui::SeparatorText( MKT_LOC( "cache_user" ).c_str() );

        if ( const auto folder{ DrawRows( "##UserCache", user ) }; !folder.IsEmpty() ) {
            cleared = folder;
        }

        DrawOpenFolder( CacheDirectories::GetUserRoot() );
        ImGui::TextWrapped( "%s", MKT_LOC( "cache_help" ).c_str() );
        ImGui::EndDisabled();

        if ( !cleared.IsEmpty() ) {
            {
                const std::lock_guard lock{ mReport->mMutex };
                mReport->mIsMeasuring = true;
            }

            // Measured again on the next frame after the worker is done.
            mMeasured = {};
            threading::TaskService::Get()->ExecuteWorkerTask( [report = mReport, cleared] {
                ( void )filesystem::CacheCleaner::Clear( cleared );
                const std::lock_guard lock{ report->mMutex };
                report->mIsMeasuring = false;
            } );
        }

        return changed;
    }
}// namespace mikoto::editor
