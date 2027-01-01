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


#include <algorithm>

#include <EASTL/algorithm.h>
#include <EASTL/utility.h>

#include <glm/common.hpp>

#include <Scene/Components/SpriteComponents.hh>

#include <Text/Utility.hh>

namespace mikoto::scene {

    /** An animation by its name: the sprite's own first, then the sheet's. */
    static auto FindAnimation( const SpriteRendererComponent &sprite, const SpriteSheet *sheet, const eastl::string_view name ) -> const SpriteAnimation * {
        const auto find{ [name]( const auto &animations ) -> const SpriteAnimation * {
            const auto found{ eastl::find_if( animations.begin(), animations.end(), [&]( const SpriteAnimation &entry ) { return entry.mName == name; } ) };
            return found != animations.end() ? &*found : nullptr;
        } };

        const auto *own{ name.empty() ? nullptr : find( sprite.mAnimations ) };
        return own || name.empty() || !sheet ? own : find( sheet->GetAnimations() );
    }

    auto SpritePlayback::Play( const SpriteRendererComponent &sprite, const SpriteSheet *sheet, const eastl::string_view animation ) -> bool {
        if ( !FindAnimation( sprite, sheet, animation ) ) {
            return false;
        }

        // Asking again for the running animation keeps it going ( a walk while walking ).
        if ( mPlaying && mAnimation == animation ) {
            return true;
        }

        mAnimation = animation;
        mTime = 0.0f;
        mNextStep = 0;
        mPlaying = true;
        return true;
    }

    auto SpritePlayback::Stop() -> void {
        mPlaying = false;
    }

    auto SpritePlayback::IsPlaying() const -> bool {
        return mPlaying;
    }

    auto SpritePlayback::GetAnimation() const -> const eastl::string & {
        return mAnimation;
    }

    auto SpritePlayback::Advance( const SpriteRendererComponent &sprite, const SpriteSheet *sheet, const core::f32 seconds ) -> void {
        mEvents.clear();
        const auto *animation{ mPlaying ? FindAnimation( sprite, sheet, mAnimation ) : nullptr };

        if ( !animation || animation->mFrames.empty() || seconds <= 0.0f ) {
            return;
        }

        mTime += seconds;
        const auto count{ animation->mFrames.size() };
        const auto step{ animation->GetStep( mTime ) };

        // After a long frame, no more than one round of events.
        mNextStep = step >= count ? std::max<core::u64>( mNextStep, step + 1 - count ) : mNextStep;

        for ( ; mNextStep <= step; ++mNextStep ) {
            for ( const auto &event: animation->mEvents ) {
                if ( event.mFrame == mNextStep % count ) {
                    mEvents.push_back( event.mName );
                }
            }
        }

        mPlaying = !animation->IsOver( mTime );
    }

    auto SpritePlayback::TakeEvents() -> eastl::vector<eastl::string> {
        return eastl::exchange( mEvents, {} );
    }

    auto SpritePlayback::Reset( const SpriteRendererComponent &sprite, const SpriteSheet *sheet ) -> void {
        mAnimation.clear();
        mEvents.clear();
        mPlaying = false;
        mTime = 0.0f;
        mNextStep = 0;

        if ( !sprite.mDefaultAnimation.empty() ) {
            ( void )Play( sprite, sheet, sprite.mDefaultAnimation );
        }
    }

    auto SpritePlayback::GetFrame( const SpriteRendererComponent &sprite, const SpriteSheet &sheet ) const -> const SpriteFrame * {
        if ( sheet.GetFrames().empty() ) {
            return nullptr;
        }

        if ( const auto *animation{ FindAnimation( sprite, &sheet, mAnimation ) }; animation && !animation->mFrames.empty() ) {
            if ( const auto *frame{ sheet.Find( animation->mFrames[animation->GetStep( mTime ) % animation->mFrames.size()] ) } ) {
                return frame;
            }
        }

        if ( const auto *frame{ sprite.mFrame.empty() ? nullptr : sheet.Find( sprite.mFrame ) } ) {
            return frame;
        }

        return &sheet.GetFrames().front();
    }

    // A sheet that cannot be read is tried again, so a file that appears later shows.
    auto SpriteSheetSlot::Follow( const filesystem::Path &source ) -> void {
        if ( mSource != source || !mSheet || mRevision != SpriteSheet::GetRevision() ) {
            mSource = source;
            mSheet = source.IsEmpty() ? nullptr : SpriteSheet::Load( source );
            mRevision = SpriteSheet::GetRevision();
        }
    }

    auto SpriteSheetSlot::GetSheet() const -> const eastl::shared_ptr<const SpriteSheet> & {
        return mSheet;
    }

    // =================================================
    // Tile maps
    // =================================================

    // Turns are digits in the scene file.
    static constexpr char kFirstTurn{ '0' };

    auto TileTurn::IsMirrored() const -> bool {
        return ( mValue & kMirrored ) != 0;
    }

    auto TileTurn::GetQuarters() const -> core::u32 {
        return mValue & kQuarters;
    }

    static auto MakeTurn( const core::u32 quarters, const bool isMirrored ) -> TileTurn {
        return { static_cast<core::u8>( ( quarters & TileTurn::kQuarters ) | ( isMirrored ? TileTurn::kMirrored : 0u ) ) };
    }

    auto TileTurn::TurnRight() const -> TileTurn {
        return MakeTurn( GetQuarters() + 1, IsMirrored() );
    }

    // A mirror turns a turn to the right into one to the left.
    auto TileTurn::FlipX() const -> TileTurn {
        return MakeTurn( 4 - GetQuarters(), !IsMirrored() );
    }

    auto TileTurn::FlipY() const -> TileTurn {
        return FlipX().TurnRight().TurnRight();
    }

    auto WriteTileSymbols( const eastl::u32string_view symbols ) -> eastl::string {
        text::UnicodeString unicode{};

        for ( const auto symbol: symbols ) {
            unicode.Append( text::CodePoint{ symbol } );
        }

        return unicode.ToUtf8();
    }

    auto ReadTileSymbols( const eastl::string_view utf8 ) -> eastl::u32string {
        eastl::u32string symbols{};

        text::ForEachUtf8CodePoint( utf8, [&symbols]( const auto codepoint ) {
            symbols.push_back( static_cast<TileSymbol>( codepoint ) );
        } );

        return symbols;
    }

    auto TilemapComponent::GetWidth() const -> core::i32 {
        core::usize width{};

        for ( const auto &row: mRows ) {
            width = std::max( width, row.size() );
        }

        return static_cast<core::i32>( width );
    }

    auto TilemapComponent::GetHeight() const -> core::i32 {
        return static_cast<core::i32>( mRows.size() );
    }

    auto TilemapComponent::FindRow( const core::i32 y ) const -> eastl::optional<core::usize> {
        const auto line{ GetHeight() - 1 - ( y - mFirstCell.y ) };
        return line >= 0 && line < GetHeight() ? eastl::optional<core::usize>{ static_cast<core::usize>( line ) } : eastl::nullopt;
    }

    // Each rectangle takes the widest free run of a row, then grows upward while the rows above hold the same run. Merged
    // floors have no inner seams for a sliding body to catch on ( Box2D's ghost collisions:
    // https://box2d.org/posts/2020/06/ghost-collisions/ ).
    auto TilemapComponent::FindRectangles( bool ( *isWanted )( const TileLegendEntry & ) ) const -> eastl::vector<core::float2> {
        const auto width{ GetWidth() };
        const auto height{ GetHeight() };
        eastl::vector<bool> used( static_cast<core::usize>( width * height ), false );
        eastl::vector<core::float2> rectangles{};

        const auto isFree = [&]( const core::i32 x, const core::i32 y ) {
            const auto *entry{ FindLegend( GetTile( mFirstCell.x + x, mFirstCell.y + y ) ) };
            return entry != nullptr && isWanted( *entry ) && !used[static_cast<core::usize>( y * width + x )];
        };

        for ( core::i32 y{}; y < height; ++y ) {
            for ( core::i32 x{}; x < width; ++x ) {
                if ( !isFree( x, y ) ) {
                    continue;
                }

                core::i32 right{ x };

                while ( right + 1 < width && isFree( right + 1, y ) ) {
                    ++right;
                }

                core::i32 top{ y };

                const auto isRowFree = [&]( const core::i32 row ) {
                    for ( core::i32 column{ x }; column <= right; ++column ) {
                        if ( !isFree( column, row ) ) {
                            return false;
                        }
                    }

                    return true;
                };

                while ( top + 1 < height && isRowFree( top + 1 ) ) {
                    ++top;
                }

                for ( core::i32 row{ y }; row <= top; ++row ) {
                    for ( core::i32 column{ x }; column <= right; ++column ) {
                        used[static_cast<core::usize>( row * width + column )] = true;
                    }
                }

                rectangles.push_back( core::float2{ mFirstCell + core::int2{ x, y } } * mCellSize );
                rectangles.push_back( core::float2{ mFirstCell + core::int2{ right + 1, top + 1 } } * mCellSize );
            }
        }

        return rectangles;
    }

    auto TilemapComponent::GetTile( const core::i32 x, const core::i32 y ) const -> TileSymbol {
        const auto line{ FindRow( y ) };
        const auto column{ x - mFirstCell.x };

        if ( !line || column < 0 ) {
            return kNoTile;
        }

        const auto &row{ mRows[*line] };
        return static_cast<core::usize>( column ) < row.size() ? row[static_cast<core::usize>( column )] : kNoTile;
    }

    auto TilemapComponent::GetTurn( const core::i32 x, const core::i32 y ) const -> TileTurn {
        const auto line{ FindRow( y ) };
        const auto column{ x - mFirstCell.x };

        if ( !line || column < 0 || *line >= mTurns.size() || static_cast<core::usize>( column ) >= mTurns[*line].size() ) {
            return {};
        }

        return { static_cast<core::u8>( glm::clamp( mTurns[*line][static_cast<core::usize>( column )] - kFirstTurn, 0, TileTurn::kCount - 1 ) ) };
    }

    auto TilemapComponent::SetTile( const core::i32 x, const core::i32 y, const TileSymbol symbol, const TileTurn turn ) -> void {
        // What is empty outside the grid stays that way without growing it.
        if ( symbol == kNoTile && GetTile( x, y ) == kNoTile ) {
            return;
        }

        if ( x < mFirstCell.x ) {
            const auto added{ static_cast<core::usize>( mFirstCell.x - x ) };

            for ( auto &row: mRows ) {
                row = eastl::u32string( added, kNoTile ) + row;
            }

            for ( auto &row: mTurns ) {
                row = row.empty() ? row : eastl::string( added, kFirstTurn ) + row;
            }

            mFirstCell.x = x;
        }

        // Rows count from the top: growing downward adds them at the end, growing upward in front.
        if ( y < mFirstCell.y ) {
            mRows.resize( mRows.size() + static_cast<core::usize>( mFirstCell.y - y ) );
            mFirstCell.y = y;
        }

        if ( const auto height{ y - mFirstCell.y + 1 }; height > GetHeight() ) {
            const auto added{ static_cast<core::usize>( height - GetHeight() ) };
            mRows.insert( mRows.begin(), added, eastl::u32string{} );

            if ( !mTurns.empty() ) {
                mTurns.insert( mTurns.begin(), added, eastl::string{} );
            }
        }

        const auto line{ *FindRow( y ) };
        const auto column{ static_cast<core::usize>( x - mFirstCell.x ) };
        auto &row{ mRows[line] };

        if ( row.size() <= column ) {
            row.resize( column + 1, kNoTile );
        }

        row[column] = symbol;

        // Most maps have none.
        if ( turn != GetTurn( x, y ) ) {
            mTurns.resize( mRows.size() );
            auto &turns{ mTurns[line] };

            if ( turns.size() <= column ) {
                turns.resize( column + 1, kFirstTurn );
            }

            turns[column] = static_cast<char>( kFirstTurn + turn.mValue );
        }

        MarkChanged();
    }

    auto TilemapComponent::FindLegend( const TileSymbol symbol ) const -> const TileLegendEntry * {
        const auto found{ eastl::find_if( mLegend.begin(), mLegend.end(), [&]( const TileLegendEntry &entry ) { return entry.mSymbol == symbol; } ) };
        return found != mLegend.end() ? &*found : nullptr;
    }

    auto TilemapComponent::GetRevision() const -> core::u64 {
        return mRevision;
    }

    auto TilemapComponent::MarkChanged() -> void {
        ++mRevision;
    }

}// namespace mikoto::scene
