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

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>

#include <Assets/ImageProcessing.hh>

#include <Core/Exception.hh>

#include <Renderer/Terrain/TerrainFiles.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;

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
}// namespace mikoto::renderer
