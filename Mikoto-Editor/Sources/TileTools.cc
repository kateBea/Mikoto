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
#include <EASTL/unique_ptr.h>
#include <EASTL/utility.h>

#include <glm/glm.hpp>

#include <Application/EditorState.hh>
#include <Application/SceneUndo.hh>
#include <Application/TileTools.hh>
#include <Application/UndoHistory.hh>

#include <Assets/AssetTexture.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    static constexpr char kEmptyTile{ ' ' };

    // A map is typed in the scene file: every kind of tile is a character that needs no escape there.
    static constexpr char kFirstSymbol{ '!' };
    static constexpr char kLastSymbol{ '~' };
    static constexpr eastl::string_view kReservedSymbols{ "\"\\" };

    // Letters are easier to tell apart in the file.
    static constexpr eastl::string_view kFavoriteSymbols{ "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789" };

    // How far from the actor a map reaches, so that a slip with the view far away doesn't make a huge one.
    static constexpr i32 kFarthestCell{ 2048 };

    auto CaptureTiles( const scene::TilemapComponent &tilemap ) -> TileSnapshot {
        return {
            .mSource = tilemap.mSource,
            .mCellSize = tilemap.mCellSize,
            .mFirstCell = tilemap.mFirstCell,
            .mRows = tilemap.mRows,
            .mLegend = tilemap.mLegend,
        };
    }

    static auto Restore( scene::TilemapComponent &tilemap, const TileSnapshot &snapshot ) -> void {
        tilemap.mSource = snapshot.mSource;
        tilemap.mCellSize = snapshot.mCellSize;
        tilemap.mFirstCell = snapshot.mFirstCell;
        tilemap.mRows = snapshot.mRows;
        tilemap.mLegend = snapshot.mLegend;
        tilemap.MarkChanged();
    }

    static auto Measure( const TileSnapshot &snapshot ) -> usize {
        usize bytes{};

        for ( const auto &row: snapshot.mRows ) {
            bytes += row.size() + sizeof( row );
        }

        return bytes;
    }

    static auto FindTilemapOf( const EditorState &state, const u64 actor ) -> scene::TilemapComponent * {
        auto *found{ state.mActiveScene ? state.mActiveScene->FindByID( actor ) : nullptr };
        return found && found->HasComponent<scene::TilemapComponent>() ? &found->GetComponent<scene::TilemapComponent>() : nullptr;
    }

    auto RecordTiles( EditorState &state, const u64 actor, const cstr labelKey, TileSnapshot before, TileSnapshot after ) -> void {
        const auto bytes{ Measure( before ) + Measure( after ) };
        const auto apply{ [actor]( EditorState &editor, const TileSnapshot &snapshot ) {
            if ( auto *tilemap{ FindTilemapOf( editor, actor ) } ) {
                Restore( *tilemap, snapshot );
            }
        } };

        state.mHasUnsavedChanges = true;
        state.mUndo.Push( state, MKT_LOC( labelKey ), eastl::make_unique<UndoSnapshotCommand<TileSnapshot>>(
            UndoDocument{ .mKind = UndoDocumentKind::eScene }, eastl::move( before ), eastl::move( after ), apply, bytes ) );
    }

    auto CreateTilemap( EditorState &state ) -> scene::Actor * {
        auto *actor{ state.mActiveScene ? state.mActiveScene->CreateActor( MKT_LOC( "inspector_tilemap" ) ) : nullptr };

        if ( actor ) {
            actor->AddComponent<scene::TilemapComponent>();
            RecordCreatedActor( state, *actor );
            state.SelectEntity( actor );
        }

        return actor;
    }

    auto FindTile( scene::TilemapComponent &tilemap, const eastl::string_view frame ) -> scene::TileLegendEntry * {
        auto *found{ eastl::find_if( tilemap.mLegend.begin(), tilemap.mLegend.end(), [frame]( const scene::TileLegendEntry &entry ) { return frame == entry.mFrame; } ) };
        return found == tilemap.mLegend.end() ? nullptr : found;
    }

    // The tile's character in the map, which gets a new one for a tile it doesn't have. None when all are taken.
    static auto TakeSymbol( scene::TilemapComponent &tilemap, const eastl::string_view frame, const bool isSolid ) -> eastl::optional<char> {
        if ( const auto *known{ FindTile( tilemap, frame ) } ) {
            return known->mSymbol;
        }

        const auto isFree{ [&tilemap]( const char symbol ) { return kReservedSymbols.find( symbol ) == eastl::string_view::npos && !tilemap.FindLegend( symbol ); } };
        eastl::optional<char> symbol{};

        if ( const auto *favorite{ eastl::find_if( kFavoriteSymbols.begin(), kFavoriteSymbols.end(), isFree ) }; favorite != kFavoriteSymbols.end() ) {
            symbol = *favorite;
        }

        for ( auto next{ kFirstSymbol }; !symbol && next <= kLastSymbol; ++next ) {
            symbol = isFree( next ) ? eastl::optional<char>{ next } : eastl::nullopt;
        }

        if ( symbol ) {
            tilemap.mLegend.push_back( { .mSymbol = *symbol, .mFrame = eastl::string{ frame }, .mSolid = isSolid } );
        }

        return symbol;
    }

    auto GetSheetTexture( const scene::SpriteSheet &sheet ) -> renderer::rhi::TextureHandle {
        const auto &texture{ sheet.GetTexture() };
        const auto resource{ texture ? texture.GetIfReady() : nullptr };
        return resource ? resource->GetResource() : renderer::rhi::TextureHandle{};
    }

    // Every cell on the way, so that a fast stroke has no gaps ( Bresenham, 1965 ).
    static auto DrawTileLine( scene::TilemapComponent &tilemap, int2 from, const int2 &to, const char symbol ) -> void {
        const int2 distance{ glm::abs( to - from ) };
        const int2 step{ from.x < to.x ? 1 : -1, from.y < to.y ? 1 : -1 };
        auto error{ distance.x - distance.y };

        while ( true ) {
            tilemap.SetTile( from.x, from.y, symbol );

            if ( from == to ) {
                return;
            }

            const auto twice{ error * 2 };

            if ( twice > -distance.y ) {
                error -= distance.y;
                from.x += step.x;
            }

            if ( twice < distance.x ) {
                error += distance.x;
                from.y += step.y;
            }
        }
    }

    static auto DrawTileRectangle( scene::TilemapComponent &tilemap, const int2 &from, const int2 &to, const char symbol ) -> void {
        const auto low{ glm::min( from, to ) };
        const auto high{ glm::max( from, to ) };

        for ( auto y{ low.y }; y <= high.y; ++y ) {
            for ( auto x{ low.x }; x <= high.x; ++x ) {
                tilemap.SetTile( x, y, symbol );
            }
        }
    }

    // Goes no further than the map: what is empty around it has no end.
    static auto FillTiles( scene::TilemapComponent &tilemap, const int2 &start, const char symbol ) -> void {
        const auto first{ tilemap.mFirstCell };
        const int2 end{ first + int2{ tilemap.GetWidth(), tilemap.GetHeight() } };
        const auto old{ tilemap.GetTile( start.x, start.y ) };
        const auto isInside{ [&]( const int2 &cell ) { return cell.x >= first.x && cell.y >= first.y && cell.x < end.x && cell.y < end.y; } };

        if ( old == symbol || !isInside( start ) ) {
            return;
        }

        eastl::vector<int2> open{ start };

        while ( !open.empty() ) {
            const auto cell{ open.back() };
            open.pop_back();

            if ( !isInside( cell ) || tilemap.GetTile( cell.x, cell.y ) != old ) {
                continue;
            }

            tilemap.SetTile( cell.x, cell.y, symbol );

            for ( const auto &way: { int2{ 1, 0 }, int2{ -1, 0 }, int2{ 0, 1 }, int2{ 0, -1 } } ) {
                open.push_back( cell + way );
            }
        }
    }

    static auto ClampCell( const int2 &cell ) -> int2 {
        return glm::clamp( cell, int2{ -kFarthestCell }, int2{ kFarthestCell } );
    }

    auto TileGesture::FindTilemap( const EditorState &state ) const -> scene::TilemapComponent * {
        return FindTilemapOf( state, mActor );
    }

    auto TileGesture::Begin( EditorState &state, scene::Actor &actor, const int2 &cell, const bool isErasing ) -> void {
        End( state );

        const auto &tool{ state.mTileTool };
        auto &tilemap{ actor.GetComponent<scene::TilemapComponent>() };
        mBefore = CaptureTiles( tilemap );
        const auto symbol{ isErasing || tool.mTool == TileTool::eEraser ? eastl::optional<char>{ kEmptyTile } : TakeSymbol( tilemap, tool.mFrame, tool.mIsSolid ) };
        mProblem = symbol ? nullptr : "tiles_no_symbol";

        if ( !symbol ) {
            return;
        }

        mActor = actor.GetComponent<scene::TagComponent>().GetGuid();
        mTool = tool.mTool;
        mSymbol = *symbol;
        mStart = mLast = ClampCell( cell );

        if ( mTool == TileTool::eFill ) {
            FillTiles( tilemap, mStart, mSymbol );
        }
        else {
            tilemap.SetTile( mStart.x, mStart.y, mSymbol );
        }
    }

    auto TileGesture::Update( EditorState &state, const int2 &cell ) -> void {
        auto *tilemap{ FindTilemap( state ) };
        const auto next{ ClampCell( cell ) };

        if ( !tilemap || next == mLast || mTool == TileTool::eFill ) {
            return;
        }

        if ( mTool == TileTool::eRectangle ) {
            // The one from before goes: only the tile's own entry stays.
            tilemap->mFirstCell = mBefore.mFirstCell;
            tilemap->mRows = mBefore.mRows;
            DrawTileRectangle( *tilemap, mStart, next, mSymbol );
        }
        else {
            DrawTileLine( *tilemap, mLast, next, mSymbol );
        }

        tilemap->MarkChanged();
        mLast = next;
    }

    auto TileGesture::End( EditorState &state ) -> void {
        const auto actor{ eastl::exchange( mActor, 0 ) };

        if ( const auto *tilemap{ FindTilemapOf( state, actor ) } ) {
            if ( auto after{ CaptureTiles( *tilemap ) }; !( after == mBefore ) ) {
                RecordTiles( state, actor, "undo_paint_tiles", eastl::move( mBefore ), eastl::move( after ) );
            }
        }

        mBefore = {};
    }

    auto TileGesture::IsActive() const -> bool {
        return mActor != 0;
    }

    auto TileGesture::GetProblem() const -> cstr {
        return mProblem;
    }
}// namespace mikoto::editor
