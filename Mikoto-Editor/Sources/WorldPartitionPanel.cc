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

#include <imgui.h>

#include <ankerl/unordered_dense.h>

#include <Text/LocalizationService.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/SceneCamera.hh>
#include <Scene/World.hh>
#include <Scene/WorldPartition.hh>

#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/SceneUndo.hh>

#include <Panels/WorldPartitionPanel.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    // Preview: the cells within this many cells of the camera's, on a square map.
    static constexpr i32 kPreviewReach{ 4 };
    static constexpr f32 kPreviewMaximumSize{ 360.0f };
    static constexpr f32 kCameraMarkerRadius{ 4.0f };
    static constexpr f32 kRingThickness{ 1.5f };
    static constexpr i32 kRingSegments{ 64 };

    static constexpr f32 kMovedMarkerRadius{ 3.0f };

    WorldPartitionPanel::WorldPartitionPanel( const WorldPartitionPanelCreateInfo &info )
        : Panel{ "World Partition", "Panel", info.mGroup, info.mIsToggleable },
          mEditorState{ info.mState } {
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_GRID_ON, mPanelName );
        mPanelIsVisible = false;
    }

    auto WorldPartitionPanel::OnRender( core::f32 timeStep ) -> void {
        MKT_BEGIN_PROFILER();
        ( void )timeStep;

        if ( !mPanelIsVisible ) {
            return;
        }

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) ) {
            ImGui::End();
            return;
        }

        mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows );
        mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows );

        if ( mEditorState->mActiveScene ) {
            DrawSettings();
            DrawCook();
            DrawGrovePictures();
            DrawStatistics();
            DrawPreview();
        }

        ImGui::End();
    }

    auto WorldPartitionPanel::DrawSettings() -> void {
        auto &world{ *mEditorState->mActiveScene };
        auto settings{ world.GetPartitionSettings() };
        bool changed{};

        changed |= DrawSwitchProperty( MKT_LOC( "world_partition_enabled" ), settings.mEnabled );

        ImGui::BeginDisabled( !settings.mEnabled );
        changed |= ImGui::InputDouble( PropertyLabel( MKT_LOC( "world_partition_cell_size" ) ).c_str(), &settings.mCellSize, 0.0, 0.0, "%.0f m" );
        changed |= ImGui::InputDouble( PropertyLabel( MKT_LOC( "world_partition_load_radius" ) ).c_str(), &settings.mLoadRadius, 0.0, 0.0, "%.0f m" );
        changed |= ImGui::InputDouble( PropertyLabel( MKT_LOC( "world_partition_unload_radius" ) ).c_str(), &settings.mUnloadRadius, 0.0, 0.0, "%.0f m" );
        changed |= ImGui::InputScalar( PropertyLabel( MKT_LOC( "world_partition_cells_per_frame" ) ).c_str(), ImGuiDataType_U32, &settings.mCellsPerFrame );
        changed |= DrawSwitchProperty( MKT_LOC( "world_partition_far" ), settings.mFarCardsEnabled );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "world_partition_far_help" ).c_str() );

        ImGui::BeginDisabled( !settings.mFarCardsEnabled );
        changed |= ImGui::InputDouble( PropertyLabel( MKT_LOC( "world_partition_far_radius" ) ).c_str(), &settings.mFarRadius, 0.0, 0.0, "%.0f m" );
        ImGui::EndDisabled();
        ImGui::EndDisabled();

        if ( changed ) {
            EditSceneSettings( *mEditorState, MKT_LOC( "undo_world_partition" ), [&settings]( scene::World &partitioned ) {
                partitioned.SetPartitionSettings( settings );
            } );
        }

        ImGui::TextDisabled( "%s", MKT_LOC( "world_partition_editor_note" ).c_str() );
    }

    auto WorldPartitionPanel::DrawCook() -> void {
        auto &world{ *mEditorState->mActiveScene };
        const auto &path{ mEditorState->mActiveScenePath };

        ImGui::SeparatorText( MKT_LOC( "world_partition_cook" ).c_str() );
        ImGui::BeginDisabled( path.IsEmpty() || !world.GetPartitionSettings().mEnabled || mEditorState->mRuntimeActive );

        // Cells are cut from the live world, so the scene is saved first and both match.
        if ( ImGui::Button( MKT_LOC( "world_partition_cook_button" ).c_str() ) ) {
            try {
                const auto target{ world.GetSavePath( path ) };
                world.Serialize( target );

                const auto cells{ scene::WorldPartition::Cook( world, target ) };
                mCookStatus = string::Format( fmt::runtime( MKT_LOC( "world_partition_cook_done" ).c_str() ), cells );
            } catch ( const std::exception &error ) {
                mCookStatus = error.what();
            }
        }

        ImGui::EndDisabled();

        if ( path.IsEmpty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "world_partition_cook_unsaved" ).c_str() );
        }

        if ( !mCookStatus.empty() ) {
            ImGui::TextWrapped( "%s", mCookStatus.c_str() );
        }

        ImGui::TextDisabled( "%s", MKT_LOC( "world_partition_cook_note" ).c_str() );
    }

    auto WorldPartitionPanel::DrawGrovePictures() -> void {
        auto &world{ *mEditorState->mActiveScene };
        const auto &path{ mEditorState->mActiveScenePath };
        const auto settings{ world.GetPartitionSettings() };
        auto &pictures{ mEditorState->mGrovePictures };

        ImGui::SeparatorText( MKT_LOC( "world_partition_groves" ).c_str() );

        if ( pictures.IsRunning() ) {
            const auto done{ pictures.GetDone() };
            const auto count{ pictures.GetCount() };
            ImGui::ProgressBar( as<f32>( done ) / as<f32>( count ), { ImGui::GetContentRegionAvail().x, 0.0f }, string::Format( "{} / {}", done, count ).c_str() );

            if ( ImGui::Button( MKT_LOC( "editor_status_cancel_task" ).c_str() ) ) {
                pictures.Cancel();
            }
        }
        else {
            ImGui::BeginDisabled( path.IsEmpty() || !settings.mEnabled || !settings.mFarCardsEnabled || mEditorState->mRuntimeActive );

            if ( ImGui::Button( MKT_LOC( "world_partition_groves_button" ).c_str() ) ) {
                pictures.Start( world, scene::WorldPartition::GetCookDirectory( world.GetSavePath( path ) ) );
            }

            ImGui::EndDisabled();
        }

        ImGui::TextDisabled( "%s", MKT_LOC( "world_partition_groves_note" ).c_str() );
    }

    auto WorldPartitionPanel::DrawStatistics() -> void {
        const auto &partition{ mEditorState->mActiveScene->GetPartition() };

        if ( !partition.IsBuilt() ) {
            return;
        }

        const auto &statistics{ partition.GetStatistics() };
        ImGui::SeparatorText( MKT_LOC( "world_partition_statistics" ).c_str() );
        ImGui::TextUnformatted( string::Format( fmt::runtime( MKT_LOC( "world_partition_statistics_cells" ).c_str() ),
            statistics.mLoadedCells, statistics.mCells, statistics.mPendingLoads ).c_str() );
        ImGui::TextUnformatted( string::Format( fmt::runtime( MKT_LOC( "world_partition_statistics_actors" ).c_str() ),
            statistics.mStreamedActors, statistics.mLastUpdateMilliseconds ).c_str() );
        ImGui::TextUnformatted( string::Format( fmt::runtime( MKT_LOC( "world_partition_statistics_moved" ).c_str() ), statistics.mMovedActors ).c_str() );
    }

    // Top-down map of the cells around the camera: the cells within the load radius of the
    // camera are the ones a source there loads; numbers count the streamed hierarchies.
    auto WorldPartitionPanel::DrawPreview() -> void {
        ImGui::SeparatorText( MKT_LOC( "world_partition_preview" ).c_str() );
        DrawSwitchProperty( MKT_LOC( "world_partition_preview_toggle" ), mPreview );

        const auto *camera{ mEditorState->mActiveCamera };

        if ( !mPreview || !camera ) {
            return;
        }

        const auto &world{ *mEditorState->mActiveScene };
        auto settings{ world.GetPartitionSettings() };
        settings.Sanitize();

        // Absolute camera position: the camera works relative to the world's origin.
        const auto position{ world.GetOrigin() + core::double3{ camera->GetPosition() } };
        const auto center{ scene::CellCoordinates::Of( position, settings.mCellSize ) };

        ankerl::unordered_dense::map<u64, u32> counts{};

        for ( const auto *root: world.GetRootActors() ) {
            if ( scene::WorldPartition::IsSpatiallyLoaded( world, *root ) ) {
                ++counts[scene::CellCoordinates::Of( root->GetComponent<scene::TransformComponent>().GetWorldPosition(), settings.mCellSize ).GetKey()];
            }
        }

        constexpr i32 cellsAcross{ 2 * kPreviewReach + 1 };
        const auto size{ eastl::min( ImGui::GetContentRegionAvail().x, kPreviewMaximumSize ) };
        const auto cellPixels{ size / static_cast<f32>( cellsAcross ) };
        const auto origin{ ImGui::GetCursorScreenPos() };
        auto *draw{ ImGui::GetWindowDrawList() };

        // World +X to the right, +Z down the map, cell ( center ) in the middle.
        for ( i32 row{}; row < cellsAcross; ++row ) {
            for ( i32 column{}; column < cellsAcross; ++column ) {
                const scene::CellCoordinates cell{ .mX = center.mX + column - kPreviewReach, .mZ = center.mZ + row - kPreviewReach };
                const ImVec2 minimum{ origin.x + static_cast<f32>( column ) * cellPixels, origin.y + static_cast<f32>( row ) * cellPixels };
                const ImVec2 maximum{ minimum.x + cellPixels, minimum.y + cellPixels };
                const auto found{ counts.find( cell.GetKey() ) };
                const bool inRange{ cell.DistanceTo( position, settings.mCellSize ) <= settings.mLoadRadius };
                const auto fill{ found == counts.end() ? imgui::GetColorU32( imgui::ThemeColor::eMapEmpty ) : inRange ? imgui::GetColorU32( imgui::ThemeColor::eMapLoaded ) : imgui::GetColorU32( imgui::ThemeColor::eMapContent ) };

                draw->AddRectFilled( minimum, maximum, fill );
                draw->AddRect( minimum, maximum, imgui::GetColorU32( imgui::ThemeColor::eOverlayOutline ) );

                if ( found != counts.end() ) {
                    const auto label{ string::Format( "{}", found->second ) };
                    draw->AddText( { minimum.x + ImGui::GetStyle().FramePadding.x, minimum.y }, imgui::GetColorU32( imgui::ThemeColor::eOverlayText ), label.c_str() );
                }
            }
        }

        // The camera and its load and unload rings, in map pixels.
        const auto metresToPixels{ cellPixels / static_cast<f32>( settings.mCellSize ) };
        const auto cellMinimumX{ static_cast<f64>( center.mX - kPreviewReach ) * settings.mCellSize };
        const auto cellMinimumZ{ static_cast<f64>( center.mZ - kPreviewReach ) * settings.mCellSize };
        const auto toMap = [&]( const core::double3 &point ) -> ImVec2 {
            return {
                origin.x + static_cast<f32>( point.x - cellMinimumX ) * metresToPixels,
                origin.y + static_cast<f32>( point.z - cellMinimumZ ) * metresToPixels,
            };
        };
        const auto marker{ toMap( position ) };

        draw->PushClipRect( origin, { origin.x + size, origin.y + size }, true );

        for ( const auto root: world.GetPartition().GetMovedRoots() ) {
            if ( const auto *actor{ world.FindByID( root ) } ) {
                draw->AddCircleFilled( toMap( actor->GetComponent<scene::TransformComponent>().GetWorldPosition() ), kMovedMarkerRadius, imgui::GetColorU32( imgui::ThemeColor::eInfo ) );
            }
        }

        draw->AddCircle( marker, static_cast<f32>( settings.mLoadRadius ) * metresToPixels, imgui::GetColorU32( imgui::ThemeColor::eSuccess ), kRingSegments, kRingThickness );
        draw->AddCircle( marker, static_cast<f32>( settings.mUnloadRadius ) * metresToPixels, imgui::GetColorU32( imgui::ThemeColor::eWarning ), kRingSegments, kRingThickness );
        draw->AddCircleFilled( marker, kCameraMarkerRadius, imgui::GetColorU32( imgui::ThemeColor::eOverlayText ) );
        draw->PopClipRect();

        ImGui::Dummy( { size, size } );
        ImGui::TextDisabled( "%s", string::Format( fmt::runtime( MKT_LOC( "world_partition_preview_cell" ).c_str() ), center.mX, center.mZ ).c_str() );
    }
}// namespace mikoto::editor
