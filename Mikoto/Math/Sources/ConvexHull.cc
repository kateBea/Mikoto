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
#include <EASTL/array.h>

#include <glm/glm.hpp>
#include <glm/gtx/norm.hpp>

#include <Math/ConvexHull.hh>

namespace mikoto::math {

    using namespace mikoto::core;

    // A tetrahedron has four vertices: fewer cannot enclose a volume.
    static constexpr u32 kMinimumHullVertices{ 4 };

    // Planes whose normals agree to this ( dot ) and offsets to the tolerance are one plane.
    static constexpr f32 kCoplanarNormalDot{ 0.9999f };

    struct HullFace {
        eastl::array<u32, 3> mVertices{};
        float3 mNormal{};// unit, outward
        f32 mOffset{};   // n.x = offset on the face's plane
    };

    // A sliver whose doubled area is below this has no usable normal.
    static constexpr f32 kDegenerateAreaSquared{ 1e-20f };

    MKT_NODISCARD static auto MakeFace( eastl::span<const float3> points, const u32 a, const u32 b, const u32 c ) -> HullFace {
        const auto cross{ glm::cross( points[b] - points[a], points[c] - points[a] ) };
        const auto normal{ glm::length2( cross ) > kDegenerateAreaSquared ? glm::normalize( cross ) : float3{} };

        return HullFace{ .mVertices = { a, b, c }, .mNormal = normal, .mOffset = glm::dot( normal, points[a] ) };
    }

    MKT_NODISCARD static auto Distance( const HullFace &face, const float3 &point ) -> f32 {
        return glm::dot( face.mNormal, point ) - face.mOffset;
    }

    /** Four points spanning a volume: the extremes along X, then the farthest from their line,
     * then the farthest from their plane. @return False when the points are flat.
     */
    static auto FindTetrahedron( eastl::span<const float3> points, const f32 tolerance, eastl::array<u32, 4> &result ) -> bool {
        u32 low{}, high{};

        for ( u32 index{}; index < points.size(); ++index ) {
            low = points[index].x < points[low].x ? index : low;
            high = points[index].x > points[high].x ? index : high;
        }

        if ( glm::distance( points[low], points[high] ) <= tolerance ) {
            return false;
        }

        const auto axis{ glm::normalize( points[high] - points[low] ) };
        u32 third{};
        f32 best{};

        for ( u32 index{}; index < points.size(); ++index ) {
            const auto offset{ points[index] - points[low] };
            const auto distance{ glm::length( offset - axis * glm::dot( offset, axis ) ) };

            if ( distance > best ) {
                best = distance;
                third = index;
            }
        }

        if ( best <= tolerance ) {
            return false;
        }

        const auto normal{ glm::normalize( glm::cross( points[high] - points[low], points[third] - points[low] ) ) };
        u32 fourth{};
        best = 0.0f;

        for ( u32 index{}; index < points.size(); ++index ) {
            const auto distance{ glm::abs( glm::dot( normal, points[index] - points[low] ) ) };

            if ( distance > best ) {
                best = distance;
                fourth = index;
            }
        }

        if ( best <= tolerance ) {
            return false;
        }

        result = { low, high, third, fourth };
        return true;
    }

    auto BuildConvexHullPlanes( eastl::span<const float3> points, const u32 maxVertices, const f32 tolerance ) -> eastl::vector<float4> {
        eastl::array<u32, 4> tetrahedron{};

        if ( points.size() < kMinimumHullVertices || maxVertices < kMinimumHullVertices || !FindTetrahedron( points, tolerance, tetrahedron ) ) {
            return {};
        }

        // The tetrahedron's faces, wound so their normals point away from its centroid.
        const auto centroid{ ( points[tetrahedron[0]] + points[tetrahedron[1]] + points[tetrahedron[2]] + points[tetrahedron[3]] ) * 0.25f };
        eastl::vector<HullFace> faces{};

        for ( const auto &[a, b, c]: { eastl::array{ 0, 1, 2 }, eastl::array{ 0, 3, 1 }, eastl::array{ 0, 2, 3 }, eastl::array{ 1, 3, 2 } } ) {
            auto face{ MakeFace( points, tetrahedron[a], tetrahedron[b], tetrahedron[c] ) };

            if ( Distance( face, centroid ) > 0.0f ) {
                face = MakeFace( points, tetrahedron[a], tetrahedron[c], tetrahedron[b] );
            }

            faces.push_back( face );
        }

        for ( u32 vertices{ kMinimumHullVertices }; vertices < maxVertices; ++vertices ) {
            // The point farthest outside any face.
            u32 apex{};
            f32 farthest{ tolerance };

            for ( u32 index{}; index < points.size(); ++index ) {
                for ( const auto &face: faces ) {
                    if ( const auto distance{ Distance( face, points[index] ) }; distance > farthest ) {
                        farthest = distance;
                        apex = index;
                    }
                }
            }

            if ( farthest <= tolerance ) {
                break;
            }

            // The faces the apex sees are replaced by a cone from the apex to their horizon: the
            // directed edges whose reverse belongs to no visible face.
            eastl::vector<eastl::array<u32, 2>> edges{};
            eastl::vector<HullFace> kept{};

            for ( const auto &face: faces ) {
                if ( Distance( face, points[apex] ) > tolerance ) {
                    for ( u32 corner{}; corner < 3; ++corner ) {
                        edges.push_back( { face.mVertices[corner], face.mVertices[( corner + 1 ) % 3] } );
                    }
                }
                else {
                    kept.push_back( face );
                }
            }

            for ( const auto &edge: edges ) {
                const bool shared{ eastl::any_of( edges.begin(), edges.end(), [&]( const auto &other ) {
                    return other[0] == edge[1] && other[1] == edge[0];
                } ) };

                if ( !shared ) {
                    kept.push_back( MakeFace( points, edge[0], edge[1], apex ) );
                }
            }

            faces = eastl::move( kept );
        }

        // One plane per set of coplanar faces.
        eastl::vector<float4> planes{};

        for ( const auto &face: faces ) {
            if ( glm::length2( face.mNormal ) == 0.0f ) {
                continue;
            }

            const bool known{ eastl::any_of( planes.begin(), planes.end(), [&]( const float4 &plane ) {
                return glm::dot( float3{ plane }, face.mNormal ) > kCoplanarNormalDot && glm::abs( plane.w - face.mOffset ) <= tolerance;
            } ) };

            if ( !known ) {
                planes.push_back( float4{ face.mNormal, face.mOffset } );
            }
        }

        return planes;
    }
}// namespace mikoto::math
