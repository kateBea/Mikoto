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

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/sort.h>

#include <glm/glm.hpp>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Graphics/Modules/Geometry/MorphTargets.hh>

namespace mikoto::graphics {
    using namespace core;

    // Mirrored by GeometryDeform_Comp.slang: this, the deltas of one vertex after the other, then where each vertex's begin.
    struct MorphHeader {
        f32 mReach{}; // what a packed position of one stands for
        u32 mRows{};  // in bytes, from the header on
        u32 mPadding0{};
        u32 mPadding1{};
    };

    // The target and three numbers for the position, then three for the normal; 16 bits each.
    using PackedDelta = eastl::array<u32, 4>;

    static constexpr f32 kLargestPacked{ 32767.0f };
    static constexpr f32 kNormalReach{ 2.0f };// between two unit vectors
    static constexpr usize kMostTargets{ 65'536 };
    static constexpr u32 kLowBits{ 0xFFFFu };
    static constexpr u32 kHighShift{ 16 };

    static auto Pack( const f32 value, const f32 reach ) -> u32 {
        const auto share{ reach > 0.0f ? glm::clamp( value / reach, -1.0f, 1.0f ) : 0.0f };
        return static_cast<u32>( static_cast<i32>( glm::round( share * kLargestPacked ) ) ) & kLowBits;
    }

    static auto Unpack( const u32 bits, const f32 reach ) -> f32 {
        return static_cast<f32>( static_cast<i16>( bits & kLowBits ) ) / kLargestPacked * reach;
    }

    MorphTargets::MorphTargets( const eastl::span<const MorphTarget> targets, const u32 vertexCount ) {
        MKT_BEGIN_PROFILER();

        if ( targets.size() > kMostTargets ) {
            MKT_THROW_RUNTIME_ERROR( "A mesh has more morph targets than can be numbered." );
        }

        MorphHeader header{};
        eastl::vector<u32> rows( usize{ vertexCount } + 1, 0u );

        for ( const auto &target: targets ) {
            f32 reach{};

            for ( const auto &delta: target.mDeltas ) {
                if ( delta.mVertex >= vertexCount ) {
                    MKT_THROW_RUNTIME_ERROR( "A morph target moves a vertex that its mesh doesn't have." );
                }

                const auto way{ glm::abs( delta.mPosition ) };
                header.mReach = glm::max( header.mReach, glm::max( way.x, glm::max( way.y, way.z ) ) );
                reach = glm::max( reach, glm::length( delta.mPosition ) );
                ++rows[delta.mVertex + 1];
            }

            mParts.mNames.push_back( target.mName );
            mParts.mWeights.push_back( target.mWeight );
            mParts.mReaches.push_back( reach );
        }

        for ( usize vertex{ 1 }; vertex < rows.size(); ++vertex ) {
            rows[vertex] += rows[vertex - 1];
        }

        eastl::vector<PackedDelta> deltas( rows.back() );
        eastl::vector<u32> next( rows.begin(), rows.end() );

        for ( u32 index{}; index < targets.size(); ++index ) {
            for ( const auto &delta: targets[index].mDeltas ) {
                const auto &move{ delta.mPosition };
                const auto &turn{ delta.mNormal };
                deltas[next[delta.mVertex]++] = PackedDelta{
                    index | ( Pack( move.x, header.mReach ) << kHighShift ),
                    Pack( move.y, header.mReach ) | ( Pack( move.z, header.mReach ) << kHighShift ),
                    Pack( turn.x, kNormalReach ) | ( Pack( turn.y, kNormalReach ) << kHighShift ),
                    Pack( turn.z, kNormalReach ),
                };
            }
        }

        const auto deltaBytes{ deltas.size() * sizeof( PackedDelta ) };
        header.mRows = static_cast<u32>( sizeof( header ) + deltaBytes );

        auto &data{ mParts.mData };
        data.resize( header.mRows + rows.size() * sizeof( u32 ) );
        std::memcpy( data.data(), &header, sizeof( header ) );
        std::memcpy( data.data() + header.mRows, rows.data(), rows.size() * sizeof( u32 ) );

        if ( !deltas.empty() ) {
            std::memcpy( data.data() + sizeof( header ), deltas.data(), deltaBytes );
        }

        NumberNames();
    }

    MorphTargets::MorphTargets( MorphTargetParts &&parts )
        : mParts{ eastl::move( parts ) } {
        NumberNames();
    }

    auto MorphTargets::NumberNames() -> void {
        for ( usize index{}; index < mParts.mNames.size(); ++index ) {
            mNumbers.try_emplace( mParts.mNames[index], static_cast<i32>( index ) );
        }
    }

    auto MorphTargets::GetCount() const -> usize {
        return mParts.mNames.size();
    }

    auto MorphTargets::GetNames() const -> eastl::span<const eastl::string> {
        return { mParts.mNames.data(), mParts.mNames.size() };
    }

    auto MorphTargets::GetWeights() const -> eastl::span<const f32> {
        return { mParts.mWeights.data(), mParts.mWeights.size() };
    }

    auto MorphTargets::GetReaches() const -> eastl::span<const f32> {
        return { mParts.mReaches.data(), mParts.mReaches.size() };
    }

    auto MorphTargets::Find( const eastl::string_view name ) const -> i32 {
        const auto found{ mNumbers.find( eastl::string{ name } ) };
        return found != mNumbers.end() ? found->second : -1;
    }

    auto MorphTargets::GetData() const -> eastl::span<const ubyte> {
        return { mParts.mData.data(), mParts.mData.size() };
    }

    auto MorphTargets::IsValidFor( const u32 vertexCount ) const -> bool {
        const auto &data{ mParts.mData };
        const auto count{ mParts.mNames.size() };
        const auto rowBytes{ ( usize{ vertexCount } + 1 ) * sizeof( u32 ) };

        if ( mParts.mWeights.size() != count || mParts.mReaches.size() != count || data.size() < sizeof( MorphHeader ) + rowBytes ) {
            return false;
        }

        MorphHeader header{};
        std::memcpy( &header, data.data(), sizeof( header ) );

        if ( header.mRows + rowBytes != data.size() || ( header.mRows - sizeof( header ) ) % sizeof( PackedDelta ) != 0 ) {
            return false;
        }

        const auto deltas{ ( header.mRows - sizeof( header ) ) / sizeof( PackedDelta ) };
        eastl::vector<u32> rows( usize{ vertexCount } + 1 );
        std::memcpy( rows.data(), data.data() + header.mRows, rowBytes );
        return rows.front() == 0 && rows.back() == deltas && eastl::is_sorted( rows.begin(), rows.end() );
    }

    auto MorphTargets::Apply( const eastl::span<const f32> weights, const eastl::span<float3> positions, const eastl::span<float3> normals ) const -> void {
        MKT_BEGIN_PROFILER();

        const auto *data{ mParts.mData.data() };
        MorphHeader header{};
        std::memcpy( &header, data, sizeof( header ) );

        const auto readRow{ [&]( const usize vertex ) {
            u32 row{};
            std::memcpy( &row, data + header.mRows + vertex * sizeof( u32 ), sizeof( row ) );
            return row;
        } };

        for ( usize vertex{}; vertex < positions.size(); ++vertex ) {
            const auto last{ readRow( vertex + 1 ) };

            for ( auto entry{ readRow( vertex ) }; entry < last; ++entry ) {
                PackedDelta delta{};
                std::memcpy( &delta, data + sizeof( header ) + usize{ entry } * sizeof( delta ), sizeof( delta ) );
                const auto target{ delta[0] & kLowBits };
                const auto weight{ target < weights.size() ? weights[target] : 0.0f };

                if ( weight != 0.0f ) {
                    positions[vertex] += weight * float3{ Unpack( delta[0] >> kHighShift, header.mReach ), Unpack( delta[1], header.mReach ), Unpack( delta[1] >> kHighShift, header.mReach ) };
                    normals[vertex] += weight * float3{ Unpack( delta[2], kNormalReach ), Unpack( delta[2] >> kHighShift, kNormalReach ), Unpack( delta[3], kNormalReach ) };
                }
            }
        }
    }
}// namespace mikoto::graphics
