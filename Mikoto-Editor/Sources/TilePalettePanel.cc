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

#include <cfloat>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/sort.h>

#include <glm/glm.hpp>
#include <glm/gtc/epsilon.hpp>

#include <Application/PropertyWidgets.hh>
#include <Application/SceneUndo.hh>
#include <Application/SpriteInspector.hh>

#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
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
    static constexpr f32 kToolWidth{ 2.4f };
    static constexpr f32 kToolHeight{ 1.9f };

    static constexpr f32 kPickedBorder{ 2.0f };
    static constexpr f32 kMapRowGap{ 2.0f };

    // In rows, or in font sizes.
    static constexpr f32 kMostMapsHeight{ 11.0f };
    static constexpr f32 kStillRows{ 2.0f };
    static constexpr f32 kMovingRows{ 5.0f };
    static constexpr f32 kLeastSheetHeight{ 8.0f };
    static constexpr f32 kLeastTileSide{ 1.5f };

    static constexpr f32 kZoomStep{ 1.2f };
    static constexpr f32 kSmallestZoom{ 0.1f };
    static constexpr f32 kLargestZoom{ 32.0f };

    static constexpr u32 kFirstPictures{ 4 };
    static constexpr int kMostPictures{ 64 };
    static constexpr f32 kMostPicturesPerSecond{ 60.0f };
    static constexpr f32 kSmallestCell{ 0.01f };
    static constexpr eastl::array<cstr, 2> kSheetExtensions{ scene::SpriteSheetFile::kExtension, ".xml" };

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

        for ( const auto extension: scene::SpriteSheet::IsSheetFile( picture ) ? eastl::span<const cstr>{} : eastl::span<const cstr>{ kSheetExtensions } ) {
            list.replace_extension( extension );
            std::error_code error{};

            if ( std::filesystem::is_regular_file( list, error ) ) {
                return filesystem::Path{ list };
            }
        }

        return picture;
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
            CheckPicked( *sheet );
            DrawKinds();
            DrawKnownTiles( tilemap, *sheet );
            imgui::widget::SearchFilter( "##Search", mFilter, MKT_LOC( "tiles_search" ) );

            // The picture takes what the rows below leave.
            const auto rows{ GetPickedFrames().empty() ? 0.0f : mState->mTileTool.mMotion.mPictures > 1 ? kMovingRows : kStillRows };
            const auto row{ ImGui::GetFrameHeight() + ImGui::GetStyle().CellPadding.y * 2.0f };
            const ImVec2 size{ ImGui::GetContentRegionAvail().x, glm::max( ImGui::GetContentRegionAvail().y - rows * row - ImGui::GetStyle().ItemSpacing.y * 2.0f, kLeastSheetHeight * ImGui::GetFontSize() ) };

            if ( mFilter.IsActive() ) {
                DrawFoundTiles( *sheet, size );
            }
            else {
                DrawSheet( *sheet, size );
            }

            DrawTileSettings( tilemap, *sheet );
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
        const auto &style{ ImGui::GetStyle() };
        const auto side{ ImGui::GetFrameHeight() };
        ImGui::AlignTextToFramePadding();
        imgui::widget::StrongText( MKT_LOC( "tiles_maps" ).c_str() );
        ImGui::SameLine( ImGui::GetContentRegionMax().x - side );
        ImGui::BeginDisabled( mState->mRuntimeActive );

        if ( imgui::widget::IconButton( "NewMap", ICON_MD_ADD, { side, side } ) ) {
            ( void )CreateTilemap( *mState );
        }

        ImGui::EndDisabled();
        imgui::widget::TooltipText( MKT_LOC( "tiles_new_map" ) );

        struct Map {
            u64 mId{};
            i32 mOrder{};
        };

        eastl::vector<Map> maps{};

        for ( const auto [entity, tilemap, tag]: mState->mActiveScene->GetRegistry().view<scene::TilemapComponent, scene::TagComponent>().each() ) {
            maps.push_back( { tag.GetGuid(), tilemap.mSortingOrder } );
        }

        // What is drawn last is on top, here as in the picture.
        eastl::sort( maps.begin(), maps.end(), []( const Map &left, const Map &right ) { return left.mOrder != right.mOrder ? left.mOrder > right.mOrder : left.mId < right.mId; } );

        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ style.ItemSpacing.x, kMapRowGap } };
        ImGui::SetNextWindowSizeConstraints( {}, { FLT_MAX, kMostMapsHeight * ImGui::GetFontSize() } );
        ImGui::PushStyleColor( ImGuiCol_ChildBg, ImGui::GetStyleColorVec4( ImGuiCol_FrameBg ) );

        if ( ImGui::BeginChild( "Maps", {}, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_AutoResizeY ) ) {
            for ( const auto &map: maps ) {
                auto &tag{ mState->mActiveScene->FindByID( map.mId )->GetComponent<scene::TagComponent>() };
                const bool isVisible{ tag.IsActiveSelf() };
                const bool isLocked{ !tag.IsPickable() };
                ImGui::PushID( static_cast<int>( map.mId ^ map.mId >> 32 ) );

                if ( ImGui::Selectable( "##Map", map.mId == current.GetComponent<scene::TagComponent>().GetGuid(), ImGuiSelectableFlags_AllowOverlap, { 0.0f, side } ) ) {
                    mState->SelectEntity( mState->mActiveScene->FindByID( map.mId ) );
                }

                ImGui::SameLine( style.WindowPadding.x );
                ImGui::AlignTextToFramePadding();
                ImGui::BeginDisabled( !isVisible );
                ImGui::TextUnformatted( tag.GetTag().c_str() );
                ImGui::EndDisabled();

                const auto drawSwitch{ [&]( const cstr id, const cstr icon, const bool isQuiet, const cstr tooltipKey ) {
                    const imgui::ImGuiScopedColor color{ ImGuiCol_Text, isQuiet ? ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) : ImGui::GetStyleColorVec4( ImGuiCol_Text ) };
                    const imgui::ImGuiScopedColor button{ ImGuiCol_Button, ImVec4{} };
                    const bool isClicked{ imgui::widget::IconButton( id, icon, { side, side } ) };
                    imgui::widget::TooltipText( MKT_LOC( tooltipKey ) );
                    return isClicked;
                } };

                ImGui::SameLine( ImGui::GetContentRegionMax().x - side * 2.0f - style.ItemInnerSpacing.x );

                if ( drawSwitch( "Lock", isLocked ? ICON_MD_LOCK : ICON_MD_LOCK_OPEN, !isLocked, isLocked ? "tiles_unlock" : "tiles_lock" ) ) {
                    const ScopedActorEdit edit{ *mState, MKT_LOC( isLocked ? "undo_make_pickable" : "undo_make_unpickable" ), eastl::span<const u64>{ &map.mId, 1 } };
                    tag.SetPickable( isLocked );
                }

                ImGui::SameLine( 0.0f, style.ItemInnerSpacing.x );

                if ( drawSwitch( "Eye", isVisible ? ICON_MD_VISIBILITY : ICON_MD_VISIBILITY_OFF, !isVisible, isVisible ? "tiles_hide" : "tiles_show" ) ) {
                    const ScopedActorEdit edit{ *mState, MKT_LOC( isVisible ? "undo_hide" : "undo_show" ), eastl::span<const u64>{ &map.mId, 1 } };
                    tag.SetActive( !isVisible );
                }

                ImGui::PopID();
            }
        }

        ImGui::EndChild();
        ImGui::PopStyleColor();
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

        // How the picked tiles lie. Edges choose by themselves.
        ImGui::BeginDisabled( tool.mKind == scene::TileKind::eEdges );
        ImGui::SameLine( 0.0f, unit );

        const auto drawTurn{ [&]( const cstr nameKey, const cstr icon, const scene::TileTurn &turn ) {
            if ( imgui::widget::IconButton( nameKey, icon, { kToolWidth * unit, kToolHeight * unit } ) ) {
                tool.mTurn = turn;
            }

            imgui::widget::TooltipText( MKT_LOC( nameKey ) );
        } };

        drawTurn( "tiles_flip_x", ICON_MDI_FLIP_HORIZONTAL, tool.mTurn.FlipX() );
        ImGui::SameLine();
        drawTurn( "tiles_flip_y", ICON_MDI_FLIP_VERTICAL, tool.mTurn.FlipY() );
        ImGui::SameLine();
        drawTurn( "tiles_turn", ICON_MDI_ROTATE_RIGHT, tool.mTurn.TurnRight() );
        ImGui::EndDisabled();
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
            const std::initializer_list<filesystem::FileDialogPair> filters{ { MKT_LOC( "tiles_sheet" ).c_str(), "sprites,aseprite,ase,xml,png" } };

            if ( const auto path{ filesystem::OpenFileDialog( filters ) }; !path.IsEmpty() ) {
                setSheet( path );
            }
        }

        if ( ImGui::BeginDragDropTarget() ) {
            for ( const auto type: { "CONTENT_BROWSER_TEXT_IMAGE", kSpriteSheetDragPayload } ) {
                if ( const auto *payload{ ImGui::AcceptDragDropPayload( type ) }; payload && payload->DataSize > 1 ) {
                    setSheet( filesystem::Path{ static_cast<cstr>( payload->Data ) } );
                }
            }

            ImGui::EndDragDropTarget();
        }

        if ( DrawFloatRow( "tilemap_cell_size", tilemap.mCellSize, {}, "%.2f m" ) ) {
            tilemap.mCellSize = glm::max( tilemap.mCellSize, kSmallestCell );
            tilemap.MarkChanged();
        }

        ImGui::EndTable();
    }

    // =================================================
    // Picking tiles
    // =================================================

    // Where a frame lies on its sheet, in pixels: left, top, right, bottom.
    static auto GetFramePixels( const scene::SpriteFrame &frame ) -> float4 {
        const auto sheet{ frame.mPixels / glm::max( float2{ frame.mUv.z - frame.mUv.x, frame.mUv.w - frame.mUv.y }, float2{ glm::epsilon<f32>() } ) };
        const float2 corner{ glm::round( float2{ frame.mUv.x, frame.mUv.y } * sheet ) };
        return { corner, corner + frame.mPixels };
    }

    static auto GetSheetSize( const scene::SpriteSheet &sheet ) -> float2 {
        const auto &frame{ sheet.GetFrames().front() };
        return frame.mPixels / glm::max( float2{ frame.mUv.z - frame.mUv.x, frame.mUv.w - frame.mUv.y }, float2{ glm::epsilon<f32>() } );
    }

    static auto Unite( const float4 &left, const float4 &right ) -> float4 {
        return { glm::min( float2{ left }, float2{ right } ), glm::max( float2{ left.z, left.w }, float2{ right.z, right.w } ) };
    }

    static auto FindFrameAt( const scene::SpriteSheet &sheet, const float2 &pixel ) -> const scene::SpriteFrame * {
        const auto frames{ sheet.GetFrames() };
        const auto found{ eastl::find_if( frames.begin(), frames.end(), [&pixel]( const scene::SpriteFrame &frame ) {
            const auto area{ GetFramePixels( frame ) };
            return pixel.x >= area.x && pixel.y >= area.y && pixel.x < area.z && pixel.y < area.w;
        } ) };
        return found != frames.end() ? &*found : nullptr;
    }

    auto TilePalettePanel::GetPickedFrames() const -> const eastl::vector<eastl::string> & {
        const auto &tool{ mState->mTileTool };
        return tool.mKind == scene::TileKind::eEdges ? tool.mEdges : tool.mKind == scene::TileKind::eMix ? tool.mMix : tool.mStamp;
    }

    auto TilePalettePanel::CheckPicked( const scene::SpriteSheet &sheet ) const -> void {
        auto &tool{ mState->mTileTool };

        for ( auto *frames: { &tool.mStamp, &tool.mEdges, &tool.mMix } ) {
            if ( eastl::any_of( frames->begin(), frames->end(), [&sheet]( const eastl::string &name ) { return !name.empty() && !sheet.Find( name ); } ) ) {
                frames->clear();
            }
        }

        if ( tool.mStamp.empty() && !sheet.GetFrames().empty() ) {
            tool.mStampSize = { 1, 1 };
            tool.mStamp.assign( 1, sheet.GetFrames().front().mName );
        }
    }

    auto TilePalettePanel::PickFrame( const scene::SpriteFrame &frame, const bool isRemoving ) -> void {
        auto &tool{ mState->mTileTool };

        if ( tool.mKind == scene::TileKind::eMix ) {
            const auto last{ eastl::find( tool.mMix.rbegin(), tool.mMix.rend(), frame.mName ) };

            if ( !isRemoving ) {
                tool.mMix.push_back( frame.mName );
            }
            else if ( last != tool.mMix.rend() ) {
                tool.mMix.erase( last );
            }
        }
        else if ( tool.mKind == scene::TileKind::eSingle && !isRemoving ) {
            tool.mStampSize = { 1, 1 };
            tool.mStamp.assign( 1, frame.mName );
        }

        // Another tile is wanted to paint with it.
        tool.mMotion = {};
        tool.mTool = tool.mTool == TileTool::eEraser || tool.mTool == TileTool::ePicker ? TileTool::eBrush : tool.mTool;
        tool.mEnabled = !mState->mRuntimeActive;
    }

    auto TilePalettePanel::PickFrames( const scene::SpriteSheet &sheet, const scene::SpriteFrame &from, const scene::SpriteFrame &to ) -> void {
        auto &tool{ mState->mTileTool };
        const auto area{ Unite( GetFramePixels( from ), GetFramePixels( to ) ) };

        // The sheet's columns and rows in it, by where the frames begin.
        eastl::vector<const scene::SpriteFrame *> marked{};
        eastl::vector<f32> columns{};
        eastl::vector<f32> rows{};

        const auto add{ []( eastl::vector<f32> &places, const f32 place ) {
            const auto at{ eastl::lower_bound( places.begin(), places.end(), place ) };

            if ( at == places.end() || *at != place ) {
                places.insert( at, place );
            }
        } };

        for ( const auto &frame: sheet.GetFrames() ) {
            const auto own{ GetFramePixels( frame ) };
            const auto middle{ ( float2{ own } + float2{ own.z, own.w } ) * 0.5f };

            if ( middle.x > area.x && middle.y > area.y && middle.x < area.z && middle.y < area.w ) {
                marked.push_back( &frame );
                add( columns, own.x );
                add( rows, own.y );
            }
        }

        const int2 size{ columns.size(), rows.size() };
        eastl::vector<eastl::string> names( columns.size() * rows.size() );

        for ( const auto *frame: marked ) {
            const auto own{ GetFramePixels( *frame ) };
            const auto column{ eastl::lower_bound( columns.begin(), columns.end(), own.x ) - columns.begin() };
            const auto row{ eastl::lower_bound( rows.begin(), rows.end(), own.y ) - rows.begin() };
            names[static_cast<usize>( row * size.x + column )] = frame->mName;
        }

        if ( tool.mKind == scene::TileKind::eEdges ) {
            const bool isComplete{ size == int2{ 3, 3 } && eastl::none_of( names.begin(), names.end(), []( const eastl::string &name ) { return name.empty(); } ) };
            tool.mEdges = isComplete ? names : eastl::vector<eastl::string>{};
        }
        else {
            tool.mStampSize = size;
            tool.mStamp = names;
        }

        tool.mMotion = {};
        tool.mTool = tool.mTool == TileTool::eEraser || tool.mTool == TileTool::ePicker ? TileTool::eBrush : tool.mTool;
        tool.mEnabled = !mState->mRuntimeActive;
    }

    auto TilePalettePanel::DrawKinds() -> void {
        auto &tool{ mState->mTileTool };
        const eastl::array<imgui::widget::Segment, static_cast<usize>( scene::TileKind::eCount )> kinds{
            imgui::widget::Segment{ .mName = MKT_LOC( "tiles_kind_single" ).c_str() },
            imgui::widget::Segment{ .mName = MKT_LOC( "tiles_kind_edges" ).c_str() },
            imgui::widget::Segment{ .mName = MKT_LOC( "tiles_kind_mix" ).c_str() },
        };
        static constexpr eastl::array<cstr, static_cast<usize>( scene::TileKind::eCount )> kHelp{ "tiles_kind_single_help", "tiles_kind_edges_help", "tiles_kind_mix_help" };

        if ( auto kind{ static_cast<usize>( tool.mKind ) }; imgui::widget::SegmentedControl( "Kind", kinds, kind ) ) {
            tool.mKind = static_cast<scene::TileKind>( kind );
            tool.mMotion = {};
        }

        ImGui::PushTextWrapPos( 0.0f );
        ImGui::TextDisabled( "%s", MKT_LOC( kHelp[static_cast<usize>( tool.mKind )] ).c_str() );
        ImGui::PopTextWrapPos();
    }

    static auto GetSheetTextureID( const scene::SpriteSheet &sheet ) -> ImTextureID {
        const auto texture{ GetSheetTexture( sheet ) };
        const auto sampler{ sheet.GetLook() == scene::SpriteLook::ePixels ? imgui::ImageSampler::ePoint : imgui::ImageSampler::eLinear };
        return texture ? imgui::ImGuiService::Get()->GetTextureID( texture, { .mSampler = sampler } ) : ImTextureID{};
    }

    auto TilePalettePanel::DrawKnownTiles( const scene::TilemapComponent &tilemap, const scene::SpriteSheet &sheet ) -> void {
        auto &tool{ mState->mTileTool };
        const auto texture{ GetSheetTextureID( sheet ) };
        const auto side{ kTileSide * ImGui::GetFontSize() };
        bool isFirst{ true };

        if ( tool.mKind == scene::TileKind::eSingle || !texture ) {
            return;
        }

        for ( usize index{}; index < tilemap.mLegend.size(); ++index ) {
            const auto &tile{ tilemap.mLegend[index] };
            const auto *frame{ tile.mKind == tool.mKind ? sheet.Find( tile.mFrame ) : nullptr };

            if ( !frame ) {
                continue;
            }

            if ( !isFirst ) {
                ImGui::SameLine( 0.0f, ImGui::GetStyle().ItemInnerSpacing.x );

                if ( ImGui::GetContentRegionAvail().x < side ) {
                    ImGui::NewLine();
                }
            }

            isFirst = false;
            const auto origin{ ImGui::GetCursorScreenPos() };
            ImGui::PushID( static_cast<int>( index ) );

            if ( ImGui::InvisibleButton( "##Known", { side, side } ) ) {
                ( tile.mKind == scene::TileKind::eEdges ? tool.mEdges : tool.mMix ) = tile.mFrames;
                tool.mIsSolid = tile.mSolid;
                tool.mMotion = tile.mMotion;
                tool.mEnabled = !mState->mRuntimeActive;
            }

            ImGui::PopID();
            imgui::widget::TooltipText( MKT_LOC( "tiles_known_help" ) );
            auto *draw{ ImGui::GetWindowDrawList() };
            const auto rounding{ ImGui::GetStyle().FrameRounding };
            const ImVec2 end{ origin.x + side, origin.y + side };
            draw->AddRectFilled( origin, end, ImGui::GetColorU32( ImGui::IsItemHovered() ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg ), rounding );
            DrawFrame( *frame, texture, origin, side );

            if ( GetPickedFrames() == tile.mFrames ) {
                draw->AddRect( origin, end, imgui::GetColorU32( ThemeColor::eAccent ), rounding, ImDrawFlags_None, kPickedBorder );
            }
        }
    }

    auto TilePalettePanel::DrawMarks( const scene::SpriteSheet &sheet, const float2 &corner ) const -> void {
        const auto &tool{ mState->mTileTool };
        const auto accent{ imgui::GetColorU32( ThemeColor::eAccent ) };
        auto *draw{ ImGui::GetWindowDrawList() };

        const auto drawArea{ [&]( const float4 &area ) {
            const auto first{ corner + float2{ area } * mZoom };
            const auto last{ corner + float2{ area.z, area.w } * mZoom };
            draw->AddRect( { first.x, first.y }, { last.x, last.y }, accent, 0.0f, ImDrawFlags_None, kPickedBorder );
        } };

        eastl::optional<float4> all{};

        for ( const auto &name: GetPickedFrames() ) {
            const auto *frame{ sheet.Find( name ) };

            if ( !frame ) {
                continue;
            }

            const auto area{ GetFramePixels( *frame ) };

            if ( tool.mKind != scene::TileKind::eMix ) {
                all = all ? Unite( *all, area ) : area;
                continue;
            }

            drawArea( area );

            // How often it comes up, where that isn't once.
            if ( const auto count{ eastl::count( tool.mMix.begin(), tool.mMix.end(), name ) }; count > 1 ) {
                const auto text{ string::Format( "{}", count ) };
                const auto size{ ImGui::CalcTextSize( text.c_str() ) };
                const auto last{ corner + float2{ area.z, area.w } * mZoom };
                draw->AddRectFilled( { last.x - size.x - kPickedBorder * 3.0f, last.y - size.y }, { last.x, last.y }, accent );
                draw->AddText( { last.x - size.x - kPickedBorder * 1.5f, last.y - size.y }, ImGui::GetColorU32( ImGuiCol_WindowBg ), text.c_str() );
            }
        }

        if ( all ) {
            drawArea( *all );
        }
    }

    auto TilePalettePanel::DrawSheet( const scene::SpriteSheet &sheet, const ImVec2 &size ) -> void {
        const auto texture{ GetSheetTextureID( sheet ) };

        if ( !texture || sheet.GetFrames().empty() ) {
            ImGui::Dummy( size );
            return;
        }

        const auto sheetSize{ GetSheetSize( sheet ) };
        const auto least{ kLeastTileSide * ImGui::GetFontSize() / glm::max( sheet.GetFrames().front().mPixels.y, 1.0f ) };

        if ( mZoom <= 0.0f ) {
            mZoom = glm::max( ( size.x - ImGui::GetStyle().ScrollbarSize ) / sheetSize.x, least );
        }

        ImGui::PushStyleColor( ImGuiCol_ChildBg, ImGui::GetStyleColorVec4( ImGuiCol_FrameBg ) );
        const bool isZooming{ ImGui::GetIO().KeyCtrl };

        if ( ImGui::BeginChild( "Sheet", size, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar | ( isZooming ? ImGuiWindowFlags_NoScrollWithMouse : ImGuiWindowFlags_None ) ) ) {
            const auto origin{ ImGui::GetCursorScreenPos() };
            const float2 corner{ origin.x, origin.y };
            ImGui::InvisibleButton( "##Sheet", { sheetSize.x * mZoom, sheetSize.y * mZoom }, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight );
            const auto mouse{ ImGui::GetMousePos() };
            const auto *hovered{ ImGui::IsItemHovered() || ImGui::IsItemActive() ? FindFrameAt( sheet, ( float2{ mouse.x, mouse.y } - corner ) / mZoom ) : nullptr };
            const bool isMix{ mState->mTileTool.mKind == scene::TileKind::eMix };

            if ( hovered && ImGui::IsItemClicked( ImGuiMouseButton_Right ) ) {
                PickFrame( *hovered, true );
            }
            else if ( hovered && ImGui::IsItemClicked( ImGuiMouseButton_Left ) && isMix ) {
                PickFrame( *hovered, false );
            }
            else if ( hovered && ImGui::IsItemClicked( ImGuiMouseButton_Left ) ) {
                mMarkStart = hovered->mName;
                PickFrames( sheet, *hovered, *hovered );
            }
            else if ( const auto *start{ hovered && !isMix && ImGui::IsItemActive() && ImGui::IsMouseDown( ImGuiMouseButton_Left ) ? sheet.Find( mMarkStart ) : nullptr } ) {
                PickFrames( sheet, *start, *hovered );
            }

            auto *draw{ ImGui::GetWindowDrawList() };
            draw->AddImage( texture, origin, { origin.x + sheetSize.x * mZoom, origin.y + sheetSize.y * mZoom } );

            if ( hovered ) {
                const auto area{ GetFramePixels( *hovered ) * mZoom };
                draw->AddRectFilled( { corner.x + area.x, corner.y + area.y }, { corner.x + area.z, corner.y + area.w }, ImGui::GetColorU32( ImGuiCol_Text, 0.15f ) );
                imgui::widget::TooltipText( hovered->mName );
            }

            DrawMarks( sheet, corner );

            if ( isZooming && ImGui::IsWindowHovered() && ImGui::GetIO().MouseWheel != 0.0f ) {
                mZoom = glm::clamp( mZoom * glm::pow( kZoomStep, ImGui::GetIO().MouseWheel ), kSmallestZoom, kLargestZoom );
            }
        }

        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    auto TilePalettePanel::DrawFoundTiles( const scene::SpriteSheet &sheet, const ImVec2 &size ) -> void {
        const auto texture{ GetSheetTextureID( sheet ) };

        if ( ImGui::BeginChild( "Tiles", size, ImGuiChildFlags_None ) && texture ) {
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
            const auto &picked{ GetPickedFrames() };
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

                    if ( ImGui::InvisibleButton( "##Tile", { side, side }, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight ) ) {
                        PickFrame( frame, ImGui::IsMouseReleased( ImGuiMouseButton_Right ) );
                    }

                    ImGui::PopID();
                    imgui::widget::TooltipText( frame.mName );
                    auto *draw{ ImGui::GetWindowDrawList() };
                    const auto rounding{ ImGui::GetStyle().FrameRounding };
                    draw->AddRectFilled( origin, end, ImGui::GetColorU32( ImGui::IsItemHovered() ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg ), rounding );
                    DrawFrame( frame, texture, origin, side );

                    if ( eastl::find( picked.begin(), picked.end(), frame.mName ) != picked.end() ) {
                        draw->AddRect( origin, end, imgui::GetColorU32( ThemeColor::eAccent ), rounding, ImDrawFlags_None, kPickedBorder );
                    }
                }
            }
        }

        ImGui::EndChild();
    }

    // =================================================
    // What tiles are like
    // =================================================

    auto TilePalettePanel::ChangePicked( scene::TilemapComponent &tilemap, const eastl::function<void( scene::TileLegendEntry & )> &change ) -> void {
        auto &tool{ mState->mTileTool };

        // The map's own first: they are found by what they draw, which this doesn't change.
        for ( const auto &cell: MakeTilePattern( tool ).mCells ) {
            if ( auto *known{ cell.mTile ? FindTile( tilemap, *cell.mTile ) : nullptr } ) {
                change( *known );
                tilemap.MarkChanged();
            }
        }

        scene::TileLegendEntry next{ .mSolid = tool.mIsSolid, .mMotion = tool.mMotion };
        change( next );
        tool.mIsSolid = next.mSolid;
        tool.mMotion = next.mMotion;
    }

    // How far the next picture of the marked tiles is, beside or below them. Sheets can have gaps between their tiles.
    static auto FindPictureStep( const scene::SpriteSheet &sheet, const eastl::vector<eastl::string> &picked, const bool isBelow ) -> int2 {
        eastl::optional<float4> marked{};

        for ( const auto &name: picked ) {
            if ( const auto *frame{ sheet.Find( name ) } ) {
                marked = marked ? Unite( *marked, GetFramePixels( *frame ) ) : GetFramePixels( *frame );
            }
        }

        if ( !marked ) {
            return {};
        }

        const auto start{ isBelow ? marked->y : marked->x };
        const auto end{ isBelow ? marked->w : marked->z };
        auto next{ FLT_MAX };

        for ( const auto &frame: sheet.GetFrames() ) {
            const auto area{ GetFramePixels( frame ) };
            const auto place{ isBelow ? area.y : area.x };
            next = place >= end && place < next ? place : next;
        }

        const auto step{ static_cast<i32>( ( next < FLT_MAX ? next : end ) - start ) };
        return isBelow ? int2{ 0, step } : int2{ step, 0 };
    }

    auto TilePalettePanel::DrawTileSettings( scene::TilemapComponent &tilemap, const scene::SpriteSheet &sheet ) -> void {
        auto &tool{ mState->mTileTool };
        const auto pattern{ MakeTilePattern( tool ) };
        const auto first{ eastl::find_if( pattern.mCells.begin(), pattern.mCells.end(), []( const TilePatternCell &cell ) { return cell.mTile.has_value(); } ) };

        if ( first == pattern.mCells.end() || !BeginPropertyTable( "Tile" ) ) {
            return;
        }

        // What the map says of it counts.
        if ( const auto *known{ FindTile( tilemap, *first->mTile ) } ) {
            tool.mIsSolid = known->mSolid;
            tool.mMotion = known->mMotion;
        }

        if ( auto isSolid{ tool.mIsSolid }; DrawSwitchRow( "tiles_solid", isSolid, "tiles_solid_help" ) ) {
            ChangePicked( tilemap, [isSolid]( scene::TileLegendEntry &tile ) { tile.mSolid = isSolid; } );
        }

        auto motion{ tool.mMotion };
        bool isMoving{ motion.mPictures > 1 };
        bool hasChanged{ DrawSwitchRow( "tiles_moves", isMoving, "tiles_moves_help" ) };

        if ( hasChanged ) {
            motion.mPictures = isMoving ? kFirstPictures : 1;
            motion.mStep = FindPictureStep( sheet, GetPickedFrames(), false );
        }

        if ( motion.mPictures > 1 ) {
            NextProperty( MKT_LOC( "tiles_pictures" ), MKT_LOC( "tiles_pictures_help" ) );
            auto pictures{ static_cast<int>( motion.mPictures ) };

            if ( ImGui::InputInt( "##Pictures", &pictures ) ) {
                motion.mPictures = static_cast<u32>( glm::clamp( pictures, 2, kMostPictures ) );
                hasChanged = true;
            }

            hasChanged |= DrawFloatRow( "sprites_speed", motion.mPicturesPerSecond, { 0.1f, kMostPicturesPerSecond }, "%.1f / s", true );
            NextProperty( MKT_LOC( "tiles_next_picture" ), MKT_LOC( "tiles_next_picture_help" ) );
            const eastl::array<imgui::widget::Segment, 2> ways{
                imgui::widget::Segment{ .mName = MKT_LOC( "tiles_next_right" ).c_str() },
                imgui::widget::Segment{ .mName = MKT_LOC( "tiles_next_below" ).c_str() },
            };

            if ( usize way{ motion.mStep.y != 0 ? 1u : 0u }; imgui::widget::SegmentedControl( "NextPicture", ways, way ) ) {
                motion.mStep = FindPictureStep( sheet, GetPickedFrames(), way == 1 );
                hasChanged = true;
            }
        }

        if ( hasChanged ) {
            ChangePicked( tilemap, [&motion]( scene::TileLegendEntry &tile ) { tile.mMotion = motion; } );
        }

        ImGui::EndTable();
    }
}// namespace mikoto::editor
