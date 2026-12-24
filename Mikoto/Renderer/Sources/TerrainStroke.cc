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

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>

#include <Assets/ImageProcessing.hh>

#include <Renderer/Terrain/TerrainParallel.hh>
#include <Renderer/Terrain/TerrainStroke.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;

    // At full strength, per second: metres raised per metre of radius, and how fast the ground goes
    // to what a tool wants.
    static constexpr f32 kSculptRate{ 0.2f };
    static constexpr f32 kBlendRate{ 8.0f };
    static constexpr f32 kSlideStepsPerSecond{ 60.0f };

    // Water runs past the brush, so gullies reach a valley and leave their soil there.
    static constexpr f32 kErosionMargin{ 1.35f };

    static constexpr u32 kNoiseOctaves{ 4 };
    static constexpr u32 kNoiseSeed{ 0x9e3779b9u };
    static constexpr f32 kFullWeight{ 255.0f };

    // Ground picked up keeps at most this many samples a side.
    static constexpr u32 kLargestClip{ 512 };

    auto TerrainMask::Sample( const float2 uv ) const -> f32 {
        if ( glm::any( glm::lessThan( uv, float2{ 0.0f } ) ) || glm::any( glm::greaterThan( uv, float2{ 1.0f } ) ) || mValues.empty() ) {
            return 0.0f;
        }

        const float2 point{ uv * float2{ mSize - 1u } };
        const uint2 low{ point };
        const uint2 high{ glm::min( low + 1u, mSize - 1u ) };
        const float2 blend{ point - float2{ low } };
        const auto at{ [&]( const u32 x, const u32 y ) { return mValues[static_cast<usize>( y ) * mSize.x + x]; } };

        return glm::mix( glm::mix( at( low.x, low.y ), at( high.x, low.y ), blend.x ), glm::mix( at( low.x, high.y ), at( high.x, high.y ), blend.x ), blend.y );
    }

    auto LoadTerrainMask( const filesystem::Path &image ) -> TerrainMaskHandle {
        // A heightmap reads the same images: their first channel, from 0 to 1.
        const asset::Heightmap map{ asset::ProcessImage2D( image, true ) };
        auto mask{ eastl::make_shared<TerrainMask>() };
        mask->mSize = { map.GetWidth(), map.GetHeight() };
        mask->mValues = map.GetHeights();
        return mask;
    }

    // @p distance from 0 where the falloff starts to 1 at the rim.
    static auto GetFalloff( const TerrainFalloff shape, const f32 distance ) -> f32 {
        const f32 x{ glm::clamp( distance, 0.0f, 1.0f ) };

        switch ( shape ) {
            case TerrainFalloff::eLinear: return 1.0f - x;
            case TerrainFalloff::eSpherical: return glm::sqrt( 1.0f - x * x );
            case TerrainFalloff::eTip: return 1.0f - glm::sqrt( 1.0f - ( 1.0f - x ) * ( 1.0f - x ) );
            default: return 1.0f - glm::smoothstep( 0.0f, 1.0f, x );
        }
    }

    TerrainStroke::TerrainStroke( const WorldDescription &world, const TerrainSurfaceSettings &surface, TerrainMaps maps )
        : mWorld{ world }, mSurface{ surface }, mMaps{ eastl::move( maps ) }, mSize{ world.GetResolutionX(), world.GetResolutionY() } {
        const f32 scale{ eastl::max( world.mHeightScale, kSmallestHeightScale ) };

        if ( !mMaps.mHeights || mMaps.mHeights->GetWidth() != mSize.x || mMaps.mHeights->GetHeight() != mSize.y || mMaps.mHeights->GetPrecision() != world.mPrecision ) {
            eastl::vector<f32> heights( static_cast<usize>( mSize.x ) * mSize.y );

            for ( u32 y{}; mMaps.mHeights && y < mSize.y; ++y ) {
                for ( u32 x{}; x < mSize.x; ++x ) {
                    heights[GetIndex( { x, y } )] = mMaps.mHeights->Sample( float2{ x, y } / float2{ mSize - 1u } );
                }
            }

            mMaps.mHeights = eastl::make_shared<asset::Heightmap>( mSize.x, mSize.y, heights, world.mPrecision );
        }

        mHeights = mMaps.mHeights->GetHeights();

        for ( auto &height: mHeights ) {
            height *= scale;
        }
    }

    auto TerrainStroke::GetIndex( const uint2 point ) const -> usize {
        return static_cast<usize>( point.y ) * mSize.x + point.x;
    }

    auto TerrainStroke::GetPosition( const uint2 point ) const -> float2 {
        return mWorld.mOrigin + float2{ point } * mWorld.mVertexSpacing;
    }

    auto TerrainStroke::GetRegion( const float2 position, const f32 radius ) const -> TerrainRegion {
        const float2 center{ ( position - mWorld.mOrigin ) / mWorld.mVertexSpacing };
        const float2 reach{ radius / mWorld.mVertexSpacing };
        const float2 last{ mSize };

        return {
            .mFirst = uint2{ glm::clamp( glm::ceil( center - reach ), float2{ 0.0f }, last ) },
            .mEnd = uint2{ glm::clamp( glm::floor( center + reach ) + 1.0f, float2{ 0.0f }, last ) },
        };
    }

    auto TerrainStroke::GetHeight( const float2 position ) const -> f32 {
        const float2 point{ glm::clamp( ( position - mWorld.mOrigin ) / mWorld.mVertexSpacing, float2{ 0.0f }, float2{ mSize - 1u } ) };
        const uint2 low{ point };
        const uint2 high{ glm::min( low + 1u, mSize - 1u ) };
        const float2 blend{ point - float2{ low } };

        return mWorld.mBaseElevation + glm::mix( glm::mix( mHeights[GetIndex( low )], mHeights[GetIndex( { high.x, low.y } )], blend.x ),
            glm::mix( mHeights[GetIndex( { low.x, high.y } )], mHeights[GetIndex( high )], blend.x ), blend.y );
    }

    auto TerrainStroke::Touch( const TerrainRegion &region ) -> void {
        if ( region.IsEmpty() ) {
            return;
        }

        mTouched = mTouched.IsEmpty() ? region : TerrainRegion{ glm::min( mTouched.mFirst, region.mFirst ), glm::max( mTouched.mEnd, region.mEnd ) };
    }

    auto GetTerrainInfluence( const float2 position, const TerrainDab &dab, const TerrainBrush &brush ) -> f32 {
        const f32 radius{ brush.mRadius * dab.mScale };
        const float2 offset{ ( position - dab.mPosition ) / radius };
        const f32 turn{ glm::radians( brush.mRotation + dab.mRotation ) };
        const auto turned{ [&]( const float2 value ) {
            return float2{ value.x * glm::cos( turn ) + value.y * glm::sin( turn ), value.y * glm::cos( turn ) - value.x * glm::sin( turn ) };
        } };

        if ( brush.mShape == TerrainBrushShape::eAlpha && brush.mMask ) {
            return brush.mMask->Sample( turned( offset ) * 0.5f + 0.5f );
        }

        const f32 distance{ glm::length( offset ) };

        if ( distance >= 1.0f ) {
            return 0.0f;
        }

        const f32 falloff{ glm::clamp( brush.mFalloff, 0.001f, 1.0f ) };
        const f32 influence{ GetFalloff( brush.mFalloffShape, ( distance - 1.0f + falloff ) / falloff ) };

        if ( brush.mShape == TerrainBrushShape::ePattern && brush.mMask ) {
            return influence * brush.mMask->Sample( glm::fract( turned( position ) / brush.mPatternSize ) );
        }

        return influence;
    }

    template<typename Change>
    auto TerrainStroke::ForBrush( const TerrainDab &dab, const TerrainBrush &brush, Change &&change ) -> bool {
        // An alpha brush covers a square, whose corners reach further when it turns.
        const f32 reach{ brush.mShape == TerrainBrushShape::eAlpha ? glm::sqrt( 2.0f ) : 1.0f };
        const auto region{ GetRegion( dab.mPosition, brush.mRadius * dab.mScale * reach ) };

        if ( region.IsEmpty() ) {
            return false;
        }

        eastl::vector<ubyte> changed( region.GetSize().y );

        ForRows( region.GetSize().y, [&]( const u32 first, const u32 end ) {
            for ( u32 row{ first }; row < end; ++row ) {
                for ( u32 x{ region.mFirst.x }; x < region.mEnd.x; ++x ) {
                    const uint2 point{ x, region.mFirst.y + row };

                    if ( const f32 influence{ GetTerrainInfluence( GetPosition( point ), dab, brush ) }; influence > 0.0f ) {
                        changed[row] |= change( point, influence ) ? 1 : 0;
                    }
                }
            }
        } );

        return eastl::any_of( changed.begin(), changed.end(), []( const ubyte row ) { return row != 0; } );
    }

    auto TerrainStroke::Apply( const TerrainDab &dab, const TerrainBrush &brush, const TerrainToolSettings &settings ) -> bool {
        if ( brush.mRadius <= 0.0f || dab.mSeconds <= 0.0f ) {
            return false;
        }

        if ( dab.mTool == TerrainTool::ePaint ) {
            return Paint( dab, brush, settings.mPaintLayer );
        }

        if ( dab.mTool == TerrainTool::eVisibility ) {
            return CutHoles( dab, brush );
        }

        if ( dab.mTool == TerrainTool::eErosion || dab.mTool == TerrainTool::eHydro ) {
            return Erode( dab, brush, settings );
        }

        const f32 amount{ glm::clamp( brush.mStrength, 0.0f, 1.0f ) * dab.mSeconds };
        const f32 sign{ dab.mReverse ? -1.0f : 1.0f };

        // Smoothing reads its neighbours, so it needs the ground as it was.
        const auto smoothed{ dab.mTool == TerrainTool::eSmooth ? mHeights : eastl::vector<f32>{} };
        const auto apart{ eastl::max( 1u, static_cast<u32>( settings.mSmoothSize / mWorld.mVertexSpacing + 0.5f ) ) };

        const bool changed{ ForBrush( dab, brush, [&]( const uint2 point, const f32 influence ) {
            auto &height{ mHeights[GetIndex( point )] };
            const f32 before{ height };

            switch ( dab.mTool ) {
                case TerrainTool::eSmooth: {
                    f32 total{};

                    for ( i32 y{ -1 }; y <= 1; ++y ) {
                        for ( i32 x{ -1 }; x <= 1; ++x ) {
                            const glm::ivec2 other{ glm::ivec2{ point } + glm::ivec2{ x, y } * static_cast<i32>( apart ) };
                            total += smoothed[GetIndex( uint2{ glm::clamp( other, glm::ivec2{ 0 }, glm::ivec2{ mSize } - 1 ) } )];
                        }
                    }

                    height = glm::mix( before, total / 9.0f, glm::min( amount * influence * kBlendRate, 1.0f ) );
                    break;
                }

                case TerrainTool::eFlatten: {
                    const f32 target{ dab.mHeight - mWorld.mBaseElevation };
                    const bool isWrongWay{ ( settings.mFlattenMode == TerrainFlattenMode::eRaise && target < before ) ||
                                           ( settings.mFlattenMode == TerrainFlattenMode::eLower && target > before ) };
                    height = isWrongWay ? before : glm::mix( before, target, glm::min( amount * influence * kBlendRate, 1.0f ) );
                    break;
                }

                case TerrainTool::eNoise: {
                    f32 noise{};
                    f32 share{ 1.0f };
                    float2 place{ GetPosition( point ) / glm::max( settings.mNoiseSize, 0.01f ) };

                    for ( u32 octave{}; octave < kNoiseOctaves; ++octave ) {
                        share *= 0.5f;
                        noise += share * ( GetTerrainNoise( place, kNoiseSeed + octave ) * 2.0f - 1.0f );
                        place *= 2.0f;
                    }

                    height += sign * noise * settings.mNoiseHeight * amount * influence;
                    break;
                }

                default:
                    height += sign * brush.mRadius * kSculptRate * amount * influence;
                    break;
            }

            return height != before;
        } ) };

        if ( changed ) {
            Touch( GetRegion( dab.mPosition, brush.mRadius * dab.mScale * glm::sqrt( 2.0f ) ) );
        }

        return changed;
    }

    auto TerrainStroke::Stamp( const TerrainDab &dab, const TerrainBrush &brush, const f32 height ) -> bool {
        const bool changed{ ForBrush( dab, brush, [&]( const uint2 point, const f32 influence ) {
            mHeights[GetIndex( point )] += height * influence;
            return true;
        } ) };

        if ( changed ) {
            Touch( GetRegion( dab.mPosition, brush.mRadius * dab.mScale * glm::sqrt( 2.0f ) ) );
        }

        return changed;
    }

    auto TerrainStroke::Erode( const TerrainDab &dab, const TerrainBrush &brush, const TerrainToolSettings &settings ) -> bool {
        const bool isWater{ dab.mTool == TerrainTool::eHydro };
        const auto region{ GetRegion( dab.mPosition, brush.mRadius * ( isWater ? kErosionMargin : 1.0f ) ) };

        if ( region.IsEmpty() || glm::any( glm::lessThan( region.GetSize(), uint2{ 3 } ) ) ) {
            return false;
        }

        if ( !mErosion ) {
            mErosion.emplace( mHeights, mSize, float2{ mWorld.mVertexSpacing } );
        }

        const auto size{ region.GetSize() };
        eastl::vector<f32> mask( static_cast<usize>( size.x ) * size.y );

        ForRows( size.y, [&]( const u32 first, const u32 end ) {
            for ( u32 y{ first }; y < end; ++y ) {
                for ( u32 x{}; x < size.x; ++x ) {
                    mask[static_cast<usize>( y ) * size.x + x] = GetTerrainInfluence( GetPosition( region.mFirst + uint2{ x, y } ), dab, brush );
                }
            }
        } );

        const f32 strength{ glm::clamp( brush.mStrength, 0.0f, 1.0f ) };

        if ( isWater ) {
            // A strong brush gives the water more time.
            mErosion->Rain( region, mask, settings.mHydro, dab.mSeconds * 2.0f * strength );
        }
        else {
            mErosion->Slide( region, mask, settings.mErosion, strength, eastl::max( 1u, static_cast<u32>( dab.mSeconds * kSlideStepsPerSecond ) ) );
        }

        mEroded = mEroded.IsEmpty() ? region : TerrainRegion{ glm::min( mEroded.mFirst, region.mFirst ), glm::max( mEroded.mEnd, region.mEnd ) };
        Touch( region );
        return true;
    }

    auto TerrainStroke::Finish() -> void {
        if ( mErosion && !mEroded.IsEmpty() ) {
            mErosion->Settle( mEroded );
            Touch( mEroded );
        }

        mErosion.reset();
        mEroded = {};
    }

    auto TerrainStroke::Ramp( const float2 from, const float2 to, const TerrainToolSettings &settings, const f32 strength ) -> bool {
        const float2 along{ to - from };
        const f32 length{ glm::length( along ) };

        if ( length < mWorld.mVertexSpacing ) {
            return false;
        }

        const float2 heights{ GetHeight( from ), GetHeight( to ) };
        const f32 inner{ settings.mRampWidth * 0.5f };
        const f32 outer{ inner + glm::max( settings.mRampFalloff, 0.001f ) };
        const auto region{ GetRegion( ( from + to ) * 0.5f, length * 0.5f + outer ) };

        for ( u32 y{ region.mFirst.y }; y < region.mEnd.y; ++y ) {
            for ( u32 x{ region.mFirst.x }; x < region.mEnd.x; ++x ) {
                const float2 position{ GetPosition( { x, y } ) };
                const f32 share{ glm::clamp( glm::dot( position - from, along ) / ( length * length ), 0.0f, 1.0f ) };
                const f32 distance{ glm::distance( position, from + along * share ) };

                if ( distance < outer ) {
                    auto &height{ mHeights[GetIndex( { x, y } )] };
                    const f32 influence{ 1.0f - glm::smoothstep( inner, outer, distance ) };
                    height = glm::mix( height, glm::mix( heights.x, heights.y, share ) - mWorld.mBaseElevation, influence * strength );
                }
            }
        }

        Touch( region );
        return true;
    }

    auto TerrainStroke::Mirror( const u32 axis, const bool fromHigher ) -> bool {
        PreparePaint();
        const uint2 last{ mSize - 1u };

        for ( u32 y{}; y < mSize.y; ++y ) {
            for ( u32 x{}; x < mSize.x; ++x ) {
                const uint2 point{ x, y };
                const bool isHigher{ point[axis] * 2 > last[axis] };

                if ( isHigher == fromHigher ) {
                    continue;
                }

                uint2 source{ point };
                source[axis] = last[axis] - point[axis];
                mHeights[GetIndex( point )] = mHeights[GetIndex( source )];
                mPaint.mWeights[GetIndex( point )] = mPaint.mWeights[GetIndex( source )];
            }
        }

        mPaintTouched = true;
        Touch( { .mFirst = {}, .mEnd = mSize } );
        return true;
    }

    // Unpainted ground starts from what its height and slope give it.
    auto TerrainStroke::PreparePaint() -> void {
        if ( !mPaint.mWeights.empty() ) {
            return;
        }

        const auto &source{ mMaps.mPaint };

        if ( source && source->mWidth == mSize.x && source->mHeight == mSize.y ) {
            mPaint = *source;
            return;
        }

        const f32 scale{ eastl::max( mWorld.mHeightScale, kSmallestHeightScale ) };
        mPaint.mWidth = mSize.x;
        mPaint.mHeight = mSize.y;
        mPaint.mWeights.resize( mHeights.size() );

        ForRows( mSize.y, [&]( const u32 first, const u32 end ) {
            for ( u32 y{ first }; y < end; ++y ) {
                for ( u32 x{}; x < mSize.x; ++x ) {
                    const auto index{ GetIndex( { x, y } ) };

                    if ( source ) {
                        const uint2 nearest{ float2{ x, y } / float2{ mSize - 1u } * float2{ source->mWidth - 1, source->mHeight - 1 } + 0.5f };
                        mPaint.mWeights[index] = source->mWeights[static_cast<usize>( nearest.y ) * source->mWidth + nearest.x];
                        continue;
                    }

                    const uint2 low{ eastl::max( x, 1u ) - 1, eastl::max( y, 1u ) - 1 };
                    const uint2 high{ glm::min( uint2{ x + 1, y + 1 }, mSize - 1u ) };
                    const float2 slope{
                        ( mHeights[GetIndex( { high.x, y } )] - mHeights[GetIndex( { low.x, y } )] ) / ( static_cast<f32>( high.x - low.x ) * mWorld.mVertexSpacing ),
                        ( mHeights[GetIndex( { x, high.y } )] - mHeights[GetIndex( { x, low.y } )] ) / ( static_cast<f32>( high.y - low.y ) * mWorld.mVertexSpacing ),
                    };
                    mPaint.mWeights[index] = GetAutomaticTerrainWeights( mHeights[index] / scale, 1.0f / glm::sqrt( 1.0f + glm::dot( slope, slope ) ), mSurface );
                }
            }
        } );
    }

    auto TerrainStroke::Paint( const TerrainDab &dab, const TerrainBrush &brush, const u32 layer ) -> bool {
        PreparePaint();
        const f32 amount{ glm::clamp( brush.mStrength, 0.0f, 1.0f ) * dab.mSeconds * kTerrainPaintRate };
        const u32 chosen{ eastl::min( layer, kTerrainSurfaceLayerCount - 1 ) };
        const u32 seed{ mRandom++ };

        const bool changed{ ForBrush( dab, brush, [&]( const uint2 point, const f32 influence ) {
            auto &weights{ mPaint.mWeights[GetIndex( point )] };
            const u32 before{ weights[chosen] };
            const f32 wanted{ glm::mix( static_cast<f32>( before ), dab.mReverse ? 0.0f : kFullWeight, glm::min( amount * influence, 1.0f ) ) };

            // Rounded at random, so steps smaller than one add up too.
            const f32 chance{ glm::fract( glm::sin( glm::dot( float2{ point + seed }, float2{ 12.9898f, 78.233f } ) ) * 43758.5453f ) };
            const u32 after{ static_cast<u32>( glm::clamp( wanted + chance, 0.0f, kFullWeight ) ) };

            if ( after == before ) {
                return false;
            }

            // The other layers share what is left as they did; with none, the first other one takes it.
            u32 rest{};

            for ( u32 index{}; index < kTerrainSurfaceLayerCount; ++index ) {
                rest += index == chosen ? 0u : weights[index];
            }

            const u32 left{ static_cast<u32>( kFullWeight ) - after };
            const u32 fallback{ chosen == 0 ? 1u : 0u };
            u32 largest{ fallback };
            u32 total{};

            for ( u32 index{}; index < kTerrainSurfaceLayerCount; ++index ) {
                if ( index != chosen ) {
                    weights[index] = static_cast<ubyte>( rest > 0 ? weights[index] * left / rest : 0u );
                    total += weights[index];
                    largest = weights[index] > weights[largest] ? index : largest;
                }
            }

            weights[largest] = static_cast<ubyte>( weights[largest] + left - total );
            weights[chosen] = static_cast<ubyte>( after );
            return true;
        } ) };

        mPaintTouched |= changed;
        return changed;
    }

    auto TerrainStroke::CutHoles( const TerrainDab &dab, const TerrainBrush &brush ) -> bool {
        const uint2 quads{ mSize - 1u };

        if ( mHoles.mBits.empty() ) {
            const auto &source{ mMaps.mHoles };
            const bool fits{ source && source->mWidth == quads.x && source->mHeight == quads.y };
            mHoles = fits ? *source : TerrainHoleMap{
                .mWidth = quads.x,
                .mHeight = quads.y,
                .mBits = eastl::vector<u32>( TerrainHoleMap::GetWordCount( quads.x, quads.y ), 0u ),
            };
        }

        // Neighbouring rows share words, so one thread does them all.
        const auto region{ GetRegion( dab.mPosition, brush.mRadius ) };
        bool changed{};

        for ( u32 y{ region.mFirst.y }; y < eastl::min( region.mEnd.y, quads.y ); ++y ) {
            for ( u32 x{ region.mFirst.x }; x < eastl::min( region.mEnd.x, quads.x ); ++x ) {
                const float2 middle{ GetPosition( { x, y } ) + 0.5f * mWorld.mVertexSpacing };

                if ( glm::distance( middle, dab.mPosition ) >= brush.mRadius || mHoles.IsOpen( x, y ) != dab.mReverse ) {
                    continue;
                }

                const auto index{ static_cast<usize>( y ) * quads.x + x };
                mHoles.mBits[index / 32] ^= 1u << ( index % 32 );
                changed = true;
            }
        }

        mHolesTouched |= changed;
        return changed;
    }

    auto TerrainStroke::GetMaps() -> const TerrainMaps & {
        if ( !mTouched.IsEmpty() ) {
            const f32 scale{ 1.0f / eastl::max( mWorld.mHeightScale, kSmallestHeightScale ) };
            eastl::vector<f32> heights( mHeights.size() );

            ForRows( mSize.y, [&]( const u32 first, const u32 end ) {
                for ( auto index{ GetIndex( { 0, first } ) }; index < GetIndex( { 0, end } ); ++index ) {
                    heights[index] = mHeights[index] * scale;
                }
            } );

            mMaps.mHeights = eastl::make_shared<asset::Heightmap>( *mMaps.mHeights, heights,
                asset::HeightmapRegion{ .mFirst = mTouched.mFirst, .mLast = mTouched.mEnd - 1u } );
            mTouched = {};
        }

        if ( mPaintTouched ) {
            mMaps.mPaint = eastl::make_shared<TerrainPaintMap>( mPaint );
            mPaintTouched = false;
        }

        if ( mHolesTouched ) {
            const bool hasHoles{ eastl::any_of( mHoles.mBits.begin(), mHoles.mBits.end(), []( const u32 word ) { return word != 0; } ) };
            mMaps.mHoles = hasHoles ? eastl::make_shared<TerrainHoleMap>( mHoles ) : nullptr;
            mHolesTouched = false;
        }

        return mMaps;
    }

    auto TerrainStroke::GetPaint() -> const TerrainPaintMap & {
        PreparePaint();
        return mPaint;
    }

    auto TerrainStroke::Copy( const float2 position, const f32 radius ) const -> TerrainClip {
        const u32 side{ glm::clamp( static_cast<u32>( 2.0f * radius / mWorld.mVertexSpacing ) + 1, 2u, kLargestClip ) };
        auto mask{ eastl::make_shared<TerrainMask>() };
        mask->mSize = uint2{ side };
        mask->mValues.reserve( static_cast<usize>( side ) * side );
        float2 range{ std::numeric_limits<f32>::max(), std::numeric_limits<f32>::lowest() };

        for ( u32 y{}; y < side; ++y ) {
            for ( u32 x{}; x < side; ++x ) {
                const float2 offset{ float2{ x, y } / static_cast<f32>( side - 1 ) * 2.0f - 1.0f };
                const f32 height{ GetHeight( position + offset * radius ) };
                range = { glm::min( range.x, height ), glm::max( range.y, height ) };
                mask->mValues.push_back( height );
            }
        }

        const f32 height{ glm::max( range.y - range.x, kSmallestHeightScale ) };

        for ( auto &value: mask->mValues ) {
            value = ( value - range.x ) / height;
        }

        return { .mMask = mask, .mHeight = height };
    }

    auto TerrainStroke::HasSlope( const float2 position, const f32 radius, const f32 angle ) const -> bool {
        const auto region{ GetRegion( position, radius ) };
        const f32 drop{ std::tan( glm::radians( angle ) ) * mWorld.mVertexSpacing };

        for ( u32 y{ region.mFirst.y }; y < region.mEnd.y; ++y ) {
            for ( u32 x{ region.mFirst.x }; x < region.mEnd.x; ++x ) {
                const f32 height{ mHeights[GetIndex( { x, y } )] };

                if ( ( x + 1 < mSize.x && glm::abs( mHeights[GetIndex( { x + 1, y } )] - height ) > drop ) ||
                     ( y + 1 < mSize.y && glm::abs( mHeights[GetIndex( { x, y + 1 } )] - height ) > drop ) ) {
                    return true;
                }
            }
        }

        return false;
    }
}// namespace mikoto::renderer
