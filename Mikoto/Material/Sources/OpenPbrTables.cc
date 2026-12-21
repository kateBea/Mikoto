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

#include <cstring>
#include <fstream>

#include <glm/glm.hpp>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Material/OpenPbrTables.hh>

namespace mikoto::material {

    using namespace mikoto::core;

    // "MOPT", little-endian, then the format's version.
    static constexpr u32 kTablesMagic{ 0x54504F4D };
    static constexpr u32 kTablesVersion{ 1 };
    static constexpr u32 kHeaderWords{ 4 };
    static constexpr u32 kShapeWords{ 4 };

    // The tables span IORs from 1 / kIorMax to kIorMax: the lower half of the IOR axis holds
    // inverse IORs ( leaving a denser medium ), the upper half IORs above one.
    static constexpr f32 kIorMax{ 2.5f };
    static constexpr u32 kLastIndex{ kOpenPbrTableSize - 1 };

    auto LoadOpenPbrTables( const filesystem::Path &path ) -> OpenPbrTables {
        MKT_BEGIN_PROFILER();

        std::ifstream stream{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary };

        if ( !stream ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot open the OpenPBR tables." );
        }

        stream.seekg( 0, std::ios::end );
        eastl::vector<u8> bytes( static_cast<usize>( stream.tellg() ) );
        stream.seekg( 0, std::ios::beg );
        stream.read( reinterpret_cast<char *>( bytes.data() ), static_cast<std::streamsize>( bytes.size() ) );

        const usize directoryBytes{ ( kHeaderWords + kShapeWords * kOpenPbrTableCount ) * sizeof( u32 ) };

        if ( !stream || bytes.size() < directoryBytes ) {
            MKT_THROW_RUNTIME_ERROR( "The OpenPBR tables are truncated." );
        }

        u32 header[kHeaderWords]{};
        std::memcpy( header, bytes.data(), sizeof( header ) );

        if ( header[0] != kTablesMagic || header[1] != kTablesVersion || header[2] != kOpenPbrTableCount ) {
            MKT_THROW_RUNTIME_ERROR( "The OpenPBR tables have an unknown format." );
        }

        OpenPbrTables tables{};
        usize offset{};

        for ( u32 table{}; table < kOpenPbrTableCount; ++table ) {
            u32 shape[kShapeWords]{};
            std::memcpy( shape, bytes.data() + ( kHeaderWords + table * kShapeWords ) * sizeof( u32 ), sizeof( shape ) );

            tables.mShapes[table] = { .mWidth = shape[0], .mHeight = shape[1], .mDepth = shape[2], .mChannels = shape[3], .mOffset = offset };
            offset += tables.mShapes[table].GetValueCount();
        }

        if ( bytes.size() != directoryBytes + offset * sizeof( f32 ) ) {
            MKT_THROW_RUNTIME_ERROR( "The OpenPBR tables' size doesn't match their shapes." );
        }

        tables.mValues.resize( offset );
        std::memcpy( tables.mValues.data(), bytes.data() + directoryBytes, offset * sizeof( f32 ) );
        return tables;
    }

    // The tables' axes, as Adobe's openpbr_*_to_exact_index: fractional entry indices.
    // Roughness is perceptual ( alpha = roughness² ) and cos θ linear, both over [0, 1].
    MKT_NODISCARD static auto GetUnitIndex( const f32 value ) -> f32 {
        return glm::clamp( value, 0.0f, 1.0f ) * static_cast<f32>( kLastIndex );
    }

    // An IOR below one indexes the lower half by its inverse, mirrored; above one the upper half.
    MKT_NODISCARD static auto GetIorIndex( const f32 ior ) -> f32 {
        constexpr u32 half{ kOpenPbrTableSize / 2 };
        constexpr f32 halfLast{ static_cast<f32>( half - 1 ) };

        if ( ior < 1.0f ) {
            const auto fraction{ ( 1.0f / ior - 1.0f ) / ( kIorMax - 1.0f ) };
            return glm::clamp( halfLast - fraction * halfLast, 0.0f, static_cast<f32>( kLastIndex ) );
        }

        const auto fraction{ ( ior - 1.0f ) / ( kIorMax - 1.0f ) };
        return glm::clamp( static_cast<f32>( half ) + fraction * halfLast, 0.0f, static_cast<f32>( kLastIndex ) );
    }

    // Linear interpolation along one axis of a single-channel table, at a fractional index.
    template<typename Fetch>
    MKT_NODISCARD static auto Interpolate( const f32 index, Fetch &&fetch ) -> f32 {
        const auto lower{ static_cast<u32>( index ) };
        const auto upper{ glm::min( lower + 1, kLastIndex ) };
        const auto t{ index - static_cast<f32>( lower ) };
        return glm::mix( fetch( lower ), fetch( upper ), t );
    }

    auto LookUpMetalEnergyComplement( const OpenPbrTables &tables, const f32 roughness, const f32 cosTheta ) -> f32 {
        // array[roughness][cos θ]: cos θ is the contiguous axis.
        const auto values{ tables.GetValues( OpenPbrTable::eIdealMetalEnergyComplement ) };
        const auto row{ GetUnitIndex( roughness ) };
        const auto column{ GetUnitIndex( cosTheta ) };

        return Interpolate( row, [&]( const u32 r ) {
            return Interpolate( column, [&]( const u32 c ) { return values[r * kOpenPbrTableSize + c]; } );
        } );
    }

    auto LookUpOpaqueDielectricEnergyComplement( const OpenPbrTables &tables, const f32 ior, const f32 roughness, const f32 cosTheta ) -> f32 {
        // array[IOR][roughness][cos θ].
        const auto values{ tables.GetValues( OpenPbrTable::eOpaqueDielectricEnergyComplement ) };
        const auto x{ GetIorIndex( ior ) };
        const auto y{ GetUnitIndex( roughness ) };
        const auto z{ GetUnitIndex( cosTheta ) };

        return Interpolate( x, [&]( const u32 i ) {
            return Interpolate( y, [&]( const u32 j ) {
                return Interpolate( z, [&]( const u32 k ) { return values[( i * kOpenPbrTableSize + j ) * kOpenPbrTableSize + k]; } );
            } );
        } );
    }
}// namespace mikoto::material
