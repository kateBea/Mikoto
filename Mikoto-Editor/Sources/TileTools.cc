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

    /** Characters for tiles, both ends included. */
    struct SymbolRange {
        scene::TileSymbol mFirst{};
        scene::TileSymbol mLast{};
    };

    // A map is typed in the scene file: every kind of tile is a character that needs no escape there. Letters come first, which
    // are easy to tell apart, and Chinese characters last, of which there are more than any map has tiles.
    static constexpr eastl::array kSymbolRanges{
        SymbolRange{ U'A', U'Z' },
        SymbolRange{ U'a', U'z' },
        SymbolRange{ U'0', U'9' },
        SymbolRange{ U'#', U'/' },
        SymbolRange{ U':', U'@' },
        SymbolRange{ 0x00C0, 0x017F },
        SymbolRange{ 0x4E00, 0x9FFF },
    };

    // How far from the actor a map reaches, so that a slip with the view far away doesn't make a huge one.
    static constexpr i32 kFarthestCell{ 2048 };

    auto CaptureTiles( const scene::TilemapComponent &tilemap ) -> TileSnapshot {
        return {
            .mSource = tilemap.mSource,
            .mCellSize = tilemap.mCellSize,
            .mFirstCell = tilemap.mFirstCell,
            .mRows = tilemap.mRows,
            .mTurns = tilemap.mTurns,
            .mLegend = tilemap.mLegend,
        };
    }

    static auto Restore( scene::TilemapComponent &tilemap, const TileSnapshot &snapshot ) -> void {
        tilemap.mSource = snapshot.mSource;
        tilemap.mCellSize = snapshot.mCellSize;
        tilemap.mFirstCell = snapshot.mFirstCell;
        tilemap.mRows = snapshot.mRows;
        tilemap.mTurns = snapshot.mTurns;
        tilemap.mLegend = snapshot.mLegend;
        tilemap.MarkChanged();
    }

    static auto Measure( const TileSnapshot &snapshot ) -> usize {
        usize bytes{};

        for ( const auto &row: snapshot.mRows ) {
            bytes += row.size() * sizeof( scene::TileSymbol ) + sizeof( row );
        }

        for ( const auto &row: snapshot.mTurns ) {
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

    auto FindTile( scene::TilemapComponent &tilemap, const scene::TileLegendEntry &tile ) -> scene::TileLegendEntry * {
        auto *found{ eastl::find_if( tilemap.mLegend.begin(), tilemap.mLegend.end(), [&tile]( const scene::TileLegendEntry &entry ) {
            return entry.mKind == tile.mKind && ( tile.mKind == scene::TileKind::eSingle ? entry.mFrame == tile.mFrame : entry.mFrames == tile.mFrames );
        } ) };
        return found == tilemap.mLegend.end() ? nullptr : found;
    }

    // The tile's character in the map, which gets a new one for a tile it doesn't have. None when all are taken.
    static auto TakeSymbol( scene::TilemapComponent &tilemap, const scene::TileLegendEntry &tile ) -> eastl::optional<scene::TileSymbol> {
        if ( const auto *known{ FindTile( tilemap, tile ) } ) {
            return known->mSymbol;
        }

        for ( const auto &[first, last]: kSymbolRanges ) {
            for ( auto symbol{ first }; symbol <= last; ++symbol ) {
                if ( !tilemap.FindLegend( symbol ) ) {
                    tilemap.mLegend.push_back( tile );
                    tilemap.mLegend.back().mSymbol = symbol;
                    return symbol;
                }
            }
        }

        return eastl::nullopt;
    }

    // =================================================
    // Patterns
    // =================================================

    static auto GetPlace( const int2 &place, const int2 &size ) -> usize {
        return static_cast<usize>( place.y * size.x + place.x );
    }

    auto TilePattern::Get( const int2 &place ) const -> const TilePatternCell & {
        return mCells[GetPlace( place, mSize )];
    }

    auto MakeTilePattern( const TileToolState &tool ) -> TilePattern {
        const auto makeTile{ [&tool]( const eastl::string &frame ) {
            return scene::TileLegendEntry{ .mFrame = frame, .mSolid = tool.mIsSolid, .mKind = tool.mKind, .mMotion = tool.mMotion };
        } };

        if ( tool.mKind != scene::TileKind::eSingle ) {
            const bool isEdges{ tool.mKind == scene::TileKind::eEdges };
            const auto &frames{ isEdges ? tool.mEdges : tool.mMix };

            if ( frames.empty() || ( isEdges && frames.size() != scene::TileLegendEntry::kEdgeFrames ) ) {
                return {};
            }

            auto tile{ makeTile( frames[isEdges ? scene::TileLegendEntry::kEdgeFrames / 2 : 0] ) };
            tile.mFrames = frames;
            TilePattern pattern{ .mSize = { 1, 1 } };
            pattern.mCells.push_back( { .mTile = eastl::move( tile ), .mTurn = isEdges ? scene::TileTurn{} : tool.mTurn } );
            return pattern;
        }

        const auto &size{ tool.mStampSize };

        if ( tool.mStamp.empty() || tool.mStamp.size() != static_cast<usize>( size.x * size.y ) ) {
            return {};
        }

        // The places move with the picture, each tile turned by itself.
        const bool isUpright{ tool.mTurn.GetQuarters() % 2 == 0 };
        TilePattern pattern{ .mSize = isUpright ? size : int2{ size.y, size.x } };
        pattern.mCells.resize( tool.mStamp.size() );

        for ( int2 place{}; place.y < size.y; ++place.y ) {
            for ( place.x = 0; place.x < size.x; ++place.x ) {
                int2 target{ tool.mTurn.IsMirrored() ? size.x - 1 - place.x : place.x, place.y };
                auto height{ size.y };
                auto width{ size.x };

                for ( u32 quarter{}; quarter < tool.mTurn.GetQuarters(); ++quarter ) {
                    target = { height - 1 - target.y, target.x };
                    eastl::swap( width, height );
                }

                if ( const auto &frame{ tool.mStamp[GetPlace( place, size )] }; !frame.empty() ) {
                    pattern.mCells[GetPlace( target, pattern.mSize )] = { .mTile = makeTile( frame ), .mTurn = tool.mTurn };
                }
            }
        }

        return pattern;
    }

    auto GetPatternCorner( const int2 &cell, const int2 &size ) -> int2 {
        return { cell.x - ( size.x - 1 ) / 2, cell.y + ( size.y - 1 ) / 2 };
    }

    auto PickTile( TileToolState &tool, const scene::TilemapComponent &tilemap, const int2 &cell ) -> void {
        const auto *tile{ tilemap.FindLegend( tilemap.GetTile( cell.x, cell.y ) ) };

        if ( !tile ) {
            return;
        }

        tool.mKind = tile->mKind;
        tool.mTurn = tilemap.GetTurn( cell.x, cell.y );
        tool.mIsSolid = tile->mSolid;
        tool.mMotion = tile->mMotion;

        switch ( tile->mKind ) {
            case scene::TileKind::eEdges: tool.mEdges = tile->mFrames; break;
            case scene::TileKind::eMix: tool.mMix = tile->mFrames; break;

            default:
                tool.mStampSize = { 1, 1 };
                tool.mStamp.assign( 1, tile->mFrame );
                break;
        }

        tool.mTool = tool.mTool == TileTool::ePicker || tool.mTool == TileTool::eEraser ? TileTool::eBrush : tool.mTool;
    }

    auto GetTurnedUvs( const scene::SpriteFrame &frame, const scene::TileTurn turn ) -> eastl::array<ImVec2, 4> {
        const auto left{ turn.IsMirrored() ? frame.mUv.z : frame.mUv.x };
        const auto right{ turn.IsMirrored() ? frame.mUv.x : frame.mUv.z };
        eastl::array<ImVec2, 4> corners{ ImVec2{ left, frame.mUv.y }, ImVec2{ right, frame.mUv.y }, ImVec2{ right, frame.mUv.w }, ImVec2{ left, frame.mUv.w } };
        eastl::rotate( corners.begin(), corners.end() - turn.GetQuarters(), corners.end() );
        return corners;
    }

    auto GetSheetTexture( const scene::SpriteSheet &sheet ) -> renderer::rhi::TextureHandle {
        return sheet.GetTexture( sheet.GetLook() );
    }

    // =================================================
    // Painting
    // =================================================

    static auto RoundDown( const i32 value, const i32 step ) -> i32 {
        return static_cast<i32>( glm::floor( static_cast<f32>( value ) / static_cast<f32>( step ) ) ) * step;
    }

    auto TileGesture::PaintCell( scene::TilemapComponent &tilemap, const int2 &cell ) const -> void {
        const auto &size{ mPattern.mSize };
        const int2 offset{ cell.x - mCorner.x, mCorner.y - cell.y };

        if ( const auto &[tile, turn]{ mPattern.Get( { offset.x - RoundDown( offset.x, size.x ), offset.y - RoundDown( offset.y, size.y ) } ) }; tile ) {
            tilemap.SetTile( cell.x, cell.y, tile->mSymbol, turn );
        }
    }

    // All of the pattern. While the brush is down the stamps lie side by side, never over each other.
    auto TileGesture::PaintStamp( scene::TilemapComponent &tilemap, const int2 &cell ) const -> void {
        const auto &size{ mPattern.mSize };
        const auto corner{ GetPatternCorner( cell, size ) };
        const int2 first{ mCorner.x + RoundDown( corner.x - mCorner.x, size.x ), mCorner.y + RoundDown( corner.y - mCorner.y, size.y ) };

        for ( int2 place{}; place.y < size.y; ++place.y ) {
            for ( place.x = 0; place.x < size.x; ++place.x ) {
                PaintCell( tilemap, { first.x + place.x, first.y - place.y } );
            }
        }
    }

    // Every cell on the way, so that a fast stroke has no gaps ( Bresenham, 1965 ).
    auto TileGesture::PaintLine( scene::TilemapComponent &tilemap, int2 from, const int2 &to ) const -> void {
        const int2 distance{ glm::abs( to - from ) };
        const int2 step{ from.x < to.x ? 1 : -1, from.y < to.y ? 1 : -1 };
        auto error{ distance.x - distance.y };

        while ( true ) {
            PaintStamp( tilemap, from );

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

    auto TileGesture::PaintRectangle( scene::TilemapComponent &tilemap, const int2 &from, const int2 &to ) const -> void {
        const auto low{ glm::min( from, to ) };
        const auto high{ glm::max( from, to ) };

        for ( auto y{ low.y }; y <= high.y; ++y ) {
            for ( auto x{ low.x }; x <= high.x; ++x ) {
                PaintCell( tilemap, { x, y } );
            }
        }
    }

    // Goes no further than the map: what is empty around it has no end.
    auto TileGesture::Fill( scene::TilemapComponent &tilemap, const int2 &start ) const -> void {
        const auto first{ tilemap.mFirstCell };
        const int2 size{ tilemap.GetWidth(), tilemap.GetHeight() };
        const auto old{ tilemap.GetTile( start.x, start.y ) };
        eastl::vector<bool> known( static_cast<usize>( size.x * size.y ), false );
        eastl::vector<int2> open{ start };
        eastl::vector<int2> found{};

        while ( !open.empty() ) {
            const auto cell{ open.back() };
            open.pop_back();
            const auto place{ cell - first };

            if ( place.x < 0 || place.y < 0 || place.x >= size.x || place.y >= size.y || known[GetPlace( place, size )] || tilemap.GetTile( cell.x, cell.y ) != old ) {
                continue;
            }

            known[GetPlace( place, size )] = true;
            found.push_back( cell );

            for ( const auto &way: { int2{ 1, 0 }, int2{ -1, 0 }, int2{ 0, 1 }, int2{ 0, -1 } } ) {
                open.push_back( cell + way );
            }
        }

        // Painted at the end: a pattern can hold the tile that it replaces.
        for ( const auto &cell: found ) {
            PaintCell( tilemap, cell );
        }
    }

    static auto ClampCell( const int2 &cell ) -> int2 {
        return glm::clamp( cell, int2{ -kFarthestCell }, int2{ kFarthestCell } );
    }

    auto TileGesture::FindTilemap( const EditorState &state ) const -> scene::TilemapComponent * {
        return FindTilemapOf( state, mActor );
    }

    auto TileGesture::TakeSymbols( scene::TilemapComponent &tilemap ) -> bool {
        for ( auto &cell: mPattern.mCells ) {
            if ( cell.mTile ) {
                const auto symbol{ TakeSymbol( tilemap, *cell.mTile ) };

                if ( !symbol ) {
                    return false;
                }

                cell.mTile->mSymbol = *symbol;
            }
        }

        return true;
    }

    auto TileGesture::Begin( EditorState &state, scene::Actor &actor, const int2 &cell, const bool isErasing ) -> void {
        End( state );

        const auto &tool{ state.mTileTool };
        const auto &tag{ actor.GetComponent<scene::TagComponent>() };
        auto &tilemap{ actor.GetComponent<scene::TilemapComponent>() };
        mProblem = tag.IsPickable() ? nullptr : "tiles_locked";

        if ( mProblem ) {
            return;
        }

        mBefore = CaptureTiles( tilemap );

        if ( isErasing || tool.mTool == TileTool::eEraser ) {
            mPattern = { .mSize = { 1, 1 }, .mCells = { TilePatternCell{ .mTile = scene::TileLegendEntry{ .mSymbol = scene::kNoTile } } } };
        }
        else {
            mPattern = MakeTilePattern( tool );
            mProblem = mPattern.mCells.empty() ? "tiles_nothing_picked" : TakeSymbols( tilemap ) ? nullptr : "tiles_no_symbol";

            if ( mProblem ) {
                return;
            }
        }

        mActor = tag.GetGuid();
        mTool = tool.mTool;
        mStart = mLast = ClampCell( cell );
        mCorner = mTool == TileTool::eRectangle || mTool == TileTool::eFill ? mStart : GetPatternCorner( mStart, mPattern.mSize );

        if ( mTool == TileTool::eFill ) {
            Fill( tilemap, mStart );
        }
        else if ( mTool == TileTool::eRectangle ) {
            PaintCell( tilemap, mStart );
        }
        else {
            PaintStamp( tilemap, mStart );
        }

        tilemap.MarkChanged();
    }

    auto TileGesture::Update( EditorState &state, const int2 &cell ) -> void {
        auto *tilemap{ FindTilemap( state ) };
        const auto next{ ClampCell( cell ) };

        if ( !tilemap || next == mLast || mTool == TileTool::eFill ) {
            return;
        }

        if ( mTool == TileTool::eRectangle ) {
            // The one from before goes: only the tiles' own entries stay.
            tilemap->mFirstCell = mBefore.mFirstCell;
            tilemap->mRows = mBefore.mRows;
            tilemap->mTurns = mBefore.mTurns;
            mCorner = { glm::min( mStart.x, next.x ), glm::max( mStart.y, next.y ) };
            PaintRectangle( *tilemap, mStart, next );
        }
        else {
            PaintLine( *tilemap, mLast, next );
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
