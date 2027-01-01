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

#include <glm/geometric.hpp>

#include <Assets/Importer.hh>

#include <Scene/SpriteOutline.hh>

namespace mikoto::scene {
    using namespace core;

    auto FindCellOutline( const int2 &size, const eastl::function<bool( const int2 & )> &isSolid ) -> eastl::vector<OutlineEdge> {
        eastl::vector<OutlineEdge> outline{};

        const auto isInside{ [&]( const int2 &cell ) {
            return cell.x >= 0 && cell.y >= 0 && cell.x < size.x && cell.y < size.y && isSolid( cell );
        } };

        // The lines between the cells, one after the other, along an axis. Pieces that go on are one.
        const auto addLines{ [&]( const int2 &along, const int2 &across, const i32 length, const i32 lines ) {
            for ( i32 line{}; line <= lines; ++line ) {
                i32 side{};
                i32 start{};

                for ( i32 place{}; place <= length; ++place ) {
                    const auto cell{ along * place + across * line };
                    const bool isEnd{ place == length };
                    const bool isAfter{ !isEnd && isInside( cell ) };
                    const bool isBefore{ !isEnd && isInside( cell - across ) };
                    const auto next{ static_cast<i32>( isAfter ) - static_cast<i32>( isBefore ) };

                    if ( next == side ) {
                        continue;
                    }

                    if ( side != 0 ) {
                        const float2 first{ along * start + across * line };
                        const float2 last{ cell };

                        // Left of the X axis is up, and left of the Y axis is down the X axis.
                        const bool isForward{ ( side > 0 ) == ( along.x != 0 ) };
                        outline.push_back( isForward ? OutlineEdge{ first, last } : OutlineEdge{ last, first } );
                    }

                    side = next;
                    start = place;
                }
            }
        } };

        addLines( { 1, 0 }, { 0, 1 }, size.x, size.y );
        addLines( { 0, 1 }, { 1, 0 }, size.y, size.x );
        return outline;
    }

    auto MakeOutline( const eastl::span<const float2> corners ) -> eastl::vector<OutlineEdge> {
        eastl::vector<OutlineEdge> outline{};

        for ( usize index{}; index < corners.size(); ++index ) {
            outline.push_back( { corners[index], corners[( index + 1 ) % corners.size()] } );
        }

        return outline;
    }

    auto MakeShadowWalls( const eastl::span<const OutlineEdge> outline ) -> asset::MeshNodeDescription {
        static constexpr u32 kCorners{ 4 };

        asset::MeshNodeDescription node{};
        node.mName = "Shadow walls";
        node.mVertices.reserve( outline.size() * kCorners );

        for ( const auto &[start, end]: outline ) {
            const auto along{ end - start };
            const auto length{ glm::length( along ) };

            if ( length <= 0.0f ) {
                continue;
            }

            const auto first{ static_cast<u32>( node.mVertices.size() ) };
            const float3 inward{ -along.y / length, along.x / length, 0.0f };

            for ( const auto &position: { float3{ start, 0.0f }, float3{ start, 1.0f }, float3{ end, 1.0f }, float3{ end, 0.0f } } ) {
                auto &vertex{ node.mVertices.emplace_back() };
                vertex.mPosition = position;
                vertex.mNormals = inward;
            }

            for ( const auto corner: { 0u, 1u, 2u, 0u, 2u, 3u } ) {
                node.mIndices.push_back( first + corner );
            }
        }

        return node;
    }

}// namespace mikoto::scene
