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
#include <EASTL/sort.h>

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>

#include <Core/Profiler.hh>

#include <Renderer/ForwardRenderer/Passes/LampShadows.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>

namespace mikoto::renderer {

    using namespace core;

    static constexpr u32 kLargestTile{ 2048 };
    static constexpr u32 kSmallestTile{ 64 };

    // How shaders read a tile ( base/ShadowMap_Helpers.slang ).
    static constexpr u32 kTileStep{ 64 };
    static constexpr u32 kTilePlaceBits{ 10 };
    static constexpr u32 kMissingTile{ ~u32{} };

    // Texels around a face of the cube that only the filter reads.
    static constexpr f32 kFaceBorder{ 2.0f };

    // Texels per pixel that the lamp's reach takes on the screen. A face of the cube sees a quarter of the way around.
    static constexpr f32 kSpotTexelsPerPixel{ 1.0f };
    static constexpr f32 kFaceTexelsPerPixel{ 0.5f };

    // A map keeps its size while the wanted one stays between these shares of it, so that it doesn't change to and fro.
    static constexpr f32 kKeepAbove{ 0.4f };
    static constexpr f32 kKeepBelow{ 1.25f };

    static constexpr u32 kMostHalvings{ 4 };
    // Sizes go up again only once they would leave this much of the texture free.
    static constexpr f32 kRoomToGrow{ 0.8f };

    static constexpr f32 kFadeStep{ 1.0f / 15.0f };// a frame

    // Lamps out of sight keep their maps for this many frames, unless somebody else needs the room.
    static constexpr u64 kFramesToKeep{ 120 };

    // Even what never seems to change is drawn again now and then: clusters may have streamed in.
    static constexpr u64 kOldestMap{ 240 };

    // How often a lamp looks for things in its reach that never stand still.
    static constexpr u64 kRestlessInterval{ 64 };

    // The first lamps follow what moves every frame, the others every second one.
    static constexpr u32 kEveryFrameLamps{ 8 };

    // With more changes than this, everything counts as changed.
    static constexpr usize kMostChanges{ 4096 };

    // ------------------------------------------------------------------------------------
    // Tiles
    // ------------------------------------------------------------------------------------

    auto ShadowTileAtlas::GetLargestTile() -> u32 {
        return kLargestTile;
    }

    auto ShadowTileAtlas::GetSmallestTile() -> u32 {
        return kSmallestTile;
    }

    auto ShadowTileAtlas::GetLevel( const u32 size ) -> usize {
        usize level{};

        while ( ( kLargestTile >> level ) > size ) {
            ++level;
        }

        return level;
    }

    auto ShadowTileAtlas::Reset( const uint2 size ) -> void {
        for ( auto &places: mFree ) {
            places.clear();
        }

        for ( u32 y{}; y < size.y; y += kLargestTile ) {
            for ( u32 x{}; x < size.x; x += kLargestTile ) {
                mFree[0].push_back( { x, y } );
            }
        }
    }

    auto ShadowTileAtlas::Take( const u32 size ) -> ShadowTile {
        const auto wanted{ GetLevel( size ) };
        auto level{ wanted };

        while ( mFree[level].empty() ) {
            if ( level == 0 ) {
                return {};
            }

            --level;
        }

        const auto place{ mFree[level].back() };
        mFree[level].pop_back();

        // Halve it until it fits, and keep the other three quarters.
        while ( level < wanted ) {
            ++level;
            const auto half{ kLargestTile >> level };
            mFree[level].push_back( place + uint2{ half, 0 } );
            mFree[level].push_back( place + uint2{ 0, half } );
            mFree[level].push_back( place + uint2{ half, half } );
        }

        return { .mPlace = place, .mSize = size };
    }

    auto ShadowTileAtlas::Return( const ShadowTile &tile ) -> void {
        auto level{ GetLevel( tile.mSize ) };
        auto place{ tile.mPlace };

        // Four free quarters become one tile again.
        while ( level > 0 ) {
            const auto side{ kLargestTile >> level };
            const auto parent{ place / ( side * 2 ) * ( side * 2 ) };
            auto &places{ mFree[level] };
            const auto isSibling{ [&]( const uint2 other ) { return other / ( side * 2 ) * ( side * 2 ) == parent; } };

            if ( eastl::count_if( places.begin(), places.end(), isSibling ) < 3 ) {
                break;
            }

            places.erase( eastl::remove_if( places.begin(), places.end(), isSibling ), places.end() );
            place = parent;
            --level;
        }

        mFree[level].push_back( place );
    }

    // ------------------------------------------------------------------------------------
    // Views
    // ------------------------------------------------------------------------------------

    auto ShadowLamp::HasSamePose( const ShadowLamp &other ) const -> bool {
        return mType == other.mType && mPosition == other.mPosition && mDirection == other.mDirection && mRange == other.mRange &&
               mOuterCosine == other.mOuterCosine && mClearance == other.mClearance && mLeftOutObject == other.mLeftOutObject;
    }

    static auto GetFaceCount( const ShadowLamp &lamp ) -> u32 {
        return lamp.mType == LightType::eSpot ? 1u : kLampFaces;
    }

    static auto GetFaceMatrix( const ShadowLamp &lamp, const u32 face, const u32 size ) -> float4x4 {
        const f32 farPlane{ glm::max( lamp.mRange, 0.02f ) };
        const f32 nearPlane{ glm::clamp( lamp.mClearance, glm::max( 0.001f, farPlane * 0.001f ), farPlane * 0.5f ) };

        if ( lamp.mType == LightType::eSpot ) {
            const float3 up{ glm::abs( lamp.mDirection.y ) > 0.99f ? float3{ 0, 0, 1 } : float3{ 0, 1, 0 } };
            const f32 angle{ glm::acos( glm::clamp( lamp.mOuterCosine, 0.001f, 0.99999f ) ) };
            return glm::perspectiveRH_ZO( angle * 2.0f, 1.0f, nearPlane, farPlane ) * glm::lookAtRH( lamp.mPosition, lamp.mPosition + lamp.mDirection, up );
        }

        static constexpr eastl::array<float3, kLampFaces> kDirections{ { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } } };
        static constexpr eastl::array<float3, kLampFaces> kUps{ { { 0, -1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 0, -1, 0 }, { 0, -1, 0 } } };

        // Wider than a quarter turn by a border the filter can reach into, so it never needs the next face.
        const auto texels{ static_cast<f32>( size ) };
        const auto angle{ 2.0f * glm::atan( texels / ( texels - 2.0f * kFaceBorder ) ) };
        return glm::perspectiveRH_ZO( angle, 1.0f, nearPlane, farPlane ) * glm::lookAtRH( lamp.mPosition, lamp.mPosition + kDirections[face], kUps[face] );
    }

    // Whether what a face can light may be in the picture.
    static auto IsFaceSeen( const ShadowLamp &lamp, const float4x4 &face, const float4x4 &view ) -> bool {
        const auto toWorld{ glm::inverse( face ) };
        eastl::array<float3, 5> corners{ { lamp.mPosition } };

        for ( u32 corner{}; corner < 4; ++corner ) {
            const auto point{ toWorld * float4{ ( corner & 1 ) != 0 ? 1.0f : -1.0f, ( corner & 2 ) != 0 ? 1.0f : -1.0f, 1.0f, 1.0f } };
            corners[corner + 1] = float3{ point } / point.w;
        }

        const auto isBehind{ [&]( const float4 &plane ) {
            return eastl::all_of( corners.begin(), corners.end(), [&]( const float3 &corner ) {
                return glm::dot( float3{ plane }, corner ) + plane.w < 0.0f;
            } );
        } };

        if ( lamp.mIsOneSided && isBehind( float4{ lamp.mDirection, -glm::dot( lamp.mDirection, lamp.mPosition ) } ) ) {
            return false;
        }

        // The rows of the view's matrix are its planes; the far one hides nothing worth asking.
        const auto rows{ glm::transpose( view ) };
        const eastl::array<float4, 5> planes{ rows[3] + rows[0], rows[3] - rows[0], rows[3] + rows[1], rows[3] - rows[1], rows[2] };
        return eastl::none_of( planes.begin(), planes.end(), isBehind );
    }

    // ------------------------------------------------------------------------------------
    // A frame
    // ------------------------------------------------------------------------------------

    auto LampShadows::SetQuality( const ShadowMapQuality quality ) -> void {
        switch ( quality ) {
            case ShadowMapQuality::eLow:
                mAtlasSize = { 2048, 2048 };
                mLargestSpot = 512;
                mLargestFace = 256;
                break;
            case ShadowMapQuality::eHigh:
                mAtlasSize = { 8192, 4096 };
                mLargestSpot = 2048;
                mLargestFace = 1024;
                break;
            case ShadowMapQuality::eUltra:
                mAtlasSize = { 8192, 8192 };
                mLargestSpot = 2048;
                mLargestFace = 1024;
                break;
            default:
                mAtlasSize = { 4096, 4096 };
                mLargestSpot = 1024;
                mLargestFace = 512;
                break;
        }

        Reset();
    }

    auto LampShadows::Reset() -> void {
        mLamps.clear();
        mAtlas.Reset( mAtlasSize );
    }

    auto LampShadows::SetScene( const GeometryWorld *geometry, const HairWorld *hair ) -> void {
        if ( geometry != mGeometry ) {
            Reset();
        }

        mGeometry = geometry;
        mHair = hair;
    }

    auto LampShadows::GetMaps() const -> const eastl::vector<LampShadowMaps> & {
        return mMaps;
    }

    auto LampShadows::GetDraws() const -> const eastl::vector<LampShadowDraw> & {
        return mDraws;
    }

    auto LampShadows::GetAtlasSize() const -> uint2 {
        return mAtlasSize;
    }

    auto LampShadows::Update( const eastl::span<const ShadowLamp> lamps, const scene::Camera &camera ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        ++mFrame;
        MatchLamps( lamps );
        FindChanges();
        ShareRoom();
        AssignTiles();
        CollectDraws( camera );
        CollectMaps();
    }

    auto LampShadows::MatchLamps( const eastl::span<const ShadowLamp> lamps ) -> void {
        for ( auto &lamp: mLamps ) {
            lamp.mIsListed = false;
        }

        mOrder.clear();

        for ( const auto &source: lamps ) {
            auto found{ eastl::find_if( mLamps.begin(), mLamps.end(), [&]( const Lamp &lamp ) { return lamp.mSource.mObject == source.mObject; } ) };

            if ( found == mLamps.end() ) {
                mLamps.push_back( Lamp{ .mSource = source } );
                found = mLamps.end() - 1;
            }

            auto &lamp{ *found };

            if ( !lamp.mSource.HasSamePose( source ) ) {
                lamp.mDrawnFaces = 0;
                lamp.mHasRestless = true;
            }

            if ( lamp.mTileSize != 0 && lamp.mFaceCount != GetFaceCount( source ) ) {
                ReleaseTiles( lamp );
            }

            lamp.mSource = source;
            lamp.mIsListed = true;
            lamp.mListedAt = mFrame;
            mOrder.push_back( static_cast<u32>( found - mLamps.begin() ) );
        }
    }

    auto LampShadows::FindChanges() -> void {
        if ( !mGeometry ) {
            return;
        }

        // A frame without this view would have taken its changes along.
        const auto &changes{ mGeometry->mCasterChanges };
        const bool hasMissed{ mChangeFrame + 1 != mGeometry->mCasterChangeFrame || changes.size() > kMostChanges * 2 };
        mChangeFrame = mGeometry->mCasterChangeFrame;

        for ( usize index{}; index < mLamps.size(); ++index ) {
            auto &lamp{ mLamps[index] };

            if ( lamp.mTileSize == 0 ) {
                continue;
            }

            const auto &source{ lamp.mSource };
            const auto isReached{ [&]( const float3 &lowest, const float3 &highest ) {
                return glm::distance( glm::clamp( source.mPosition, lowest, highest ), source.mPosition ) < source.mRange;
            } };

            if ( ( mFrame + index ) % kRestlessInterval == 0 || ( lamp.mHasRestless && lamp.mDrawnFaces == 0 ) ) {
                lamp.mHasRestless = mGeometry->HasRestlessCaster( source.mPosition, source.mRange );
            }

            bool hasChanged{ hasMissed || lamp.mHasRestless || mFrame - lamp.mDrawnAt > kOldestMap + index };

            for ( usize change{}; change < changes.size() && !hasChanged; change += 2 ) {
                const float3 center{ changes[change] };
                const float3 extent{ changes[change + 1] };
                hasChanged = isReached( center - extent, center + extent );
            }

            if ( mHair && !hasChanged ) {
                const auto &grooms{ mHair->GetGrooms() };
                hasChanged = eastl::any_of( grooms.begin(), grooms.end(), [&]( const HairWorld::Groom &groom ) {
                    return groom.mMoving && isReached( groom.mMinimum, groom.mMaximum );
                } );
            }

            if ( hasChanged ) {
                lamp.mStaleFaces = ~0u;
            }
        }
    }

    auto LampShadows::GetWantedSize( const Lamp &lamp ) const -> u32 {
        const bool isSpot{ lamp.mSource.mType == LightType::eSpot };
        const auto texels{ lamp.mSource.mScreenShare * ( isSpot ? kSpotTexelsPerPixel : kFaceTexelsPerPixel ) };

        if ( const auto held{ static_cast<f32>( lamp.mWantedSize ) }; texels > held * kKeepAbove && texels < held * kKeepBelow ) {
            return lamp.mWantedSize;
        }

        const auto largest{ isSpot ? mLargestSpot : mLargestFace };
        auto size{ kSmallestTile };

        while ( size < largest && static_cast<f32>( size ) < texels ) {
            size *= 2;
        }

        return size;
    }

    // How large everybody's maps may be, and who has to go without.
    auto LampShadows::ShareRoom() -> void {
        for ( const auto index: mOrder ) {
            auto &lamp{ mLamps[index] };
            lamp.mWantedSize = GetWantedSize( lamp );
        }

        const auto getSize{ [&]( const Lamp &lamp, const u32 halvings ) { return glm::max( lamp.mWantedSize >> halvings, kSmallestTile ); } };
        const auto getArea{ [&]( const Lamp &lamp, const u32 halvings ) {
            const u64 side{ getSize( lamp, halvings ) };
            return side * side * GetFaceCount( lamp.mSource );
        } };

        const u64 room{ u64{ mAtlasSize.x } * mAtlasSize.y };
        const auto before{ mHalvings };

        for ( mHalvings = 0; mHalvings < kMostHalvings; ++mHalvings ) {
            u64 area{};

            for ( const auto index: mOrder ) {
                area += getArea( mLamps[index], mHalvings );
            }

            if ( static_cast<f32>( area ) <= static_cast<f32>( room ) * ( mHalvings < before ? kRoomToGrow : 1.0f ) ) {
                break;
            }
        }

        u64 used{};

        for ( const auto index: mOrder ) {
            auto &lamp{ mLamps[index] };
            const auto area{ getArea( lamp, mHalvings ) };
            lamp.mHasRoom = used + area <= room;
            used += lamp.mHasRoom ? area : 0;
            lamp.mWantedSize = glm::max( lamp.mWantedSize, kSmallestTile );
        }
    }

    auto LampShadows::ReleaseTiles( Lamp &lamp ) -> void {
        if ( lamp.mTileSize == 0 ) {
            return;
        }

        for ( u32 face{}; face < lamp.mFaceCount; ++face ) {
            mAtlas.Return( lamp.mTiles[face] );
        }

        lamp.mTileSize = 0;
        lamp.mDrawnFaces = 0;
    }

    auto LampShadows::TakeTiles( Lamp &lamp ) -> bool {
        const auto size{ glm::max( lamp.mWantedSize >> mHalvings, kSmallestTile ) };
        lamp.mFaceCount = GetFaceCount( lamp.mSource );

        for ( u32 face{}; face < lamp.mFaceCount; ++face ) {
            lamp.mTiles[face] = mAtlas.Take( size );

            if ( lamp.mTiles[face].mSize == 0 ) {
                for ( u32 taken{}; taken < face; ++taken ) {
                    mAtlas.Return( lamp.mTiles[taken] );
                }

                return false;
            }
        }

        lamp.mTileSize = size;
        lamp.mDrawnFaces = 0;
        lamp.mStaleFaces = 0;
        return true;
    }

    auto LampShadows::AssignTiles() -> void {
        // A lamp that has to go fades out first.
        for ( auto &lamp: mLamps ) {
            if ( !lamp.mIsListed ) {
                continue;
            }

            const auto size{ glm::max( lamp.mWantedSize >> mHalvings, kSmallestTile ) };

            if ( lamp.mHasRoom && lamp.mTileSize != 0 && lamp.mTileSize != size ) {
                ReleaseTiles( lamp );
            }

            if ( !lamp.mHasRoom ) {
                lamp.mStrength = lamp.mTileSize != 0 ? glm::max( lamp.mStrength - kFadeStep, 0.0f ) : 0.0f;

                if ( lamp.mStrength == 0.0f ) {
                    ReleaseTiles( lamp );
                }
            }
            else {
                lamp.mStrength = glm::min( lamp.mStrength + kFadeStep, 1.0f );
            }
        }

        // The largest first: then they always fit into an empty texture.
        auto order{ mOrder };
        eastl::stable_sort( order.begin(), order.end(), [&]( const u32 a, const u32 b ) { return mLamps[a].mWantedSize > mLamps[b].mWantedSize; } );

        const auto takeAll{ [&] {
            return eastl::all_of( order.begin(), order.end(), [&]( const u32 index ) {
                auto &lamp{ mLamps[index] };
                return !lamp.mHasRoom || lamp.mTileSize != 0 || TakeTiles( lamp );
            } );
        } };

        // Lamps out of sight give up theirs, then everything is laid out anew.
        if ( !takeAll() ) {
            for ( auto &lamp: mLamps ) {
                if ( !lamp.mIsListed ) {
                    ReleaseTiles( lamp );
                }
            }

            if ( !takeAll() ) {
                for ( auto &lamp: mLamps ) {
                    lamp.mTileSize = 0;
                    lamp.mDrawnFaces = 0;
                }

                mAtlas.Reset( mAtlasSize );
                ( void )takeAll();
            }
        }
    }

    auto LampShadows::CollectDraws( const scene::Camera &camera ) -> void {
        mDraws.clear();
        const auto view{ camera.GetViewProjection() };

        for ( u32 rank{}; rank < mOrder.size(); ++rank ) {
            auto &lamp{ mLamps[mOrder[rank]] };

            if ( lamp.mTileSize == 0 ) {
                continue;
            }

            const bool mayFollow{ rank < kEveryFrameLamps || ( mFrame + rank ) % 2 == 0 };

            for ( u32 face{}; face < lamp.mFaceCount; ++face ) {
                const auto bit{ 1u << face };
                const bool isDrawn{ ( lamp.mDrawnFaces & bit ) != 0 };

                if ( !isDrawn ) {
                    lamp.mViewProjection[face] = GetFaceMatrix( lamp.mSource, face, lamp.mTileSize );
                }

                const bool isDue{ !isDrawn || ( ( lamp.mStaleFaces & bit ) != 0 && mayFollow ) };

                if ( !isDue || mDraws.size() >= kMostLampFaces || !IsFaceSeen( lamp.mSource, lamp.mViewProjection[face], view ) ) {
                    continue;
                }

                lamp.mDrawnFaces |= bit;
                lamp.mStaleFaces &= ~bit;
                lamp.mDrawnAt = mFrame;
                mDraws.push_back( LampShadowDraw{
                    .mTile = lamp.mTiles[face],
                    .mRecord = lamp.mSource.mRecord,
                    .mFace = face,
                    .mLeftOutObject = lamp.mSource.mLeftOutObject,
                    .mViewProjection = lamp.mViewProjection[face],
                    .mPositionRange = float4{ lamp.mSource.mPosition, lamp.mSource.mRange },
                } );
            }
        }
    }

    auto LampShadows::CollectMaps() -> void {
        mMaps.clear();

        for ( const auto index: mOrder ) {
            const auto &lamp{ mLamps[index] };

            if ( lamp.mTileSize == 0 ) {
                continue;
            }

            LampShadowMaps maps{
                .mRecord = lamp.mSource.mRecord,
                .mFaceCount = lamp.mFaceCount,
                .mKeptFaces = lamp.mDrawnFaces,
                .mStrength = lamp.mStrength,
                .mViewProjection = lamp.mViewProjection,
                .mPositionRange = float4{ lamp.mSource.mPosition, lamp.mSource.mRange },
            };
            maps.mTiles.fill( kMissingTile );

            for ( u32 face{}; face < lamp.mFaceCount; ++face ) {
                if ( ( lamp.mDrawnFaces & ( 1u << face ) ) != 0 ) {
                    const auto place{ lamp.mTiles[face].mPlace / kTileStep };
                    maps.mTiles[face] = place.x | ( place.y << kTilePlaceBits ) | ( static_cast<u32>( glm::log2( static_cast<f32>( lamp.mTileSize ) ) + 0.5f ) << ( 2 * kTilePlaceBits ) );
                }
            }

            mMaps.push_back( maps );
        }

        for ( const auto &draw: mDraws ) {
            const auto found{ eastl::find_if( mMaps.begin(), mMaps.end(), [&]( const LampShadowMaps &maps ) { return maps.mRecord == draw.mRecord; } ) };
            found->mKeptFaces &= ~( 1u << draw.mFace );
        }

        // Last, since the order above names lamps by their place.
        eastl::erase_if( mLamps, [&]( Lamp &lamp ) {
            if ( lamp.mIsListed || mFrame - lamp.mListedAt < kFramesToKeep ) {
                return false;
            }

            ReleaseTiles( lamp );
            return true;
        } );
    }
}// namespace mikoto::renderer
