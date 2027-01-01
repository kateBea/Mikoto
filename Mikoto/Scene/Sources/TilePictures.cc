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

#include <glm/common.hpp>

#include <Core/Profiler.hh>

#include <Scene/TilePictures.hh>

namespace mikoto::scene {
    using namespace core;

    TilePictures::TilePictures( const TilemapComponent &tilemap, const SpriteSheet &sheet )
        : mTilemap{ tilemap } {
        MKT_BEGIN_PROFILER();

        for ( const auto &entry: tilemap.mLegend ) {
            // The first one counts, as in FindLegend.
            const auto [found, isNew]{ mTiles.try_emplace( static_cast<u32>( entry.mSymbol ) ) };

            if ( !isNew ) {
                continue;
            }

            auto &tile{ found->second };
            tile.mEntry = &entry;

            for ( const auto &name: entry.mFrames ) {
                tile.mFrames.push_back( sheet.Find( name ) );
            }

            if ( entry.mKind == TileKind::eSingle || tile.mFrames.empty() ) {
                tile.mFrames.assign( 1, sheet.Find( entry.mFrame ) );
            }
        }
    }

    // The same number for the same cell, without a pattern that the eye would see ( the mixing steps of MurmurHash3 ).
    // https://github.com/aappleby/smhasher/blob/master/src/MurmurHash3.cpp
    static auto HashCell( const i32 x, const i32 y ) -> u32 {
        auto hash{ static_cast<u32>( x ) * 0x8DA6B343u ^ static_cast<u32>( y ) * 0xD8163841u };
        hash ^= hash >> 16;
        hash *= 0x85EBCA6Bu;
        hash ^= hash >> 13;
        hash *= 0xC2B2AE35u;
        hash ^= hash >> 16;
        return hash;
    }

    auto GetEdgeFrame( const bool hasLeft, const bool hasRight, const bool hasUp, const bool hasDown ) -> usize {
        static constexpr usize kColumns{ 3 };

        // Without a neighbor on either side, or with both, it is the middle.
        const auto getPlace{ []( const bool hasBefore, const bool hasAfter ) -> usize { return hasBefore == hasAfter ? 1 : hasAfter ? 0 : 2; } };
        return getPlace( hasUp, hasDown ) * kColumns + getPlace( hasLeft, hasRight );
    }

    auto TilePictures::Find( const i32 x, const i32 y ) const -> TilePicture {
        const auto symbol{ mTilemap.GetTile( x, y ) };
        const auto found{ symbol == kNoTile ? mTiles.end() : mTiles.find( static_cast<u32>( symbol ) ) };

        if ( found == mTiles.end() ) {
            return {};
        }

        const auto &[entry, frames]{ found->second };
        usize picked{};

        if ( entry->mKind == TileKind::eEdges && frames.size() >= TileLegendEntry::kEdgeFrames ) {
            const auto isSame{ [&]( const i32 column, const i32 row ) { return mTilemap.GetTile( column, row ) == symbol; } };
            picked = GetEdgeFrame( isSame( x - 1, y ), isSame( x + 1, y ), isSame( x, y + 1 ), isSame( x, y - 1 ) );
        }
        else if ( entry->mKind == TileKind::eMix ) {
            picked = HashCell( x, y ) % frames.size();
        }

        return { .mFrame = frames[picked], .mTile = entry, .mTurn = mTilemap.GetTurn( x, y ) };
    }

    auto GetMotionOffset( const TileMotion &motion, const SpriteFrame &frame, const f64 time ) -> float2 {
        if ( motion.mPictures < 2 || motion.mPicturesPerSecond <= 0.0f ) {
            return {};
        }

        const auto picture{ static_cast<u64>( glm::max( time, 0.0 ) * motion.mPicturesPerSecond ) % motion.mPictures };
        const auto texel{ float2{ frame.mUv.z - frame.mUv.x, frame.mUv.w - frame.mUv.y } / glm::max( frame.mPixels, float2{ 1.0f } ) };
        return float2{ motion.mStep } * texel * static_cast<f32>( picture );
    }

}// namespace mikoto::scene
