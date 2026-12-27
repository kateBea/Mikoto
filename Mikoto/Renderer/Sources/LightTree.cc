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


#include <algorithm>
#include <cmath>
#include <limits>

#include <glm/glm.hpp>
#include <taskflow/taskflow.hpp>

#include <Renderer/RayTracing/LightTree.hh>

#include <Threading/TaskService.hh>

namespace mikoto::renderer {
    using namespace core;

    static constexpr f32 kPi{ 3.14159265358979323846f };

    // PBRT splits each node over this many buckets per axis ( BVHLightSampler::buildBVH ).
    static constexpr u32 kSplitBuckets{ 12 };

    // CompactLightBounds quantization: 15-bit cone cosines, 16-bit bounds and direction coordinates.
    static constexpr f32 kCosineQuantization{ 32767.0f };
    static constexpr f32 kBoundsQuantization{ 65535.0f };
    static constexpr f32 kOctahedralQuantization{ 65535.0f };
    static constexpr u32 kCosineEShift{ 15 };
    static constexpr u32 kTwoSidedShift{ 30 };
    static constexpr u32 kHighHalfShift{ 16 };

    // Fewer aren't worth a task of their own.
    static constexpr usize kLightsPerTask{ 2048 };

    // Of the lights' power: directions that cancel out more than this have no axis.
    static constexpr f32 kShortestAxis{ 1e-3f };

    // DirectionCone ( 3.8.4 ): an empty cone has cos theta = infinity, the whole sphere -1.
    struct DirectionCone {
        float3 mDirection{ 0.0f, 0.0f, 1.0f };
        f32 mCosTheta{ std::numeric_limits<f32>::infinity() };

        MKT_NODISCARD auto IsEmpty() const -> bool { return std::isinf( mCosTheta ); }
    };

    static constexpr DirectionCone kEntireSphere{ .mDirection = float3{ 0.0f, 0.0f, 1.0f }, .mCosTheta = -1.0f };

    MKT_NODISCARD static auto SafeAcos( f32 value ) -> f32 {
        return std::acos( glm::clamp( value, -1.0f, 1.0f ) );
    }

    // The angle between two unit vectors, accurate for nearly parallel ones ( 3.3.2 ).
    MKT_NODISCARD static auto AngleBetween( const float3 &a, const float3 &b ) -> f32 {
        if ( glm::dot( a, b ) < 0.0f ) {
            return kPi - 2.0f * std::asin( glm::clamp( glm::length( a + b ) * 0.5f, -1.0f, 1.0f ) );
        }

        return 2.0f * std::asin( glm::clamp( glm::length( b - a ) * 0.5f, -1.0f, 1.0f ) );
    }

    // Rodrigues' rotation of v by theta around the unit axis.
    MKT_NODISCARD static auto Rotate( f32 theta, const float3 &axis, const float3 &v ) -> float3 {
        const f32 cosTheta{ std::cos( theta ) };
        const f32 sinTheta{ std::sin( theta ) };
        return v * cosTheta + glm::cross( axis, v ) * sinTheta + axis * glm::dot( axis, v ) * ( 1.0f - cosTheta );
    }

    /** The smallest cone holding two cones ( 3.8.4 ): if neither contains the other, its spread is
     *  theta_o = ( theta_a + theta_d + theta_b ) / 2, rotated from a towards b by theta_o - theta_a. */
    MKT_NODISCARD static auto UnionCones( const DirectionCone &a, const DirectionCone &b ) -> DirectionCone {
        if ( a.IsEmpty() ) {
            return b;
        }

        if ( b.IsEmpty() ) {
            return a;
        }

        const f32 thetaA{ SafeAcos( a.mCosTheta ) };
        const f32 thetaB{ SafeAcos( b.mCosTheta ) };
        const f32 thetaD{ AngleBetween( a.mDirection, b.mDirection ) };

        if ( glm::min( thetaD + thetaB, kPi ) <= thetaA ) {
            return a;
        }

        if ( glm::min( thetaD + thetaA, kPi ) <= thetaB ) {
            return b;
        }

        const f32 thetaO{ ( thetaA + thetaD + thetaB ) * 0.5f };

        if ( thetaO >= kPi ) {
            return kEntireSphere;
        }

        const float3 axis{ glm::cross( a.mDirection, b.mDirection ) };

        if ( glm::dot( axis, axis ) == 0.0f ) {
            return kEntireSphere;
        }

        return DirectionCone{ .mDirection = Rotate( thetaO - thetaA, glm::normalize( axis ), a.mDirection ), .mCosTheta = std::cos( thetaO ) };
    }

    // LightBounds union ( 12.6.1 ): powers add, the emission cones merge, theta_e takes the wider.
    MKT_NODISCARD static auto Union( const LightBounds &a, const LightBounds &b ) -> LightBounds {
        if ( a.mPhi == 0.0f ) {
            return b;
        }

        if ( b.mPhi == 0.0f ) {
            return a;
        }

        const auto cone{ UnionCones( DirectionCone{ a.mDirection, a.mCosThetaO }, DirectionCone{ b.mDirection, b.mCosThetaO } ) };

        return LightBounds{
            .mMinimum = glm::min( a.mMinimum, b.mMinimum ),
            .mMaximum = glm::max( a.mMaximum, b.mMaximum ),
            .mPhi = a.mPhi + b.mPhi,
            .mDirection = cone.mDirection,
            .mCosThetaO = cone.mCosTheta,
            .mCosThetaE = glm::min( a.mCosThetaE, b.mCosThetaE ),
            .mTwoSided = a.mTwoSided || b.mTwoSided,
        };
    }

    /**
     * The bounds of many lights, without a turn of the cone for each: their cone's axis is the mean of their directions,
     * weighted by power, and as wide as the farthest of them needs. All are added first, and enclosed afterwards.
     */
    struct LightBoundsBuilder {
        LightBounds mBounds{ .mDirection = float3{ 0.0f } };

        auto Add( const LightBounds &light ) -> void {
            const bool isFirst{ mBounds.mPhi == 0.0f };
            mBounds.mMinimum = isFirst ? light.mMinimum : glm::min( mBounds.mMinimum, light.mMinimum );
            mBounds.mMaximum = isFirst ? light.mMaximum : glm::max( mBounds.mMaximum, light.mMaximum );
            mBounds.mCosThetaE = isFirst ? light.mCosThetaE : glm::min( mBounds.mCosThetaE, light.mCosThetaE );
            mBounds.mTwoSided |= light.mTwoSided;
            mBounds.mDirection += light.mDirection * light.mPhi;
            mBounds.mPhi += light.mPhi;
        }

        auto FinishAxis() -> void {
            const f32 length{ glm::length( mBounds.mDirection ) };
            const bool hasAxis{ length > mBounds.mPhi * kShortestAxis };
            mBounds.mDirection = hasAxis ? mBounds.mDirection / length : kEntireSphere.mDirection;
            mBounds.mCosThetaO = hasAxis ? 1.0f : kEntireSphere.mCosTheta;
        }

        // cos( a + b ), of the angle to the light's axis and the light's own cone; from pi on it is the whole sphere.
        auto Enclose( const LightBounds &light ) -> void {
            const f32 cosA{ glm::clamp( glm::dot( mBounds.mDirection, light.mDirection ), -1.0f, 1.0f ) };
            const f32 cosB{ light.mCosThetaO };

            if ( cosB >= 1.0f ) {
                mBounds.mCosThetaO = glm::min( mBounds.mCosThetaO, cosA );
                return;
            }

            const f32 sines{ std::sqrt( glm::max( 0.0f, 1.0f - cosA * cosA ) ) * std::sqrt( glm::max( 0.0f, 1.0f - cosB * cosB ) ) };
            mBounds.mCosThetaO = glm::min( mBounds.mCosThetaO, cosA <= -cosB ? kEntireSphere.mCosTheta : cosA * cosB - sines );
        }
    };

    MKT_NODISCARD static auto SurfaceArea( const LightBounds &bounds ) -> f32 {
        const float3 diagonal{ bounds.mMaximum - bounds.mMinimum };
        return 2.0f * ( diagonal.x * diagonal.y + diagonal.y * diagonal.z + diagonal.z * diagonal.x );
    }

    /** The surface area orientation heuristic of a candidate child ( 12.6.3, EvaluateCost ):
     *
     *    M_omega = 2 pi ( 1 - cos theta_o ) + pi / 2 ( 2 theta_w sin theta_o - cos( theta_o - 2 theta_w )
     *              - 2 theta_o sin theta_o + cos theta_o ),   theta_w = min( theta_o + theta_e, pi )
     *    cost    = phi M_omega K_r area,   K_r = longest extent / extent along the split axis
     *
     *  M_omega measures the solid angle the cones can light; K_r favours splitting long boxes. */
    MKT_NODISCARD static auto EvaluateCost( const LightBounds &bounds, const float3 &nodeDiagonal, u32 axis ) -> f32 {
        const f32 thetaO{ SafeAcos( bounds.mCosThetaO ) };
        const f32 thetaE{ SafeAcos( bounds.mCosThetaE ) };
        const f32 thetaW{ glm::min( thetaO + thetaE, kPi ) };
        const f32 sinThetaO{ std::sqrt( glm::max( 0.0f, 1.0f - bounds.mCosThetaO * bounds.mCosThetaO ) ) };
        const f32 omega{ 2.0f * kPi * ( 1.0f - bounds.mCosThetaO ) +
            kPi * 0.5f * ( 2.0f * thetaW * sinThetaO - std::cos( thetaO - 2.0f * thetaW ) - 2.0f * thetaO * sinThetaO + bounds.mCosThetaO ) };
        const f32 longest{ glm::max( nodeDiagonal.x, glm::max( nodeDiagonal.y, nodeDiagonal.z ) ) };
        const f32 kr{ longest / nodeDiagonal[axis] };
        return bounds.mPhi * omega * kr * SurfaceArea( bounds );
    }

    // Octahedral unit vector, 16 bits per coordinate ( 3.8.3, OctahedralVector ).
    MKT_NODISCARD static auto EncodeOctahedral( float3 direction ) -> u32 {
        const auto encode{ []( f32 value ) -> u32 {
            return static_cast<u32>( std::round( glm::clamp( ( value + 1.0f ) * 0.5f, 0.0f, 1.0f ) * kOctahedralQuantization ) );
        } };
        const auto sign{ []( f32 value ) -> f32 { return std::copysign( 1.0f, value ); } };

        direction /= glm::abs( direction.x ) + glm::abs( direction.y ) + glm::abs( direction.z );
        u32 x{};
        u32 y{};

        if ( direction.z >= 0.0f ) {
            x = encode( direction.x );
            y = encode( direction.y );
        }
        else {
            x = encode( ( 1.0f - glm::abs( direction.y ) ) * sign( direction.x ) );
            y = encode( ( 1.0f - glm::abs( direction.x ) ) * sign( direction.y ) );
        }

        return x | ( y << kHighHalfShift );
    }

    // CompactLightBounds ( 12.6.3 ): cosines round down and bounds outwards, so the compact bounds
    // still contain the light.
    MKT_NODISCARD static auto Compact( const LightBounds &bounds, const LightTreeHeader &tree, u32 childOrLight ) -> LightTreeNode {
        const auto cosine{ []( f32 value ) -> u32 {
            return static_cast<u32>( std::floor( kCosineQuantization * ( glm::clamp( value, -1.0f, 1.0f ) + 1.0f ) * 0.5f ) );
        } };
        const auto quantize{ []( f32 value, f32 minimum, f32 maximum ) -> f32 {
            return minimum == maximum ? 0.0f : kBoundsQuantization * glm::clamp( ( value - minimum ) / ( maximum - minimum ), 0.0f, 1.0f );
        } };

        LightTreeNode node{
            .mPhi = bounds.mPhi,
            .mChildOrLight = childOrLight,
            .mDirection = EncodeOctahedral( bounds.mDirection ),
            .mCosines = cosine( bounds.mCosThetaO ) | ( cosine( bounds.mCosThetaE ) << kCosineEShift ) | ( bounds.mTwoSided ? 1u << kTwoSidedShift : 0u ),
        };

        for ( u32 axis{}; axis < 3; ++axis ) {
            const auto low{ static_cast<u32>( std::floor( quantize( bounds.mMinimum[axis], tree.mMinimum[axis], tree.mMaximum[axis] ) ) ) };
            const auto high{ static_cast<u32>( std::ceil( quantize( bounds.mMaximum[axis], tree.mMinimum[axis], tree.mMaximum[axis] ) ) ) };
            node.mBounds[axis] = low | ( high << kHighHalfShift );
        }

        return node;
    }

    MKT_NODISCARD static auto CeilLog2( usize count ) -> u32 {
        u32 bits{};

        while ( ( usize{ 1 } << bits ) < count ) {
            ++bits;
        }

        return bits;
    }

    struct LightTreeBuilder {
        eastl::span<const LightBounds> mLights{};
        eastl::span<const u32> mPayloads{};
        eastl::vector<u32> mOrder{};
        LightTree mTree{};

        // PBRT's buildBVH: split by the cheapest of kSplitBuckets - 1 planes per axis, or at the
        // median when no split helps or the bit trail would overflow.
        MKT_NODISCARD auto Split( usize start, usize end, u32 depth ) -> usize {
            float3 centroidMinimum{ std::numeric_limits<f32>::max() };
            float3 centroidMaximum{ std::numeric_limits<f32>::lowest() };
            float3 minimum{ centroidMinimum };
            float3 maximum{ centroidMaximum };

            for ( usize i{ start }; i < end; ++i ) {
                const auto &light{ mLights[mOrder[i]] };
                const float3 centroid{ ( light.mMinimum + light.mMaximum ) * 0.5f };
                minimum = glm::min( minimum, light.mMinimum );
                maximum = glm::max( maximum, light.mMaximum );
                centroidMinimum = glm::min( centroidMinimum, centroid );
                centroidMaximum = glm::max( centroidMaximum, centroid );
            }

            const float3 diagonal{ maximum - minimum };
            const float3 extent{ centroidMaximum - centroidMinimum };
            const float3 scale{ glm::mix( float3{ kSplitBuckets } / extent, float3{ 0.0f }, glm::equal( extent, float3{ 0.0f } ) ) };

            const auto bucketsOf{ [&]( const LightBounds &light ) -> uint3 {
                const float3 centroid{ ( light.mMinimum + light.mMaximum ) * 0.5f };
                return glm::min( uint3{ ( centroid - centroidMinimum ) * scale }, uint3{ kSplitBuckets - 1 } );
            } };

            LightBoundsBuilder buckets[3][kSplitBuckets]{};

            for ( usize i{ start }; i < end; ++i ) {
                const auto &light{ mLights[mOrder[i]] };
                const auto bucket{ bucketsOf( light ) };

                for ( i32 axis{}; axis < 3; ++axis ) {
                    buckets[axis][bucket[axis]].Add( light );
                }
            }

            for ( auto &row: buckets ) {
                for ( auto &bucket: row ) {
                    bucket.FinishAxis();
                }
            }

            for ( usize i{ start }; i < end; ++i ) {
                const auto &light{ mLights[mOrder[i]] };
                const auto bucket{ bucketsOf( light ) };

                for ( i32 axis{}; axis < 3; ++axis ) {
                    buckets[axis][bucket[axis]].Enclose( light );
                }
            }

            f32 minimumCost{ std::numeric_limits<f32>::infinity() };
            u32 splitBucket{};
            i32 splitAxis{ -1 };

            for ( i32 axis{}; axis < 3; ++axis ) {
                if ( extent[axis] == 0.0f ) {
                    continue;
                }

                const auto &row{ buckets[axis] };

                // All that lies above each plane, from the top down.
                LightBounds above[kSplitBuckets]{};

                for ( u32 plane{ kSplitBuckets - 1 }; plane > 0; --plane ) {
                    above[plane - 1] = Union( above[plane], row[plane].mBounds );
                }

                LightBounds below{ row[0].mBounds };

                // PBRT considers the planes after buckets 1 .. kSplitBuckets - 2.
                for ( u32 plane{ 1 }; plane + 1 < kSplitBuckets; ++plane ) {
                    // Behind an empty bucket the split is the one before.
                    if ( plane > 1 && row[plane].mBounds.mPhi == 0.0f ) {
                        continue;
                    }

                    below = Union( below, row[plane].mBounds );

                    const f32 cost{ EvaluateCost( below, diagonal, as<u32>( axis ) ) + EvaluateCost( above[plane], diagonal, as<u32>( axis ) ) };

                    if ( cost > 0.0f && cost < minimumCost ) {
                        minimumCost = cost;
                        splitBucket = plane;
                        splitAxis = axis;
                    }
                }
            }

            usize middle{ ( start + end ) / 2 };
            const bool fitsTrail{ depth + CeilLog2( end - start ) < kMaxLightTreeDepth };

            if ( splitAxis >= 0 && fitsTrail ) {
                const auto *pivot{ std::partition( mOrder.data() + start, mOrder.data() + end, [&]( u32 index ) {
                    return bucketsOf( mLights[index] )[splitAxis] <= splitBucket;
                } ) };
                middle = static_cast<usize>( pivot - mOrder.data() );

                if ( middle == start || middle == end ) {
                    middle = ( start + end ) / 2;
                }
            }

            return middle;
        }

        // A subtree of n lights has 2n - 1 nodes, in one piece from its root on: so subtrees can be built at once.
        auto Build( u32 node, usize start, usize end, u32 bitTrail, u32 depth, tf::Subflow *tasks ) -> LightBounds {
            if ( end - start == 1 ) {
                const u32 light{ mOrder[start] };
                mTree.mNodes[node] = Compact( mLights[light], mTree.mHeader, kLightTreeLeafBit | mPayloads[light] );
                mTree.mBitTrails[light] = bitTrail;
                return mLights[light];
            }

            // Two lights go apart either way.
            const usize middle{ end - start > 2 ? Split( start, end, depth ) : start + 1 };

            // The first child follows its parent; the node stores the second child's index.
            const u32 firstNode{ node + 1 };
            const u32 secondNode{ node + static_cast<u32>( 2 * ( middle - start ) ) };
            const u32 secondTrail{ bitTrail | ( 1u << depth ) };
            LightBounds first{};
            LightBounds second{};

            if ( tasks && end - start > kLightsPerTask ) {
                tasks->emplace( [&]( tf::Subflow &inner ) { first = Build( firstNode, start, middle, bitTrail, depth + 1, &inner ); } );
                tasks->emplace( [&]( tf::Subflow &inner ) { second = Build( secondNode, middle, end, secondTrail, depth + 1, &inner ); } );
                tasks->join();
            }
            else {
                first = Build( firstNode, start, middle, bitTrail, depth + 1, nullptr );
                second = Build( secondNode, middle, end, secondTrail, depth + 1, nullptr );
            }

            const auto merged{ Union( first, second ) };
            mTree.mNodes[node] = Compact( merged, mTree.mHeader, secondNode );
            return merged;
        }
    };

    auto BuildLightTree( eastl::span<const LightBounds> lights, eastl::span<const u32> payloads ) -> LightTree {
        LightTreeBuilder builder{ .mLights = lights, .mPayloads = payloads };
        builder.mTree.mBitTrails.resize( lights.size(), 0u );

        LightBounds all{};

        for ( u32 light{}; light < lights.size(); ++light ) {
            if ( lights[light].mPhi > 0.0f ) {
                builder.mOrder.push_back( light );
                all = Union( all, lights[light] );
            }
        }

        if ( builder.mOrder.empty() ) {
            return {};
        }

        builder.mTree.mHeader.mMinimum = all.mMinimum;
        builder.mTree.mHeader.mMaximum = all.mMaximum;
        builder.mTree.mNodes.resize( builder.mOrder.size() * 2 - 1 );
        builder.mTree.mHeader.mNodeCount = static_cast<u32>( builder.mTree.mNodes.size() );

        const auto build{ [&]( tf::Subflow *tasks ) {
            builder.Build( 0u, 0, builder.mOrder.size(), 0u, 0u, tasks );
        } };

        if ( auto *service{ threading::TaskService::GetPtr() }; service && service->IsInitialized() && builder.mOrder.size() > kLightsPerTask ) {
            tf::Taskflow flow{ "Light tree" };
            flow.emplace( [&]( tf::Subflow &tasks ) { build( &tasks ); } );
            service->ExecuteTaskGraph( flow, true );
        }
        else {
            build( nullptr );
        }

        return eastl::move( builder.mTree );
    }

}// namespace mikoto::renderer
