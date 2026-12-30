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
#include <EASTL/array.h>

#include <glm/glm.hpp>

#include <Application/PropertyWidgets.hh>

#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Panels/TilePalettePanel.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using imgui::ThemeColor;

    static constexpr ImVec2 kFirstSize{ 380.0f, 560.0f };

    // In font sizes.
    static constexpr f32 kTileSide{ 2.8f };
    static constexpr f32 kPickedSide{ 3.4f };
    static constexpr f32 kToolWidth{ 2.4f };
    static constexpr f32 kToolHeight{ 1.9f };

    static constexpr f32 kPickedBorder{ 2.0f };
    static constexpr f32 kSmallestCell{ 0.01f };
    static constexpr cstr kSheetExtension{ ".xml" };

    struct ToolLook {
        cstr mIcon{};
        cstr mNameKey{};
    };

    static constexpr eastl::array<ToolLook, static_cast<usize>( TileTool::eCount )> kTools{ {
        { ICON_MDI_BRUSH, "tiles_brush" },
        { ICON_MDI_VECTOR_RECTANGLE, "tiles_rectangle" },
        { ICON_MDI_FORMAT_COLOR_FILL, "tiles_fill" },
        { ICON_MDI_ERASER, "tiles_eraser" },
        { ICON_MDI_EYEDROPPER, "tiles_picker" },
    } };

    // A picture with a list of its parts beside it is a sheet: the list says where the tiles are.
    static auto FindSheet( const filesystem::Path &picture ) -> filesystem::Path {
        auto list{ picture.GetPathTyped<std::filesystem::path>() };
        list.replace_extension( kSheetExtension );
        std::error_code error{};
        return std::filesystem::is_regular_file( list, error ) ? filesystem::Path{ list } : picture;
    }

    // The largest rectangle of a frame's proportions in a square.
    static auto FitFrame( const scene::SpriteFrame &frame, const ImVec2 &corner, const f32 side ) -> eastl::pair<ImVec2, ImVec2> {
        const auto longest{ glm::max( glm::max( frame.mPixels.x, frame.mPixels.y ), 1.0f ) };
        const auto size{ frame.mPixels / longest * side };
        const ImVec2 start{ corner.x + ( side - size.x ) * 0.5f, corner.y + ( side - size.y ) * 0.5f };
        return { start, ImVec2{ start.x + size.x, start.y + size.y } };
    }

    static auto DrawFrame( const scene::SpriteFrame &frame, const ImTextureID texture, const ImVec2 &corner, const f32 side ) -> void {
        const auto [start, end]{ FitFrame( frame, corner, side ) };
        ImGui::GetWindowDrawList()->AddImage( texture, start, end, { frame.mUv.x, frame.mUv.y }, { frame.mUv.z, frame.mUv.w } );
    }

    TilePalettePanel::TilePalettePanel( const TilePalettePanelCreateInfo &info )
        : Panel{ "Tile Palette", "Tile Palette", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        mPanelIsVisible = false;
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MDI_GRID, mPanelName );
    }

    auto TilePalettePanel::OnRender( f32 ) -> void {
        if ( mState->mOpen.mTilePalette.Take() ) {
            Focus();
        }

        if ( !mPanelIsVisible ) {
            return;
        }

        ImGui::SetNextWindowSize( kFirstSize, ImGuiCond_FirstUseEver );

        if ( imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) ) {
            mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows );
            mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows );
            DrawContents();
        }

        ImGui::End();
    }

    auto TilePalettePanel::DrawContents() -> void {
        auto *actor{ mState->GetCurrentTilemap() };

        if ( !actor ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "tiles_no_map" ).c_str() );
            ImGui::Spacing();
            ImGui::BeginDisabled( !mState->mActiveScene || mState->mRuntimeActive );

            if ( ImGui::Button( MKT_LOC( "tiles_new_map" ).c_str() ) ) {
                ( void )CreateTilemap( *mState );
            }

            ImGui::EndDisabled();
            return;
        }

        const auto id{ actor->GetComponent<scene::TagComponent>().GetGuid() };

        if ( id != mEditedMap ) {
            mEditedMap = id;
            mUndoGesture.Reset();
        }

        const auto capture{ [this]() -> eastl::optional<TileSnapshot> {
            const auto *map{ mState->GetCurrentTilemap() };
            return map ? eastl::optional<TileSnapshot>{ CaptureTiles( map->GetComponent<scene::TilemapComponent>() ) } : eastl::nullopt;
        } };
        mUndoGesture.Begin( mState->mUndo, capture );

        auto &tilemap{ actor->GetComponent<scene::TilemapComponent>() };
        DrawMaps( *actor );
        DrawTools();
        DrawSettings( tilemap );

        if ( const auto sheet{ tilemap.mSource.IsEmpty() ? nullptr : scene::SpriteSheet::Load( tilemap.mSource ) } ) {
            // Another sheet has other tiles.
            if ( !sheet->Find( mState->mTileTool.mFrame ) && !sheet->GetFrames().empty() ) {
                mState->mTileTool.mFrame = sheet->GetFrames().front().mName;
            }

            DrawPickedTile( tilemap, *sheet );
            DrawTiles( *sheet );
        }
        else {
            ImGui::Spacing();
            ImGui::TextWrapped( "%s", MKT_LOC( tilemap.mSource.IsEmpty() ? "tiles_no_sheet" : "sprite_sheet_unreadable" ).c_str() );
        }

        mUndoGesture.End( mState->mUndo, capture, [this, id]( TileSnapshot before, TileSnapshot after ) {
            RecordTiles( *mState, id, "undo_edit_tilemap", eastl::move( before ), eastl::move( after ) );
        } );
    }

    auto TilePalettePanel::DrawMaps( const scene::Actor &current ) -> void {
        const auto &newMap{ MKT_LOC( "tiles_new_map" ) };
        const auto width{ ImGui::CalcTextSize( newMap.c_str() ).x + ImGui::GetStyle().FramePadding.x * 2.0f };
        ImGui::SetNextItemWidth( -width - ImGui::GetStyle().ItemSpacing.x );

        if ( imgui::widget::BeginDropdown( "##Map", current.GetComponent<scene::TagComponent>().GetTag().c_str() ) ) {
            for ( const auto [entity, tilemap, tag]: mState->mActiveScene->GetRegistry().view<scene::TilemapComponent, scene::TagComponent>().each() ) {
                ImGui::PushID( static_cast<int>( entity ) );

                if ( ImGui::Selectable( tag.GetTag().c_str(), entity == current.Get() ) ) {
                    mState->SelectEntity( mState->mActiveScene->FindByID( tag.GetGuid() ) );
                }

                ImGui::PopID();
            }

            ImGui::EndCombo();
        }

        imgui::widget::TooltipText( MKT_LOC( "tiles_map_help" ) );
        ImGui::SameLine();
        ImGui::BeginDisabled( mState->mRuntimeActive );

        if ( ImGui::Button( newMap.c_str() ) ) {
            ( void )CreateTilemap( *mState );
        }

        ImGui::EndDisabled();
    }

    // A click on the tool that is in use puts it away.
    auto TilePalettePanel::DrawTools() -> void {
        auto &tool{ mState->mTileTool };
        const auto unit{ ImGui::GetFontSize() };
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ ImGui::GetStyle().ItemInnerSpacing.x, ImGui::GetStyle().ItemSpacing.y } };
        ImGui::BeginDisabled( mState->mRuntimeActive );

        for ( usize index{}; index < kTools.size(); ++index ) {
            const auto &[icon, nameKey]{ kTools[index] };
            const auto type{ static_cast<TileTool>( index ) };
            const bool isActive{ tool.mEnabled && tool.mTool == type };

            if ( index > 0 ) {
                ImGui::SameLine();
            }

            if ( imgui::widget::ToggleIconButton( nameKey, icon, isActive, { kToolWidth * unit, kToolHeight * unit } ) ) {
                tool.mTool = type;
                tool.mEnabled = !isActive;
            }

            imgui::widget::TooltipText( MKT_LOC( nameKey ) );
        }

        ImGui::EndDisabled();
    }

    auto TilePalettePanel::DrawSettings( scene::TilemapComponent &tilemap ) -> void {
        if ( !BeginPropertyTable( "Settings" ) ) {
            return;
        }

        NextProperty( MKT_LOC( "tiles_sheet" ), MKT_LOC( "tiles_sheet_help" ) );
        const auto name{ tilemap.mSource.IsEmpty() ? MKT_LOC( "tiles_choose_sheet" ) : eastl::string{ tilemap.mSource.GetFilename() } };

        const auto setSheet{ [&tilemap]( const filesystem::Path &path ) {
            tilemap.mSource = FindSheet( path );
            tilemap.MarkChanged();
        } };

        if ( ImGui::Button( ( name + "###Sheet" ).c_str(), { -FLT_MIN, 0.0f } ) ) {
            const std::initializer_list<filesystem::FileDialogPair> filters{ { MKT_LOC( "tiles_sheet" ).c_str(), "xml,png" } };

            if ( const auto path{ filesystem::OpenFileDialog( filters ) }; !path.IsEmpty() ) {
                setSheet( path );
            }
        }

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_IMAGE" ) }; payload && payload->DataSize > 1 ) {
                setSheet( filesystem::Path{ static_cast<cstr>( payload->Data ) } );
            }

            ImGui::EndDragDropTarget();
        }

        if ( DrawFloatRow( "tilemap_cell_size", tilemap.mCellSize, {}, "%.2f m" ) ) {
            tilemap.mCellSize = glm::max( tilemap.mCellSize, kSmallestCell );
            tilemap.MarkChanged();
        }

        ImGui::EndTable();
    }

    // The tile in the brush, larger, with what is known of it.
    auto TilePalettePanel::DrawPickedTile( scene::TilemapComponent &tilemap, const scene::SpriteSheet &sheet ) -> void {
        auto &tool{ mState->mTileTool };
        const auto *frame{ sheet.Find( tool.mFrame ) };
        const auto texture{ GetSheetTexture( sheet ) };

        if ( !frame ) {
            return;
        }

        const auto side{ kPickedSide * ImGui::GetFontSize() };
        const auto origin{ ImGui::GetCursorScreenPos() };
        ImGui::GetWindowDrawList()->AddRectFilled( origin, { origin.x + side, origin.y + side }, ImGui::GetColorU32( ImGuiCol_FrameBg ), ImGui::GetStyle().FrameRounding );

        if ( texture ) {
            DrawFrame( *frame, imgui::ImGuiService::Get()->GetTextureID( texture ), origin, side );
        }

        ImGui::Dummy( { side, side } );
        ImGui::SameLine();
        ImGui::BeginGroup();
        imgui::widget::StrongText( frame->mName.c_str() );

        // The switch is about every such tile of the map, or about the first one still to come.
        auto *known{ FindTile( tilemap, frame->mName ) };
        auto isSolid{ known ? known->mSolid : tool.mIsSolid };

        if ( imgui::widget::CheckBox( "##Solid", isSolid ) ) {
            tool.mIsSolid = isSolid;

            if ( known ) {
                known->mSolid = isSolid;
                tilemap.MarkChanged();
            }
        }

        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( MKT_LOC( "tiles_solid" ).c_str() );
        imgui::widget::TooltipText( MKT_LOC( "tiles_solid_help" ) );
        ImGui::EndGroup();
    }

    auto TilePalettePanel::DrawTiles( const scene::SpriteSheet &sheet ) -> void {
        auto &tool{ mState->mTileTool };
        const auto texture{ GetSheetTexture( sheet ) };
        imgui::widget::SearchFilter( "##Search", mFilter, MKT_LOC( "tiles_search" ) );

        if ( ImGui::BeginChild( "Tiles", { 0.0f, 0.0f }, ImGuiChildFlags_None ) && texture ) {
            const auto id{ imgui::ImGuiService::Get()->GetTextureID( texture ) };
            const auto side{ kTileSide * ImGui::GetFontSize() };
            const auto gap{ ImGui::GetStyle().ItemInnerSpacing.x };
            const auto columns{ glm::max( static_cast<int>( ( ImGui::GetContentRegionAvail().x + gap ) / ( side + gap ) ), 1 ) };
            eastl::vector<const scene::SpriteFrame *> shown{};

            for ( const auto &frame: sheet.GetFrames() ) {
                if ( mFilter.PassFilter( frame.mName.c_str() ) ) {
                    shown.push_back( &frame );
                }
            }

            const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ gap, gap } };
            const auto count{ static_cast<int>( shown.size() ) };
            ImGuiListClipper clipper{};
            clipper.Begin( ( count + columns - 1 ) / columns, side + gap );

            while ( clipper.Step() ) {
                for ( auto index{ clipper.DisplayStart * columns }; index < glm::min( clipper.DisplayEnd * columns, count ); ++index ) {
                    const auto &frame{ *shown[static_cast<usize>( index )] };

                    if ( index % columns != 0 ) {
                        ImGui::SameLine();
                    }

                    const auto origin{ ImGui::GetCursorScreenPos() };
                    const ImVec2 end{ origin.x + side, origin.y + side };
                    ImGui::PushID( index );

                    // Another tile is wanted to paint with it.
                    if ( ImGui::InvisibleButton( "##Tile", { side, side } ) ) {
                        tool.mFrame = frame.mName;
                        tool.mTool = tool.mTool == TileTool::eEraser || tool.mTool == TileTool::ePicker ? TileTool::eBrush : tool.mTool;
                        tool.mEnabled = !mState->mRuntimeActive;
                    }

                    ImGui::PopID();
                    imgui::widget::TooltipText( frame.mName );
                    auto *draw{ ImGui::GetWindowDrawList() };
                    const auto rounding{ ImGui::GetStyle().FrameRounding };
                    draw->AddRectFilled( origin, end, ImGui::GetColorU32( ImGui::IsItemHovered() ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg ), rounding );
                    DrawFrame( frame, id, origin, side );

                    if ( frame.mName == tool.mFrame ) {
                        draw->AddRect( origin, end, imgui::GetColorU32( ThemeColor::eAccent ), rounding, ImDrawFlags_None, kPickedBorder );
                    }
                }
            }
        }

        ImGui::EndChild();
    }
}// namespace mikoto::editor
