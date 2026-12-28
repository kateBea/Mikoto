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

#include <cmath>
#include <cstring>

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <Application/FaceShadowMap.hh>
#include <Application/ParallelRows.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    // As GetAnimeBall in base/AnimeShading.slang: the ball's center lies behind the face's, and light from above counts less.
    static constexpr f32 kBallDepth{ 0.2f };

    // A blended value keeps off the two angles it lies between by this much, so that eight bits hold on to the picture.
    static constexpr f32 kValueMargin{ 0.75f / 255.0f };

    // Edges farther away than this share of the texture don't pull at a texel.
    static constexpr f32 kFarthestEdge{ 0.25f };

    static constexpr f32 kHalf{ 0.5f };

    // =================================================
    // Distances

    // Along a row: the envelope of one parabola for each column that knows a site.
    static auto FindAlongRow( const u32 row, const u32 size, const u32 *columnSites, eastl::vector<u32> &hull, eastl::vector<f32> &starts, u32 *nearest ) -> void {
        const auto height{ [&]( const u32 column ) {
            const f32 offset{ static_cast<f32>( columnSites[column] ) - static_cast<f32>( row ) };
            return offset * offset;
        } };

        usize count{};

        for ( u32 column{}; column < size; ++column ) {
            if ( columnSites[column] == size ) {
                continue;
            }

            const f32 x{ static_cast<f32>( column ) };
            const f32 top{ height( column ) + x * x };
            f32 start{ -1.0f };

            while ( count > 0 ) {
                const f32 other{ static_cast<f32>( hull[count - 1] ) };
                start = ( top - height( hull[count - 1] ) - other * other ) / ( 2.0f * ( x - other ) );

                if ( start > starts[count - 1] ) {
                    break;
                }

                --count;
                start = -1.0f;
            }

            hull[count] = column;
            starts[count] = start;
            ++count;
        }

        for ( u32 column{}, part{}; column < size; ++column ) {
            while ( part + 1 < count && starts[part + 1] < static_cast<f32>( column ) ) {
                ++part;
            }

            nearest[column] = count == 0 ? row * size + column : columnSites[hull[part]] * size + hull[part];
        }
    }

    auto FindNearestTexels( const eastl::span<const ubyte> isSite, const u32 size ) -> eastl::vector<u32> {
        // The nearest site in each column; the size stands for none.
        eastl::vector<u32> columns( isSite.size() );

        RunRows( size, [&]( const u32 begin, const u32 end ) {
            for ( u32 row{}; row < size; ++row ) {
                auto *line{ columns.data() + static_cast<usize>( row ) * size };

                for ( u32 column{ begin }; column < end; ++column ) {
                    const u32 before{ row == 0 ? size : line[static_cast<i64>( column ) - size] };
                    line[column] = isSite[static_cast<usize>( row ) * size + column] ? row : before;
                }
            }

            for ( u32 row{ size - 1 }; row-- > 0; ) {
                auto *line{ columns.data() + static_cast<usize>( row ) * size };

                for ( u32 column{ begin }; column < end; ++column ) {
                    const u32 after{ line[column + size] };
                    const bool isBelow{ after != size && after > row };

                    if ( isBelow && ( line[column] == size || after - row < row - line[column] ) ) {
                        line[column] = after;
                    }
                }
            }
        } );

        eastl::vector<u32> nearest( isSite.size() );

        RunRows( size, [&]( const u32 begin, const u32 end ) {
            eastl::vector<u32> hull( size );
            eastl::vector<f32> starts( size );

            for ( u32 row{ begin }; row < end; ++row ) {
                const auto first{ static_cast<usize>( row ) * size };
                FindAlongRow( row, size, columns.data() + first, hull, starts, nearest.data() + first );
            }
        } );

        return nearest;
    }

    // =================================================
    // Angles

    auto GetBallAngle( const float3 &place, const FaceLightSide side ) -> f32 {
        const f32 aside{ side == FaceLightSide::eRight ? place.x : -place.x };
        const f32 facing{ std::atan2( aside, place.z + kBallDepth ) };
        return glm::clamp( glm::half_pi<f32>() + facing, 0.0f, glm::pi<f32>() );
    }

    auto FaceShadowMap::GetAngle( const u32 index, const u32 angles ) -> f32 {
        return glm::pi<f32>() * static_cast<f32>( index ) / static_cast<f32>( angles );
    }

    auto FaceShadowMap::GetMapValue( const f32 angle ) -> f32 {
        return ( 1.0f - std::cos( angle ) ) * kHalf;
    }

    auto FaceShadowMap::CountLit( const f32 value, const u32 angles ) -> ubyte {
        u32 count{};

        while ( count < angles && GetMapValue( GetAngle( count, angles ) ) < value ) {
            ++count;
        }

        return static_cast<ubyte>( count );
    }

    // =================================================
    // Making one

    FaceShadowMap::FaceShadowMap( const FaceTexels &texels, const u32 angles ) : mAngles{ glm::clamp( angles, 1u, kMostAngles ) } {
        for ( usize side{}; side < kFaceLightSides; ++side ) {
            auto &counts{ mCounts[side] };
            counts.resize( texels.mPlaces.size() );

            RunRows( texels.mSize, [&]( const u32 begin, const u32 end ) {
                for ( usize texel{ static_cast<usize>( begin ) * texels.mSize }; texel < static_cast<usize>( end ) * texels.mSize; ++texel ) {
                    counts[texel] = texels.mIsCovered[texel] ? CountLit( GetMapValue( GetBallAngle( texels.mPlaces[texel], static_cast<FaceLightSide>( side ) ) ), mAngles ) : ubyte{};
                }
            } );
        }
    }

    auto FaceShadowMap::Read( const FaceTexels &texels, const u32 angles, const eastl::span<const f32> right, const eastl::span<const f32> left ) -> FaceShadowMap {
        FaceShadowMap map{};
        map.mAngles = glm::clamp( angles, 1u, kMostAngles );
        map.mHasOwnSides = !left.empty();
        const eastl::array<eastl::span<const f32>, kFaceLightSides> values{ right, left.empty() ? right : left };

        for ( usize side{}; side < kFaceLightSides; ++side ) {
            auto &counts{ map.mCounts[side] };
            counts.resize( right.size() );

            for ( usize texel{}; texel < counts.size(); ++texel ) {
                counts[texel] = texels.mIsCovered[texel] ? CountLit( values[side][texel], map.mAngles ) : ubyte{};
            }
        }

        return map;
    }

    auto FaceShadowMap::ReadPictures( const FaceTexels &texels, const eastl::span<const eastl::vector<f32>> pictures ) -> FaceShadowMap {
        FaceShadowMap map{};
        map.mAngles = glm::min( static_cast<u32>( pictures.size() ), kMostAngles );
        auto &counts{ map.mCounts[static_cast<usize>( FaceLightSide::eRight )] };
        counts.resize( texels.mPlaces.size() );

        for ( usize texel{}; texel < counts.size(); ++texel ) {
            u32 count{};

            while ( texels.mIsCovered[texel] && count < map.mAngles && pictures[count][texel] > kHalf ) {
                ++count;
            }

            counts[texel] = static_cast<ubyte>( count );
        }

        map.mCounts[static_cast<usize>( FaceLightSide::eLeft )] = counts;
        return map;
    }

    auto FaceShadowMap::Convert( const FaceTexels &from, const FaceTexels &to, const u32 angles ) const -> FaceShadowMap {
        const f32 scale{ static_cast<f32>( from.mSize ) / static_cast<f32>( to.mSize ) };

        const auto resize{ [&]( const eastl::vector<f32> &source ) {
            eastl::vector<f32> values( to.mPlaces.size() );
            const i32 last{ static_cast<i32>( from.mSize ) - 1 };

            RunRows( to.mSize, [&]( const u32 begin, const u32 end ) {
                for ( u32 row{ begin }; row < end; ++row ) {
                    for ( u32 column{}; column < to.mSize; ++column ) {
                        const float2 place{ ( float2{ column, row } + kHalf ) * scale - kHalf };
                        const glm::ivec2 low{ glm::floor( place ) };
                        const float2 share{ place - float2{ low } };
                        const auto read{ [&]( const i32 x, const i32 y ) {
                            return source[static_cast<usize>( glm::clamp( low.y + y, 0, last ) ) * from.mSize + glm::clamp( low.x + x, 0, last )];
                        } };
                        values[static_cast<usize>( row ) * to.mSize + column] = glm::mix( glm::mix( read( 0, 0 ), read( 1, 0 ), share.x ), glm::mix( read( 0, 1 ), read( 1, 1 ), share.x ), share.y );
                    }
                }
            } );

            return values;
        } };

        const auto right{ resize( Blend( from, FaceLightSide::eRight ) ) };
        const auto left{ mHasOwnSides ? resize( Blend( from, FaceLightSide::eLeft ) ) : eastl::vector<f32>{} };
        return Read( to, angles, right, left );
    }

    // =================================================
    // Painting

    auto FaceShadowMap::PaintTexel( const Stroke &stroke, const usize texel ) -> void {
        auto &count{ mCounts[static_cast<usize>( stroke.mSide )][texel] };

        if ( stroke.mIsLight ) {
            count = static_cast<ubyte>( stroke.mIsForAllAngles ? mAngles : glm::max( static_cast<u32>( count ), stroke.mAngle + 1 ) );
        }
        else {
            count = static_cast<ubyte>( stroke.mIsForAllAngles ? 0u : glm::min( static_cast<u32>( count ), stroke.mAngle ) );
        }
    }

    auto FaceShadowMap::CopyToNext( const FaceLightSide side, const u32 angle ) -> void {
        if ( angle + 1 >= mAngles ) {
            return;
        }

        for ( auto &count: mCounts[static_cast<usize>( side )] ) {
            count = static_cast<ubyte>( count == angle + 1 ? angle + 2 : count );
        }

        mIsLeftCurrent = false;
    }

    auto FaceShadowMap::ResetToBall( const FaceTexels &texels, const FaceLightSide side, const u32 angle ) -> void {
        const f32 light{ GetAngle( angle, mAngles ) };

        for ( u32 texel{}; texel < texels.mPlaces.size(); ++texel ) {
            if ( texels.mIsCovered[texel] ) {
                PaintTexel( { .mSide = side, .mAngle = angle, .mIsLight = GetBallAngle( texels.mPlaces[texel], side ) > light }, texel );
            }
        }

        mIsLeftCurrent = false;
    }

    auto FaceShadowMap::SetHasOwnSides( const FaceTexels &texels, const bool value ) -> void {
        if ( value && !mHasOwnSides ) {
            mCounts[static_cast<usize>( FaceLightSide::eLeft )] = GetCounts( texels, FaceLightSide::eLeft );
        }

        mHasOwnSides = value;
        mIsLeftCurrent = false;
    }

    auto FaceShadowMap::GetAngles() const -> u32 {
        return mAngles;
    }

    auto FaceShadowMap::HasOwnSides() const -> bool {
        return mHasOwnSides;
    }

    auto FaceShadowMap::GetCounts( const FaceTexels &texels, const FaceLightSide side ) const -> const eastl::vector<ubyte> & {
        const auto &right{ mCounts[static_cast<usize>( FaceLightSide::eRight )] };

        if ( side == FaceLightSide::eRight || mHasOwnSides ) {
            return mCounts[static_cast<usize>( side )];
        }

        if ( !mIsLeftCurrent ) {
            mMirroredCounts.resize( right.size() );

            for ( usize texel{}; texel < right.size(); ++texel ) {
                mMirroredCounts[texel] = right[texels.mMirrored[texel]];
            }

            mIsLeftCurrent = true;
        }

        return mMirroredCounts;
    }

    // =================================================
    // The finished map

    auto FaceShadowMap::Blend( const FaceTexels &texels, const FaceLightSide side ) const -> eastl::vector<f32> {
        const auto &counts{ GetCounts( texels, side ) };
        const u32 size{ texels.mSize };
        const f32 farthest{ static_cast<f32>( size ) * kFarthestEdge };
        eastl::vector<f32> values( counts.size() );
        eastl::vector<ubyte> isDarker( counts.size() );
        eastl::vector<ubyte> isLonger( counts.size() );

        const auto measure{ [&]( const eastl::vector<u32> &nearest, const eastl::vector<ubyte> &isSite, const u32 texel ) {
            const auto site{ nearest[texel] };

            if ( !isSite[site] ) {
                return farthest;
            }

            const float2 offset{ float2{ site % size, site / size } - float2{ texel % size, texel / size } };
            return glm::min( glm::length( offset ), farthest );
        } };

        for ( usize texel{}; texel < counts.size(); ++texel ) {
            values[texel] = counts[texel] == mAngles ? 1.0f : 0.0f;
        }

        // Each texel lies between two edges: of what is lit at the last angle that still lights it, and at the next.
        for ( u32 count{ 1 }; count < mAngles; ++count ) {
            if ( eastl::find( counts.begin(), counts.end(), static_cast<ubyte>( count ) ) == counts.end() ) {
                continue;
            }

            for ( usize texel{}; texel < counts.size(); ++texel ) {
                isDarker[texel] = texels.mIsCovered[texel] && counts[texel] < count;
                isLonger[texel] = texels.mIsCovered[texel] && counts[texel] > count;
            }

            const auto darker{ FindNearestTexels( isDarker, size ) };
            const auto longer{ FindNearestTexels( isLonger, size ) };
            const f32 first{ GetAngle( count - 1, mAngles ) };
            const f32 last{ GetAngle( count, mAngles ) };
            const f32 lowest{ GetMapValue( first ) };
            const f32 highest{ GetMapValue( last ) };
            const f32 margin{ glm::min( kValueMargin, ( highest - lowest ) * kHalf ) };

            RunRows( size, [&]( const u32 begin, const u32 end ) {
                for ( u32 texel{ begin * size }; texel < end * size; ++texel ) {
                    if ( counts[texel] != count || !texels.mIsCovered[texel] ) {
                        continue;
                    }

                    // Texels at an edge lie half a texel from it.
                    const f32 before{ measure( darker, isDarker, texel ) - kHalf };
                    const f32 after{ measure( longer, isLonger, texel ) - kHalf };
                    const f32 value{ GetMapValue( glm::mix( first, last, before / ( before + after ) ) ) };
                    values[texel] = glm::clamp( value, lowest + margin, highest - margin );
                }
            } );
        }

        // Past the borders of the islands, so that filtering finds nothing else there.
        for ( usize texel{}; texel < values.size(); ++texel ) {
            values[texel] = values[texels.mNearest[texel]];
        }

        return values;
    }

    // =================================================
    // Undo

    // How often a count repeats, in three bytes; painted maps have few changes along a row.
    static constexpr u32 kLongestRun{ ( 1u << 24 ) - 1 };

    template<typename T>
    static auto Append( eastl::vector<ubyte> &bytes, const T &value ) -> void {
        const auto place{ bytes.size() };
        bytes.resize( place + sizeof( T ) );
        std::memcpy( bytes.data() + place, &value, sizeof( T ) );
    }

    struct PackedHeader {
        u32 mTexels{};
        u32 mAngles{};
        u32 mHasOwnSides{};
    };

    auto FaceShadowMap::Pack() const -> eastl::vector<ubyte> {
        eastl::vector<ubyte> bytes{};
        Append( bytes, PackedHeader{
            .mTexels = static_cast<u32>( mCounts.front().size() ),
            .mAngles = mAngles,
            .mHasOwnSides = mHasOwnSides ? 1u : 0u,
        } );

        for ( usize side{}; side < ( mHasOwnSides ? kFaceLightSides : 1 ); ++side ) {
            const auto &counts{ mCounts[side] };

            for ( usize texel{}; texel < counts.size(); ) {
                u32 run{ 1 };

                while ( run < kLongestRun && texel + run < counts.size() && counts[texel + run] == counts[texel] ) {
                    ++run;
                }

                Append( bytes, run << 8 | counts[texel] );
                texel += run;
            }
        }

        return bytes;
    }

    auto FaceShadowMap::Unpack( const eastl::span<const ubyte> bytes ) -> FaceShadowMap {
        PackedHeader header{};
        std::memcpy( &header, bytes.data(), sizeof( header ) );

        FaceShadowMap map{};
        map.mAngles = header.mAngles;
        map.mHasOwnSides = header.mHasOwnSides != 0;
        usize place{ sizeof( header ) };

        for ( usize side{}; side < ( map.mHasOwnSides ? kFaceLightSides : 1 ); ++side ) {
            auto &counts{ map.mCounts[side] };
            counts.reserve( header.mTexels );

            while ( counts.size() < header.mTexels ) {
                u32 run{};
                std::memcpy( &run, bytes.data() + place, sizeof( run ) );
                place += sizeof( run );
                counts.insert( counts.end(), run >> 8, static_cast<ubyte>( run & 0xFFu ) );
            }
        }

        if ( !map.mHasOwnSides ) {
            map.mCounts[static_cast<usize>( FaceLightSide::eLeft )] = map.mCounts[static_cast<usize>( FaceLightSide::eRight )];
        }

        return map;
    }
}// namespace mikoto::editor
