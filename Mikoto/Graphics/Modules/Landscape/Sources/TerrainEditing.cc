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

#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>

#include <glm/glm.hpp>

#include <EASTL/algorithm.h>
#include <EASTL/shared_ptr.h>

#include <Assets/ImageProcessing.hh>

#include <Core/Exception.hh>

#include <Graphics/Modules/Landscape/TerrainEditing.hh>
#include <Graphics/Modules/Landscape/TerrainMaps.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;

    // =================================================
    // Files
    // =================================================

    using Bytes = eastl::vector<ubyte>;

    static constexpr f32 kLargestShort{ 65535.0f };
    static constexpr u32 kFullWeight{ 255 };

    static auto WriteBytes( const filesystem::Path &file, const Bytes &bytes ) -> void {
        std::ofstream stream{ file.GetPathTyped<std::filesystem::path>(), std::ios::binary };
        stream.write( reinterpret_cast<const char *>( bytes.data() ), static_cast<std::streamsize>( bytes.size() ) );

        if ( !stream ) {
            MKT_THROW_RUNTIME_ERROR( "The file can't be written." );
        }
    }

    static auto AppendBigEndian( Bytes &bytes, const u32 value ) -> void {
        for ( i32 shift{ 24 }; shift >= 0; shift -= 8 ) {
            bytes.push_back( static_cast<ubyte>( value >> shift ) );
        }
    }

    // The checksum of PNG chunks ( the PNG specification, annex D ).
    static auto GetChecksum( const ubyte *data, const usize size ) -> u32 {
        static const auto kTable{ [] {
            std::array<u32, 256> table{};

            for ( u32 index{}; index < table.size(); ++index ) {
                u32 value{ index };

                for ( u32 bit{}; bit < 8; ++bit ) {
                    value = ( value & 1u ) != 0 ? 0xedb88320u ^ ( value >> 1 ) : value >> 1;
                }

                table[index] = value;
            }

            return table;
        }() };

        u32 checksum{ 0xffffffffu };

        for ( usize index{}; index < size; ++index ) {
            checksum = kTable[( checksum ^ data[index] ) & 0xffu] ^ ( checksum >> 8 );
        }

        return ~checksum;
    }

    static auto AppendChunk( Bytes &png, const char ( &name )[5], const Bytes &content ) -> void {
        AppendBigEndian( png, static_cast<u32>( content.size() ) );
        const auto start{ png.size() };
        png.insert( png.end(), reinterpret_cast<const ubyte *>( name ), reinterpret_cast<const ubyte *>( name ) + 4 );
        png.insert( png.end(), content.begin(), content.end() );
        AppendBigEndian( png, GetChecksum( png.data() + start, png.size() - start ) );
    }

    // A grey PNG whose data is stored, not compressed: heights barely compress, and the image
    // library writes 8 bits only. @p rows are its samples, big-endian when 16-bit.
    static auto MakeGreyPng( const u32 width, const u32 height, const ubyte bits, const Bytes &rows ) -> Bytes {
        constexpr usize kLargestBlock{ 65535 };
        constexpr u32 kAdlerModulus{ 65521 };
        const usize stride{ rows.size() / height };

        // Every row starts with its filter, none.
        Bytes data{};
        data.reserve( rows.size() + height );

        for ( u32 row{}; row < height; ++row ) {
            data.push_back( 0 );
            data.insert( data.end(), rows.begin() + row * stride, rows.begin() + ( row + 1 ) * stride );
        }

        // zlib around deflate's stored blocks ( RFC 1950, RFC 1951 ).
        Bytes stored{ 0x78, 0x01 };
        u32 low{ 1 };
        u32 high{};

        for ( const auto value: data ) {
            low = ( low + value ) % kAdlerModulus;
            high = ( high + low ) % kAdlerModulus;
        }

        for ( usize start{}; start < data.size(); start += kLargestBlock ) {
            const auto size{ static_cast<u16>( eastl::min( kLargestBlock, data.size() - start ) ) };
            const auto inverse{ static_cast<u16>( ~size ) };
            stored.push_back( start + size == data.size() ? 1 : 0 );
            stored.push_back( static_cast<ubyte>( size ) );
            stored.push_back( static_cast<ubyte>( size >> 8 ) );
            stored.push_back( static_cast<ubyte>( inverse ) );
            stored.push_back( static_cast<ubyte>( inverse >> 8 ) );
            stored.insert( stored.end(), data.begin() + start, data.begin() + start + size );
        }

        AppendBigEndian( stored, high << 16 | low );

        Bytes header{};
        AppendBigEndian( header, width );
        AppendBigEndian( header, height );
        header.push_back( bits );

        // Grey, and the only compression, filtering and interlacing there are.
        for ( u32 index{}; index < 4; ++index ) {
            header.push_back( 0 );
        }

        Bytes png{ 0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a };
        AppendChunk( png, "IHDR", header );
        AppendChunk( png, "IDAT", stored );
        AppendChunk( png, "IEND", {} );
        return png;
    }

    auto IsRawTerrainFile( const filesystem::Path &file ) -> bool {
        return file.IsExtension( "r16" ) || file.IsExtension( "raw" );
    }

    auto LoadTerrainHeights( const filesystem::Path &file ) -> asset::HeightmapHandle {
        if ( !IsRawTerrainFile( file ) ) {
            return eastl::make_shared<asset::Heightmap>( asset::ProcessImage2D( file, true ) );
        }

        std::ifstream stream{ file.GetPathTyped<std::filesystem::path>(), std::ios::binary | std::ios::ate };
        const auto size{ stream ? static_cast<usize>( stream.tellg() ) : usize{} };
        const auto side{ static_cast<u32>( std::lround( std::sqrt( static_cast<f64>( size / sizeof( u16 ) ) ) ) ) };

        if ( side < asset::kMinHeightmapSize || static_cast<usize>( side ) * side * sizeof( u16 ) != size ) {
            MKT_THROW_RUNTIME_ERROR( "A raw heightmap is a square of 16-bit heights." );
        }

        Bytes bytes( size );
        stream.seekg( 0 );
        stream.read( reinterpret_cast<char *>( bytes.data() ), static_cast<std::streamsize>( size ) );
        return eastl::make_shared<asset::Heightmap>( side, side, eastl::span<const ubyte>{ bytes }, float2{ 0.0f, 1.0f }, asset::HeightPrecision::e16Bit );
    }

    auto SaveTerrainHeights( const filesystem::Path &file, const asset::Heightmap &heights ) -> void {
        const bool isRaw{ IsRawTerrainFile( file ) };
        const auto range{ heights.GetRange() };
        Bytes rows{};
        rows.reserve( static_cast<usize>( heights.GetWidth() ) * heights.GetHeight() * sizeof( u16 ) );

        for ( u32 y{}; y < heights.GetHeight(); ++y ) {
            for ( u32 x{}; x < heights.GetWidth(); ++x ) {
                const f32 share{ ( heights.Load( x, y ) - range.x ) / ( range.y - range.x ) };
                const auto value{ static_cast<u32>( glm::clamp( share, 0.0f, 1.0f ) * kLargestShort + 0.5f ) };
                const auto low{ static_cast<ubyte>( value ) };
                const auto high{ static_cast<ubyte>( value >> 8 ) };

                // PNG stores the high byte first.
                rows.push_back( isRaw ? low : high );
                rows.push_back( isRaw ? high : low );
            }
        }

        WriteBytes( file, isRaw ? rows : MakeGreyPng( heights.GetWidth(), heights.GetHeight(), 16, rows ) );
    }

    auto SaveTerrainLayer( const filesystem::Path &file, const TerrainPaintMap &paint, const u32 layer ) -> void {
        Bytes rows{};
        rows.reserve( paint.mWeights.size() );

        for ( const auto &weights: paint.mWeights ) {
            rows.push_back( weights[layer] );
        }

        WriteBytes( file, MakeGreyPng( paint.mWidth, paint.mHeight, 8, rows ) );
    }

    auto LoadTerrainLayer( const filesystem::Path &file, const TerrainPaintMap &paint, const u32 layer ) -> TerrainPaintMapHandle {
        const asset::Heightmap mask{ asset::ProcessImage2D( file, true ) };
        auto result{ eastl::make_shared<TerrainPaintMap>( paint ) };

        for ( u32 y{}; y < paint.mHeight; ++y ) {
            for ( u32 x{}; x < paint.mWidth; ++x ) {
                auto &weights{ result->mWeights[static_cast<usize>( y ) * paint.mWidth + x] };
                const f32 wanted{ mask.Sample( float2{ x, y } / float2{ paint.mWidth - 1, paint.mHeight - 1 } ) };
                const auto chosen{ static_cast<u32>( glm::clamp( wanted, 0.0f, 1.0f ) * static_cast<f32>( kFullWeight ) + 0.5f ) };
                const u32 rest{ kFullWeight - weights[layer] };
                u32 total{ chosen };

                for ( u32 index{}; index < kTerrainSurfaceLayerCount; ++index ) {
                    if ( index != layer ) {
                        weights[index] = static_cast<ubyte>( rest > 0 ? weights[index] * ( kFullWeight - chosen ) / rest : 0u );
                        total += weights[index];
                    }
                }

                weights[layer] = static_cast<ubyte>( chosen );

                // What rounding left over goes to the first other layer.
                weights[layer == 0 ? 1 : 0] = static_cast<ubyte>( weights[layer == 0 ? 1 : 0] + kFullWeight - total );
            }
        }

        return result;
    }

    // =================================================
    // Strokes
    // =================================================

    // At full strength, per second: metres raised per metre of radius, and how fast the ground goes
    // to what a tool wants.
    static constexpr f32 kSculptRate{ 0.2f };
    static constexpr f32 kBlendRate{ 8.0f };
    static constexpr f32 kSlideStepsPerSecond{ 60.0f };

    // Water runs past the brush, so gullies reach a valley and leave their soil there.
    static constexpr f32 kErosionMargin{ 1.35f };

    static constexpr u32 kNoiseOctaves{ 4 };
    static constexpr u32 kNoiseSeed{ 0x9e3779b9u };
    static constexpr f32 kFullPaint{ 255.0f };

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
            const f32 wanted{ glm::mix( static_cast<f32>( before ), dab.mReverse ? 0.0f : kFullPaint, glm::min( amount * influence, 1.0f ) ) };

            // Rounded at random, so steps smaller than one add up too.
            const f32 chance{ glm::fract( glm::sin( glm::dot( float2{ point + seed }, float2{ 12.9898f, 78.233f } ) ) * 43758.5453f ) };
            const u32 after{ static_cast<u32>( glm::clamp( wanted + chance, 0.0f, kFullPaint ) ) };

            if ( after == before ) {
                return false;
            }

            // The other layers share what is left as they did; with none, the first other one takes it.
            u32 rest{};

            for ( u32 index{}; index < kTerrainSurfaceLayerCount; ++index ) {
                rest += index == chosen ? 0u : weights[index];
            }

            const u32 left{ static_cast<u32>( kFullPaint ) - after };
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

    // =================================================
    // Editing
    // =================================================

    TerrainSurfaceSettings::TerrainSurfaceSettings() {
        struct Preset {
            core::cstr mName{};
            float3 mColor{};
            float2 mHeights{};
            f32 mSlope{};
        };

        // The first four cover the ground by height and slope; the rest wait to be painted.
        static constexpr Preset kPresets[]{
            { "Sand", { 0.52f, 0.38f, 0.21f }, { -1.0f, 0.27f }, 0.0f },
            { "Grass", { 0.12f, 0.24f, 0.065f }, { 0.16f, 0.68f }, 0.0f },
            { "Rock", { 0.26f, 0.24f, 0.22f }, { 0.5f, 0.9f }, 1.0f },
            { "Snow", { 0.86f, 0.90f, 0.94f }, { 0.8f, 2.0f }, 0.0f },
            { "Dirt", { 0.24f, 0.16f, 0.1f }, { 0.0f, 1.0f }, 0.0f },
            { "Gravel", { 0.35f, 0.33f, 0.3f }, { 0.0f, 1.0f }, 0.0f },
            { "Mud", { 0.12f, 0.08f, 0.05f }, { 0.0f, 1.0f }, 0.0f },
            { "Burnt", { 0.03f, 0.027f, 0.025f }, { 0.0f, 1.0f }, 0.0f },
        };
        static constexpr u32 kAutomaticLayers{ 4 };

        for ( u32 index{}; index < kTerrainSurfaceLayerCount; ++index ) {
            const auto &preset{ kPresets[index] };
            mLayers[index].mName = preset.mName;
            mLayers[index].mTint = preset.mColor;
            mLayers[index].mHeightRange = preset.mHeights;
            mLayers[index].mSlopeInfluence = preset.mSlope;
            mLayers[index].mIsAutomatic = index < kAutomaticLayers;
        }
    }

    auto GetAutomaticTerrainWeights( const f32 height, const f32 normalY, const TerrainSurfaceSettings &surface ) -> TerrainWeights {
        constexpr f32 kFull{ 255.0f };
        eastl::array<f32, kTerrainSurfaceLayerCount> shares{};
        const f32 width{ glm::max( surface.mBlendWidth, 0.001f ) };
        const f32 slope{ glm::smoothstep( 0.15f, 0.65f, 1.0f - glm::abs( normalY ) ) };
        f32 total{};

        for ( u32 index{}; index < kTerrainSurfaceLayerCount; ++index ) {
            const auto &layer{ surface.mLayers[index] };

            if ( layer.mIsAutomatic ) {
                const f32 low{ glm::smoothstep( layer.mHeightRange.x - width, layer.mHeightRange.x + width, height ) };
                const f32 high{ 1.0f - glm::smoothstep( layer.mHeightRange.y - width, layer.mHeightRange.y + width, height ) };
                shares[index] = glm::mix( low * high * ( 1.0f - slope ), slope, glm::clamp( layer.mSlopeInfluence, 0.0f, 1.0f ) );
                total += shares[index];
            }
        }

        // Rounded down; the largest layer takes what is missing from the full weight.
        TerrainWeights weights{};
        u32 largest{};
        u32 sum{};

        for ( u32 index{}; index < kTerrainSurfaceLayerCount && total > 1e-6f; ++index ) {
            weights[index] = static_cast<ubyte>( shares[index] / total * kFull );
            sum += weights[index];
            largest = weights[index] > weights[largest] ? index : largest;
        }

        weights[largest] = static_cast<ubyte>( weights[largest] + static_cast<u32>( kFull ) - sum );
        return weights;
    }

    auto IntersectTerrain( const WorldDescription &world, const eastl::shared_ptr<const asset::Heightmap> &heights,
        float3 origin, float3 direction, float3 &position ) -> bool {
        if ( !IsTerrainDescriptionValid( world ) || glm::dot( direction, direction ) < 1e-12f ) {
            return false;
        }
        const auto size{ world.GetWorldSize() };
        float entry{};
        float exit{ 1 };
        for ( const int axis: { 0, 2 } ) {
            const float minimum{ axis == 0 ? world.mOrigin.x : world.mOrigin.y };
            const float maximum{ minimum + ( axis == 0 ? size.x : size.y ) };
            if ( glm::abs( direction[axis] ) < 1e-10f ) {
                if ( origin[axis] < minimum || origin[axis] > maximum ) {
                    return false;
                }
            }
            else {
                const float a{ ( minimum - origin[axis] ) / direction[axis] };
                const float b{ ( maximum - origin[axis] ) / direction[axis] };
                entry = glm::max( entry, glm::min( a, b ) );
                exit = glm::min( exit, glm::max( a, b ) );
            }
        }
        if ( entry > exit ) {
            return false;
        }
        const int columns{ as<int>( world.GetResolutionX() ) - 1 };
        const int rows{ as<int>( world.GetResolutionY() ) - 1 };
        const float3 start{ origin + direction * glm::min( entry + 1e-7f, exit ) };
        int x{ glm::clamp( as<int>( std::floor( ( start.x - world.mOrigin.x ) / world.mVertexSpacing ) ), 0, columns - 1 ) };
        int z{ glm::clamp( as<int>( std::floor( ( start.z - world.mOrigin.y ) / world.mVertexSpacing ) ), 0, rows - 1 ) };
        const int dx{ direction.x >= 0 ? 1 : -1 };
        const int dz{ direction.z >= 0 ? 1 : -1 };
        const float infinity{ std::numeric_limits<float>::infinity() };
        const float tx{ glm::abs( direction.x ) > 1e-10f ? world.mVertexSpacing / glm::abs( direction.x ) : infinity };
        const float tz{ glm::abs( direction.z ) > 1e-10f ? world.mVertexSpacing / glm::abs( direction.z ) : infinity };
        float nextX{ tx != infinity ? ( world.mOrigin.x + ( x + ( dx > 0 ? 1 : 0 ) ) * world.mVertexSpacing - origin.x ) / direction.x : infinity };
        float nextZ{ tz != infinity ? ( world.mOrigin.y + ( z + ( dz > 0 ? 1 : 0 ) ) * world.mVertexSpacing - origin.z ) / direction.z : infinity };
        const auto vertex{ [&]( int column, int row ) {
            const float height{ heights ? heights->Sample( float2{ float( column ) / columns, float( row ) / rows } ) : 0 };
            return float3{ world.mOrigin.x + column * world.mVertexSpacing,
                world.mBaseElevation + height * world.mHeightScale, world.mOrigin.y + row * world.mVertexSpacing };
        } };
        const auto triangle{ [&]( float3 a, float3 b, float3 c, float limit ) {
            const float3 e1{ b - a };
            const float3 e2{ c - a };
            const float3 p{ glm::cross( direction, e2 ) };
            const float det{ glm::dot( e1, p ) };
            if ( glm::abs( det ) < 1e-10f ) {
                return false;
            }
            const float3 offset{ origin - a };
            const float u{ glm::dot( offset, p ) / det };
            const float3 q{ glm::cross( offset, e1 ) };
            const float v{ glm::dot( direction, q ) / det };
            const float fraction{ glm::dot( e2, q ) / det };
            if ( u < -1e-5f || v < -1e-5f || u + v > 1.00001f || fraction < entry - 1e-6f || fraction > limit + 1e-6f ) {
                return false;
            }
            position = origin + direction * fraction;
            return true;
        } };
        // Grid traversal is bounded by crossed cells, rather than all mesh triangles.
        for ( int cell{}; cell < columns + rows + 4 && x >= 0 && x < columns && z >= 0 && z < rows; ++cell ) {
            const float limit{ glm::min( exit, glm::min( nextX, nextZ ) ) };
            const auto a{ vertex( x, z ) };
            const auto b{ vertex( x + 1, z ) };
            const auto c{ vertex( x, z + 1 ) };
            const auto d{ vertex( x + 1, z + 1 ) };
            if ( triangle( a, c, b, limit ) || triangle( b, c, d, limit ) ) {
                return true;
            }
            if ( limit >= exit ) {
                break;
            }
            if ( nextX < nextZ ) {
                x += dx;
                nextX += tx;
            }
            else {
                z += dz;
                nextZ += tz;
            }
        }
        return false;
    }

}// namespace mikoto::graphics
