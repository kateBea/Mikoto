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

#include <limits>

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>

#include <Renderer/Terrain/TerrainLayers.hh>
#include <Renderer/Terrain/TerrainParallel.hh>
#include <Renderer/Terrain/TerrainStroke.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;

    // Erosion layers run in steps this long.
    static constexpr f32 kErosionStep{ 0.1f };
    static constexpr f32 kSlideStepsPerSecond{ 60.0f };
    static constexpr f32 kFullWeight{ 255.0f };

    // The finished ground while its layers are applied: metres above the base elevation.
    struct Ground {
        const WorldDescription &mWorld;
        uint2 mSize{};
        eastl::vector<f32> mHeights{};

        // What is painted so far. Where the weights add up to less than the full weight, the
        // automatic layers show through.
        eastl::vector<TerrainWeights> mPaint{};

        MKT_NODISCARD auto GetIndex( const u32 x, const u32 y ) const -> usize {
            return static_cast<usize>( y ) * mSize.x + x;
        }
    };

    static auto IsEmpty( const TerrainWeights &weights ) -> bool {
        return eastl::all_of( weights.begin(), weights.end(), []( const ubyte weight ) { return weight == 0; } );
    }

    static auto Blend( const TerrainWeights &from, const TerrainWeights &to, const f32 share ) -> TerrainWeights {
        TerrainWeights result{};

        for ( u32 index{}; index < kTerrainSurfaceLayerCount; ++index ) {
            result[index] = static_cast<ubyte>( glm::mix( static_cast<f32>( from[index] ), static_cast<f32>( to[index] ), share ) + 0.5f );
        }

        return result;
    }

    // Fills what the paint leaves open with the automatic layers, which know the finished ground.
    static auto ApplyAutomaticLayers( TerrainWeights &paint, const TerrainWeights &automatic ) -> void {
        f32 painted{};

        for ( const auto weight: paint ) {
            painted += static_cast<f32>( weight );
        }

        // Rounding can take the paint a little above the full weight.
        const f32 share{ kFullWeight / glm::max( painted, kFullWeight ) };
        const f32 open{ glm::max( 1.0f - painted / kFullWeight, 0.0f ) };
        u32 total{};
        u32 largest{};

        for ( u32 index{}; index < kTerrainSurfaceLayerCount; ++index ) {
            paint[index] = static_cast<ubyte>( static_cast<f32>( paint[index] ) * share + static_cast<f32>( automatic[index] ) * open );
            total += paint[index];
            largest = paint[index] > paint[largest] ? index : largest;
        }

        paint[largest] = static_cast<ubyte>( paint[largest] + static_cast<u32>( kFullWeight ) - total );
    }

    static auto ApplySculpting( Ground &ground, const TerrainEditLayer &layer ) -> void {
        const f32 scale{ eastl::max( ground.mWorld.mHeightScale, kSmallestHeightScale ) * layer.mOpacity };
        const auto &paint{ layer.mPaint };
        const bool paints{ paint && paint->mWidth == ground.mSize.x && paint->mHeight == ground.mSize.y };

        ForRows( ground.mSize.y, [&]( const u32 first, const u32 end ) {
            for ( u32 y{ first }; y < end; ++y ) {
                for ( u32 x{}; x < ground.mSize.x; ++x ) {
                    const auto index{ ground.GetIndex( x, y ) };

                    if ( layer.mHeights ) {
                        ground.mHeights[index] += layer.mHeights->Sample( float2{ x, y } / float2{ ground.mSize - 1u } ) * scale;
                    }

                    if ( paints && !IsEmpty( paint->mWeights[index] ) ) {
                        ground.mPaint[index] = Blend( ground.mPaint[index], paint->mWeights[index], layer.mOpacity );
                    }
                }
            }
        } );
    }

    static auto ApplyPath( Ground &ground, const TerrainEditLayer &layer, const TerrainPath &path ) -> void {
        // The nearest place on the path for every point it reaches: how far it is, the ground's
        // height there and half the width.
        struct Nearest {
            f32 mDistance{ std::numeric_limits<f32>::max() };
            f32 mHeight{};
            f32 mHalfWidth{};
        };

        const auto &world{ ground.mWorld };
        const f32 falloff{ glm::max( layer.mFalloff, 0.001f ) };
        eastl::vector<Nearest> nearest( ground.mHeights.size() );

        for ( usize segment{}; segment + 1 < path.size(); ++segment ) {
            const auto &from{ path[segment] };
            const auto &to{ path[segment + 1] };
            const float2 start{ from.mPosition.x, from.mPosition.z };
            const float2 along{ float2{ to.mPosition.x, to.mPosition.z } - start };
            const f32 reach{ 0.5f * layer.mWidth * glm::max( from.mWidth, to.mWidth ) + falloff };
            const auto toGrid{ [&]( const float2 position ) { return ( position - world.mOrigin ) / world.mVertexSpacing; } };
            const float2 low{ glm::clamp( glm::ceil( toGrid( glm::min( start, start + along ) - reach ) ), float2{ 0.0f }, float2{ ground.mSize } ) };
            const float2 high{ glm::clamp( glm::floor( toGrid( glm::max( start, start + along ) + reach ) ) + 1.0f, float2{ 0.0f }, float2{ ground.mSize } ) };

            for ( auto y{ static_cast<u32>( low.y ) }; y < static_cast<u32>( high.y ); ++y ) {
                for ( auto x{ static_cast<u32>( low.x ) }; x < static_cast<u32>( high.x ); ++x ) {
                    const float2 position{ world.mOrigin + float2{ x, y } * world.mVertexSpacing };
                    const f32 share{ glm::clamp( glm::dot( position - start, along ) / glm::max( glm::dot( along, along ), 1e-6f ), 0.0f, 1.0f ) };
                    const f32 distance{ glm::distance( position, start + along * share ) };

                    if ( auto &place{ nearest[ground.GetIndex( x, y )] }; distance < place.mDistance ) {
                        place = {
                            .mDistance = distance,
                            .mHeight = glm::mix( from.mPosition.y, to.mPosition.y, share ) - world.mBaseElevation,
                            .mHalfWidth = 0.5f * layer.mWidth * glm::mix( from.mWidth, to.mWidth, share ),
                        };
                    }
                }
            }
        }

        TerrainWeights painted{};
        painted[eastl::min( layer.mPaintLayer, kTerrainSurfaceLayerCount - 1 )] = static_cast<ubyte>( kFullWeight );

        for ( usize index{}; index < nearest.size(); ++index ) {
            const auto &place{ nearest[index] };

            if ( place.mDistance >= place.mHalfWidth + falloff ) {
                continue;
            }

            // A bed is deepest in the middle and meets its banks at the width.
            const f32 across{ place.mDistance / glm::max( place.mHalfWidth, 0.001f ) };
            const f32 bed{ layer.mDepth * glm::max( 1.0f - across * across, 0.0f ) };
            const f32 influence{ ( 1.0f - glm::smoothstep( place.mHalfWidth, place.mHalfWidth + falloff, place.mDistance ) ) * layer.mOpacity };
            ground.mHeights[index] = glm::mix( ground.mHeights[index], place.mHeight - bed, influence );

            if ( layer.mPaints ) {
                ground.mPaint[index] = Blend( ground.mPaint[index], painted, influence );
            }
        }
    }

    static auto ApplyErosion( Ground &ground, const TerrainEditLayer &layer ) -> void {
        const auto before{ ground.mHeights };
        const eastl::vector<f32> everywhere( ground.mHeights.size(), 1.0f );
        const TerrainRegion region{ .mFirst = {}, .mEnd = ground.mSize };
        TerrainErosion erosion{ ground.mHeights, ground.mSize, float2{ ground.mWorld.mVertexSpacing } };

        if ( layer.mIsRain ) {
            for ( f32 time{}; time < layer.mSeconds; time += kErosionStep ) {
                erosion.Rain( region, everywhere, layer.mRain, kErosionStep );
            }

            erosion.Settle( region );
        }
        else {
            erosion.Slide( region, everywhere, layer.mSlide, 1.0f, static_cast<u32>( layer.mSeconds * kSlideStepsPerSecond ) );
        }

        for ( usize index{}; index < before.size(); ++index ) {
            ground.mHeights[index] = glm::mix( before[index], ground.mHeights[index], layer.mOpacity );
        }
    }

    auto ComposeTerrainLayers( const WorldDescription &world, const TerrainSurfaceSettings &surface, const TerrainMaps &base,
        const eastl::span<const TerrainEditLayer> layers, const eastl::function<TerrainPath( u64 spline )> &getPath ) -> TerrainMaps {
        // A stroke fits the base to the terrain's grid.
        TerrainStroke start{ world, surface, base };
        const bool isPainted{ base.mPaint || eastl::any_of( layers.begin(), layers.end(), []( const TerrainEditLayer &layer ) {
            return layer.mIsVisible && ( layer.mPaint || ( layer.mKind == TerrainEditLayerKind::ePath && layer.mPaints ) );
        } ) };
        const f32 scale{ eastl::max( world.mHeightScale, kSmallestHeightScale ) };
        Ground ground{ .mWorld = world, .mSize = { world.GetResolutionX(), world.GetResolutionY() } };
        ground.mHeights = start.GetMaps().mHeights->GetHeights();

        for ( auto &height: ground.mHeights ) {
            height *= scale;
        }

        if ( isPainted ) {
            ground.mPaint = base.mPaint ? start.GetPaint().mWeights : eastl::vector<TerrainWeights>( ground.mHeights.size() );
        }

        for ( const auto &layer: layers ) {
            if ( !layer.mIsVisible || layer.mOpacity <= 0.0f ) {
                continue;
            }

            switch ( layer.mKind ) {
                case TerrainEditLayerKind::ePath:
                    ApplyPath( ground, layer, getPath( layer.mSpline ) );
                    break;
                case TerrainEditLayerKind::eErosion:
                    ApplyErosion( ground, layer );
                    break;
                default:
                    ApplySculpting( ground, layer );
                    break;
            }
        }

        for ( auto &height: ground.mHeights ) {
            height /= scale;
        }

        TerrainMaps maps{ .mHeights = eastl::make_shared<asset::Heightmap>( ground.mSize.x, ground.mSize.y, ground.mHeights, world.mPrecision ), .mHoles = base.mHoles };

        if ( isPainted ) {
            TerrainStroke finished{ world, surface, { .mHeights = maps.mHeights } };
            const auto &automatic{ finished.GetPaint().mWeights };

            ForRows( ground.mSize.y, [&]( const u32 first, const u32 end ) {
                for ( auto index{ ground.GetIndex( 0, first ) }; index < ground.GetIndex( 0, end ); ++index ) {
                    ApplyAutomaticLayers( ground.mPaint[index], automatic[index] );
                }
            } );

            maps.mPaint = eastl::make_shared<TerrainPaintMap>( TerrainPaintMap{ .mWidth = ground.mSize.x, .mHeight = ground.mSize.y, .mWeights = eastl::move( ground.mPaint ) } );
        }

        return maps;
    }

    auto AddToTerrainLayer( const WorldDescription &world, TerrainEditLayer &layer, const TerrainMaps &before, const TerrainMaps &after ) -> void {
        const uint2 size{ world.GetResolutionX(), world.GetResolutionY() };
        const auto count{ static_cast<usize>( size.x ) * size.y };
        const auto fits{ [&]( const auto &map ) { return map && map->GetWidth() == size.x && map->GetHeight() == size.y; } };

        if ( before.mHeights != after.mHeights && fits( before.mHeights ) && fits( after.mHeights ) ) {
            auto heights{ fits( layer.mHeights ) ? layer.mHeights->GetHeights() : eastl::vector<f32>( count, 0.0f ) };
            const auto old{ before.mHeights->GetHeights() };
            const auto now{ after.mHeights->GetHeights() };

            // A faded layer has to add more to show the same.
            for ( usize index{}; index < count; ++index ) {
                heights[index] += ( now[index] - old[index] ) / glm::max( layer.mOpacity, 0.01f );
            }

            layer.mHeights = eastl::make_shared<asset::Heightmap>( size.x, size.y, heights, world.mPrecision );
        }

        if ( before.mPaint != after.mPaint && after.mPaint && after.mPaint->mWeights.size() == count ) {
            auto paint{ layer.mPaint && layer.mPaint->mWeights.size() == count ? *layer.mPaint : TerrainPaintMap{ .mWidth = size.x, .mHeight = size.y } };
            paint.mWeights.resize( count );

            for ( usize index{}; index < count; ++index ) {
                if ( !before.mPaint || before.mPaint->mWeights.size() != count || before.mPaint->mWeights[index] != after.mPaint->mWeights[index] ) {
                    paint.mWeights[index] = after.mPaint->mWeights[index];
                }
            }

            layer.mPaint = eastl::make_shared<TerrainPaintMap>( eastl::move( paint ) );
        }
    }
}// namespace mikoto::renderer
