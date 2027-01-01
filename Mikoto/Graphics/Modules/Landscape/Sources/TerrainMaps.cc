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
#include <limits>

#include <glm/glm.hpp>

#include <taskflow/taskflow.hpp>

#include <EASTL/algorithm.h>
#include <EASTL/utility.h>

#include <Core/Core.hh>
#include <Core/Exception.hh>

#include <Graphics/Modules/Landscape/TerrainEditing.hh>
#include <Graphics/Modules/Landscape/TerrainMaps.hh>

#include <Threading/TaskService.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;

    // =================================================
    // Work in rows
    // =================================================

    // Fewer rows than this aren't worth a task.
    static constexpr core::u32 kSmallestPart{ 16 };

    auto ForRows( const core::u32 rows, const eastl::function<void( core::u32 first, core::u32 end )> &work ) -> void {
        auto *tasks{ threading::TaskService::GetPtr() };
        const core::u32 parts{ tasks ? eastl::min( tasks->GetWorkersCount(), rows / kSmallestPart ) : 1u };

        if ( parts < 2 ) {
            work( 0, rows );
            return;
        }

        tf::Taskflow flow{};

        for ( core::u32 part{}; part < parts; ++part ) {
            flow.emplace( [&work, first = rows * part / parts, end = rows * ( part + 1 ) / parts] {
                work( first, end );
            } );
        }

        tasks->ExecuteTaskGraph( flow, true );
    }

    // =================================================
    // Mountains from noise
    // =================================================

    auto TerrainNoiseSettings::IsValid() const -> bool {
        return mFBM.mFrequency >= 0.01f && mFBM.mFrequency <= 64.0f &&
               mFBM.mAmplitude >= 0.0f && mFBM.mAmplitude <= 4.0f &&
               mFBM.mPersistence >= 0.0f && mFBM.mPersistence <= 1.0f &&
               mFBM.mLacunarity >= 1.0f && mFBM.mLacunarity <= 4.0f &&
               mFBM.mOctaves >= 1 && mFBM.mOctaves <= 12 &&
               mPerlinFrequency >= 0.01f && mPerlinFrequency <= 64.0f &&
               mPerlinAmplitude >= 0.0f && mPerlinAmplitude <= 4.0f &&
               mPerlinBlend >= 0.0f && mPerlinBlend <= 1.0f &&
               glm::abs( mOffset.x ) <= 256.0f && glm::abs( mOffset.y ) <= 256.0f;
    }

    TerrainNoiseGeneration::TerrainNoiseGeneration( const TerrainNoiseSettings& settings )
        : mSettings{ settings } {
    }

    auto TerrainNoiseGeneration::GetSettings() const -> TerrainNoiseSettings {
        return mSettings;
    }

    auto TerrainNoiseGeneration::GetHeightmap() const -> eastl::shared_ptr<const asset::Heightmap> {
        return mHeightmap;
    }

    auto TerrainNoiseGeneration::GetError() const -> const eastl::string& {
        return mError;
    }

    auto TerrainNoiseGeneration::Complete( asset::ImageHandle image ) -> void {
        mHeightmap = eastl::make_shared<asset::Heightmap>( image );
        mError.clear();
        BumpRevision();
    }

    auto TerrainNoiseGeneration::Fail( const eastl::string& error ) -> void {
        mError = error;
        BumpRevision();
    }

    auto WorldDescription::GetQuadsPerComponent() const -> core::u32 {
        return mQuadsPerSection * mSectionsPerComponent;
    }

    auto WorldDescription::GetResolutionX() const -> core::u32 {
        return mComponentsX * GetQuadsPerComponent() + 1;
    }

    auto WorldDescription::GetResolutionY() const -> core::u32 {
        return mComponentsY * GetQuadsPerComponent() + 1;
    }

    auto WorldDescription::GetTotalComponents() const -> core::u32 {
        return mComponentsX * mComponentsY;
    }

    auto WorldDescription::GetWorldSize() const -> TerrainSector {
        return { ( GetResolutionX() - 1 ) * mVertexSpacing, ( GetResolutionY() - 1 ) * mVertexSpacing };
    }

    auto IsTerrainDescriptionValid( const WorldDescription& description ) -> bool {
        constexpr core::u32 maxQuadsPerSection{ 255 };
        constexpr core::u32 maxComponentsPerAxis{ 256 };
        constexpr core::u64 maxTerrainVertices{ 4'194'304 };
        constexpr core::f32 maxElevation{ 100'000.0f };

        const auto sectionQuads{ description.mQuadsPerSection };
        const auto sections{ description.mSectionsPerComponent };
        const auto componentsX{ description.mComponentsX };
        const auto componentsY{ description.mComponentsY };

        if ( sectionQuads == 0 || sectionQuads > maxQuadsPerSection ||
             ( sections != 1 && sections != 2 ) ||
             componentsX == 0 || componentsY == 0 || componentsX > maxComponentsPerAxis || componentsY > maxComponentsPerAxis ) {
            return false;
        }

        const core::u64 quads{ as<core::u64>( sectionQuads ) * sections };
        const core::u64 columns{ quads * componentsX + 1 };
        const core::u64 rows{ quads * componentsY + 1 };
        const auto validColor{ []( core::float3 color ) {
            return color.x >= 0.0f && color.x <= 1.0f && color.y >= 0.0f && color.y <= 1.0f && color.z >= 0.0f && color.z <= 1.0f;
        } };

        return columns * rows <= maxTerrainVertices &&
               validColor( description.mLowColor ) && validColor( description.mMiddleColor ) && validColor( description.mHighColor ) &&
               description.mVertexSpacing >= 0.001f && description.mVertexSpacing <= 10'000.0f &&
               description.mHeightScale >= 0.0f && description.mHeightScale <= maxElevation &&
               std::abs( description.mBaseElevation ) <= maxElevation;
    }

    // =================================================
    // Erosion
    // =================================================

    static constexpr f32 kGravity{ 9.81f };

    // One step of soil sliding moves this share of what is above the resting angle; more than a
    // half of it would swing past the neighbour.
    static constexpr f32 kSlideShare{ 0.25f };

    // Water: the longest step in seconds for one metre between points, the share of its speed that
    // a pipe keeps over one second, and the flattest slope that still carries soil.
    static constexpr f32 kLongestStep{ 0.04f };
    static constexpr f32 kFlowKept{ 0.6f };
    static constexpr f32 kFlattestSlope{ 0.03f };

    // Water this deep counts as fully flowing; thinner films carry less.
    static constexpr f32 kFlowingDepth{ 0.02f };
    static constexpr f32 kFastestFlow{ 12.0f };

    // Softness of one moves this share of a height difference in a second, over one metre; a step
    // moves at most the stable share.
    static constexpr f32 kSoftening{ 2.0f };
    static constexpr f32 kStableShare{ 0.2f };

    // Soil the water leaves piles up at most this steep, in degrees.
    static constexpr SlideErosionSettings kSettledSoil{ .mAngle = 33.0f, .mDepth = 1000.0f, .mNoise = 0.0f };
    static constexpr u32 kSettlingSteps{ 12 };

    static constexpr u32 kSlideNoiseSeed{ 0x51ed270bu };
    static constexpr u32 kRainNoiseSeed{ 0x2545f491u };

    static auto Hash( u32 value ) -> u32 {
        value ^= value >> 16;
        value *= 0x7feb352du;
        value ^= value >> 15;
        value *= 0x846ca68bu;
        return value ^ ( value >> 16 );
    }

    auto GetTerrainNoise( const float2 position, const u32 seed ) -> f32 {
        const float2 cell{ glm::floor( position ) };
        const float2 blend{ glm::smoothstep( float2{ 0.0f }, float2{ 1.0f }, position - cell ) };
        const auto at{ [&]( const f32 x, const f32 y ) {
            const auto column{ static_cast<u32>( static_cast<i32>( cell.x + x ) ) };
            const auto row{ static_cast<u32>( static_cast<i32>( cell.y + y ) ) };
            return static_cast<f32>( Hash( column ^ Hash( row ^ seed ) ) >> 8 ) / 16777215.0f;
        } };

        return glm::mix( glm::mix( at( 0, 0 ), at( 1, 0 ), blend.x ), glm::mix( at( 0, 1 ), at( 1, 1 ), blend.x ), blend.y );
    }

    TerrainErosion::TerrainErosion( const eastl::span<f32> heights, const uint2 size, const float2 spacing )
        : mHeights{ heights }, mSize{ size }, mSpacing{ spacing }, mBefore( heights.begin(), heights.end() ) {
    }

    auto TerrainErosion::GetIndex( const uint2 point ) const -> usize {
        return static_cast<usize>( point.y ) * mSize.x + point.x;
    }

    // Jako and Toth, "Fast Hydraulic and Thermal Erosion on the GPU" ( CESCG 2011 ), section 2.4: a
    // point gives half of its steepest excess to every neighbour below the resting angle, in
    // proportion to each one's excess.
    auto TerrainErosion::Slide( const TerrainRegion &region, const eastl::span<const f32> mask, const SlideErosionSettings &settings, const f32 strength, const u32 steps ) -> void {
        struct Neighbor {
            glm::ivec2 mOffset{};
            f32 mRest{};// how much higher a point may stand over this neighbour
        };

        const auto size{ region.GetSize() };
        const f32 rest{ std::tan( glm::radians( glm::clamp( settings.mAngle, 0.0f, 89.0f ) ) ) };
        eastl::vector<Neighbor> neighbors{};

        for ( i32 y{ -1 }; y <= 1; ++y ) {
            for ( i32 x{ -1 }; x <= 1; ++x ) {
                if ( x != 0 || y != 0 ) {
                    neighbors.push_back( { { x, y }, rest * glm::length( float2{ x, y } * mSpacing ) } );
                }
            }
        }

        // What each point gives per metre of excess: first here, then taken up by its neighbours.
        eastl::vector<f32> given( static_cast<usize>( size.x ) * size.y );
        eastl::vector<f32> perExcess( given.size() );
        eastl::vector<f32> heights( given.size() );
        const auto at{ [&]( const glm::ivec2 local ) { return GetIndex( region.mFirst + uint2{ local } ); } };
        const auto isInside{ [&]( const glm::ivec2 local ) { return local.x >= 0 && local.y >= 0 && local.x < static_cast<i32>( size.x ) && local.y < static_cast<i32>( size.y ); } };

        for ( u32 step{}; step < steps; ++step ) {
            ForRows( size.y, [&]( const u32 first, const u32 end ) {
                for ( u32 y{ first }; y < end; ++y ) {
                    for ( u32 x{}; x < size.x; ++x ) {
                        const glm::ivec2 local{ x, y };
                        const auto cell{ static_cast<usize>( y ) * size.x + x };
                        const auto index{ at( local ) };
                        given[cell] = 0.0f;
                        perExcess[cell] = 0.0f;

                        if ( mask[cell] <= 0.0f ) {
                            continue;
                        }

                        f32 total{};
                        f32 steepest{};

                        for ( const auto &neighbor: neighbors ) {
                            if ( isInside( local + neighbor.mOffset ) ) {
                                const f32 excess{ glm::max( mHeights[index] - mHeights[at( local + neighbor.mOffset )] - neighbor.mRest, 0.0f ) };
                                total += excess;
                                steepest = glm::max( steepest, excess );
                            }
                        }

                        if ( total <= 0.0f ) {
                            continue;
                        }

                        const float2 place{ float2{ region.mFirst + uint2{ local } } * mSpacing / settings.mNoiseSize };
                        const f32 hold{ 1.0f - settings.mNoise * GetTerrainNoise( place, kSlideNoiseSeed ) };
                        const f32 left{ glm::max( mHeights[index] - mBefore[index] + settings.mDepth * mask[cell], 0.0f ) };
                        given[cell] = glm::min( steepest * kSlideShare * strength * mask[cell] * hold, left );
                        perExcess[cell] = given[cell] / total;
                    }
                }
            } );

            ForRows( size.y, [&]( const u32 first, const u32 end ) {
                for ( u32 y{ first }; y < end; ++y ) {
                    for ( u32 x{}; x < size.x; ++x ) {
                        const glm::ivec2 local{ x, y };
                        const auto cell{ static_cast<usize>( y ) * size.x + x };
                        const auto index{ at( local ) };
                        f32 height{ mHeights[index] - given[cell] };

                        for ( const auto &neighbor: neighbors ) {
                            const glm::ivec2 from{ local + neighbor.mOffset };

                            if ( isInside( from ) ) {
                                const f32 share{ perExcess[static_cast<usize>( from.y ) * size.x + from.x] };
                                height += share > 0.0f ? share * glm::max( mHeights[at( from )] - mHeights[index] - neighbor.mRest, 0.0f ) : 0.0f;
                            }
                        }

                        heights[cell] = height;
                    }
                }
            } );

            ForRows( size.y, [&]( const u32 first, const u32 end ) {
                for ( u32 y{ first }; y < end; ++y ) {
                    const auto *row{ heights.data() + static_cast<usize>( y ) * size.x };
                    eastl::copy( row, row + size.x, mHeights.data() + at( { 0, y } ) );
                }
            } );
        }
    }

    auto TerrainErosion::Rain( const TerrainRegion &region, const eastl::span<const f32> mask, const WaterErosionSettings &settings, const f32 seconds ) -> void {
        if ( mWater.empty() ) {
            mWater.resize( mHeights.size() );
            mSoil.resize( mHeights.size() );
            mFlux.resize( mHeights.size() );
        }

        // Wider grids take longer steps: a wave crosses a cell in the same number of them.
        const f32 longest{ kLongestStep * glm::sqrt( glm::min( mSpacing.x, mSpacing.y ) ) };
        const auto steps{ eastl::max( 1u, static_cast<u32>( std::ceil( seconds / longest ) ) ) };

        for ( u32 step{}; step < steps; ++step ) {
            RainStep( region, mask, settings, seconds / static_cast<f32>( steps ) );
        }

        Soften( region, mask, kSoftening * settings.mSoftness * seconds / ( mSpacing.x * mSpacing.y ), settings.mDepth );
    }

    // Soil creep: ground moves down its slope in proportion to it, as much into a point as out of
    // its neighbours.
    auto TerrainErosion::Soften( const TerrainRegion &region, const eastl::span<const f32> mask, const f32 share, const f32 depth ) -> void {
        const auto size{ region.GetSize() };
        const auto steps{ static_cast<u32>( std::ceil( share / kStableShare ) ) };
        eastl::vector<f32> heights( static_cast<usize>( size.x ) * size.y );

        for ( u32 step{}; step < steps; ++step ) {
            const auto visit{ [&]( const auto &work ) {
                ForRows( size.y, [&]( const u32 first, const u32 end ) {
                    for ( u32 y{ first }; y < end; ++y ) {
                        for ( u32 x{}; x < size.x; ++x ) {
                            work( x, y, static_cast<usize>( y ) * size.x + x, GetIndex( region.mFirst + uint2{ x, y } ) );
                        }
                    }
                } );
            } };

            visit( [&]( const u32 x, const u32 y, const usize cell, const usize index ) {
                f32 moved{};
                const auto add{ [&]( const usize otherCell, const usize other ) {
                    const auto giver{ mHeights[other] > mHeights[index] ? other : index };

                    if ( mHeights[giver] > mBefore[giver] - depth ) {
                        moved += glm::min( mask[cell], mask[otherCell] ) * ( mHeights[other] - mHeights[index] );
                    }
                } };

                if ( x > 0 ) {
                    add( cell - 1, index - 1 );
                }

                if ( x + 1 < size.x ) {
                    add( cell + 1, index + 1 );
                }

                if ( y > 0 ) {
                    add( cell - size.x, index - mSize.x );
                }

                if ( y + 1 < size.y ) {
                    add( cell + size.x, index + mSize.x );
                }

                heights[cell] = mHeights[index] + moved * share / static_cast<f32>( steps );
            } );

            visit( [&]( u32, u32, const usize cell, const usize index ) {
                mHeights[index] = heights[cell];
            } );
        }
    }

    auto TerrainErosion::GetTilt( const uint2 point, const TerrainRegion &region ) const -> f32 {
        const uint2 low{ glm::max( point, region.mFirst + 1u ) - 1u };
        const uint2 high{ glm::min( point + 1u, region.mEnd - 1u ) };
        const float2 slope{
            ( mHeights[GetIndex( { high.x, point.y } )] - mHeights[GetIndex( { low.x, point.y } )] ) / ( static_cast<f32>( high.x - low.x ) * mSpacing.x ),
            ( mHeights[GetIndex( { point.x, high.y } )] - mHeights[GetIndex( { point.x, low.y } )] ) / ( static_cast<f32>( high.y - low.y ) * mSpacing.y ),
        };
        const f32 steepness{ glm::dot( slope, slope ) };

        // The sine of the slope's angle.
        return glm::sqrt( steepness / ( 1.0f + steepness ) );
    }

    // Mei, Decaudin and Hu, "Fast Hydraulic Erosion Simulation and Visualization on GPU" ( Pacific
    // Graphics 2007 ), as Jako and Toth use it: water runs through virtual pipes between
    // neighbours. Unlike theirs the soil moves with the pipes too, in shares of the water that
    // leaves a point, so none is lost.
    auto TerrainErosion::RainStep( const TerrainRegion &region, const eastl::span<const f32> mask, const WaterErosionSettings &settings, const f32 seconds ) -> void {
        const auto size{ region.GetSize() };
        const f32 area{ mSpacing.x * mSpacing.y };
        const f32 kept{ std::pow( kFlowKept, seconds ) };
        const usize steps[eDirectionCount]{ static_cast<usize>( -1 ), 1, static_cast<usize>( -1 ) * mSize.x, mSize.x };
        const auto isOpen{ [&]( const u32 x, const u32 y, const u32 direction ) {
            return direction == eLeft ? x > 0 : direction == eRight ? x + 1 < size.x : direction == eBack ? y > 0 : y + 1 < size.y;
        } };

        // Rain, then what the pipes let through: a pipe speeds up with the drop between two surfaces
        // and never takes more than there is.
        ForRows( size.y, [&]( const u32 first, const u32 end ) {
            for ( u32 y{ first }; y < end; ++y ) {
                for ( u32 x{}; x < size.x; ++x ) {
                    const f32 wet{ mask[static_cast<usize>( y ) * size.x + x] };

                    if ( wet > 0.0f ) {
                        const uint2 point{ region.mFirst + uint2{ x, y } };
                        const f32 cloud{ GetTerrainNoise( float2{ point } * mSpacing / settings.mNoiseSize, kRainNoiseSeed ) };
                        mWater[GetIndex( point )] += settings.mRain * wet * glm::mix( 1.0f, 2.0f * cloud, settings.mNoise ) * seconds;
                    }
                }
            }
        } );

        ForRows( size.y, [&]( const u32 first, const u32 end ) {
            for ( u32 y{ first }; y < end; ++y ) {
                for ( u32 x{}; x < size.x; ++x ) {
                    const auto index{ GetIndex( region.mFirst + uint2{ x, y } ) };
                    const f32 surface{ mHeights[index] + mWater[index] };
                    auto &flux{ mFlux[index] };
                    f32 leaving{};

                    for ( u32 direction{}; direction < eDirectionCount; ++direction ) {
                        if ( !isOpen( x, y, direction ) ) {
                            flux[direction] = 0.0f;
                            continue;
                        }

                        const auto other{ index + steps[direction] };
                        const f32 length{ direction < eBack ? mSpacing.x : mSpacing.y };
                        const f32 drop{ surface - mHeights[other] - mWater[other] };
                        flux[direction] = glm::max( flux[direction] * kept + seconds * area * kGravity * drop / length, 0.0f );
                        leaving += flux[direction];
                    }

                    if ( const f32 most{ mWater[index] * area / seconds }; leaving > most ) {
                        for ( auto &value: flux ) {
                            value *= most / leaving;
                        }
                    }
                }
            }
        } );

        // The water moves, its soil with it.
        mOutcomes.resize( static_cast<usize>( size.x ) * size.y );

        ForRows( size.y, [&]( const u32 first, const u32 end ) {
            for ( u32 y{ first }; y < end; ++y ) {
                for ( u32 x{}; x < size.x; ++x ) {
                    const auto index{ GetIndex( region.mFirst + uint2{ x, y } ) };
                    f32 water{ mWater[index] };
                    f32 soil{ mSoil[index] };

                    for ( u32 direction{}; direction < eDirectionCount; ++direction ) {
                        const f32 out{ mFlux[index][direction] * seconds / area };

                        if ( out > 0.0f ) {
                            water -= out;
                            soil -= mSoil[index] * out / mWater[index];
                        }

                        if ( !isOpen( x, y, direction ) ) {
                            continue;
                        }

                        // The neighbour's pipe back to this point is the opposite one.
                        const auto other{ index + steps[direction] };
                        const f32 in{ mFlux[other][direction ^ 1u] * seconds / area };

                        if ( in > 0.0f ) {
                            water += in;
                            soil += mSoil[other] * in / mWater[other];
                        }
                    }

                    mOutcomes[static_cast<usize>( y ) * size.x + x] = { .mWater = glm::max( water, 0.0f ), .mSoil = glm::max( soil, 0.0f ) };
                }
            }
        } );

        // Fast water takes soil up to what it can carry, slow water leaves the rest behind.
        const f32 dried{ std::pow( 1.0f - glm::clamp( settings.mEvaporation, 0.0f, 0.999f ), seconds ) };

        ForRows( size.y, [&]( const u32 first, const u32 end ) {
            for ( u32 y{ first }; y < end; ++y ) {
                for ( u32 x{}; x < size.x; ++x ) {
                    const uint2 point{ region.mFirst + uint2{ x, y } };
                    const auto index{ GetIndex( point ) };
                    const auto cell{ static_cast<usize>( y ) * size.x + x };
                    auto &outcome{ mOutcomes[cell] };
                    const f32 depth{ 0.5f * ( mWater[index] + outcome.mWater ) };
                    const auto &flux{ mFlux[index] };
                    const auto through{ [&]( const u32 direction ) {
                        return isOpen( x, y, direction ) ? mFlux[index + steps[direction]][direction ^ 1u] : 0.0f;
                    } };
                    const float2 flow{
                        0.5f * ( through( eLeft ) - flux[eLeft] + flux[eRight] - through( eRight ) ) / mSpacing.y,
                        0.5f * ( through( eBack ) - flux[eBack] + flux[eFront] - through( eFront ) ) / mSpacing.x,
                    };
                    const f32 speed{ glm::min( glm::length( flow ) / glm::max( depth, 1e-4f ), kFastestFlow ) };
                    const f32 carries{ settings.mCapacity * glm::max( GetTilt( point, region ), kFlattestSlope ) * speed * glm::min( depth / kFlowingDepth, 1.0f ) * depth };

                    if ( carries > outcome.mSoil ) {
                        const f32 left{ glm::max( mHeights[index] - mBefore[index] + settings.mDepth * mask[cell], 0.0f ) };
                        outcome.mGround = -glm::min( ( carries - outcome.mSoil ) * glm::min( settings.mDissolving * seconds, 1.0f ) * mask[cell], left );
                    }
                    else {
                        // Soil settles up to the water's surface, never above it.
                        outcome.mGround = glm::min( ( outcome.mSoil - carries ) * glm::min( settings.mDepositing * seconds, 1.0f ), depth );
                    }

                    outcome.mSoil -= outcome.mGround;
                }
            }
        } );

        ForRows( size.y, [&]( const u32 first, const u32 end ) {
            for ( u32 y{ first }; y < end; ++y ) {
                for ( u32 x{}; x < size.x; ++x ) {
                    const auto index{ GetIndex( region.mFirst + uint2{ x, y } ) };
                    const auto &outcome{ mOutcomes[static_cast<usize>( y ) * size.x + x] };
                    mHeights[index] += outcome.mGround;
                    mSoil[index] = outcome.mSoil;
                    mWater[index] = outcome.mWater * dried;
                }
            }
        } );
    }

    auto TerrainErosion::Settle( const TerrainRegion &region ) -> void {
        if ( mSoil.empty() ) {
            return;
        }

        for ( u32 y{ region.mFirst.y }; y < region.mEnd.y; ++y ) {
            for ( u32 x{ region.mFirst.x }; x < region.mEnd.x; ++x ) {
                const auto index{ GetIndex( { x, y } ) };
                mHeights[index] += mSoil[index];
                mSoil[index] = 0.0f;
                mWater[index] = 0.0f;
                mFlux[index] = {};
            }
        }

        const auto size{ region.GetSize() };
        const eastl::vector<f32> everywhere( static_cast<usize>( size.x ) * size.y, 1.0f );
        Slide( region, everywhere, kSettledSoil, 1.0f, kSettlingSteps );
    }

    // =================================================
    // Layers of the ground
    // =================================================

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

}// namespace mikoto::graphics
