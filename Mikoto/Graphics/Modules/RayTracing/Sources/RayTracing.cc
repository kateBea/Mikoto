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
#include <exception>
#include <limits>
#include <mutex>

#include <glm/glm.hpp>

#include <taskflow/taskflow.hpp>

#include <EASTL/hash_map.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Assets/ImageProcessing.hh>
#include <Assets/TextureCook.hh>

#include <Core/Profiler.hh>

#include <Graphics/Modules/RayTracing/RayTracing.hh>

#include <Logging/Logger.hh>

#include <Math/Math.hh>

#include <Memory/HeapAllocator.hh>

#include <Threading/TaskService.hh>

namespace mikoto::graphics {

    using namespace core;
    using namespace mikoto::core;

    // =================================================
    // A tree of lights
    // =================================================

    static constexpr f32 kPi{ 3.14159265358979323846f };

    // PBRT splits each node over this many buckets per axis ( BVHLightSampler::buildBVH ).
    static constexpr u32 kSplitBuckets{ 12 };

    // CompactLightBounds quantization: 15-bit cone cosines, 16-bit bounds and direction coordinates.
    static constexpr f32 kCosineQuantization{ 32767.0f };
    static constexpr f32 kBoundsQuantization{ 65535.0f };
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
            .mDirection = math::EncodeOctahedral( bounds.mDirection ),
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

    // =================================================
    // Opacity of triangles
    // =================================================

    // A micro-triangle spans about this many texels across: finer only adds bits.
    static constexpr f32 kMicroTriangleTexels{ 8.0f };
    static constexpr u32 kMaxSubdivisionLevel{ 9 };

    // Texels added around a micro-triangle's box: one for the bilinear footprint, more for the
    // coarser mips that ray cones sample at a distance.
    static constexpr f32 kTexelMargin{ 2.0f };

    // A box with more texels than this is not searched; its micro-triangle stays opaque.
    static constexpr usize kMaxTexelsPerQuery{ 16384 };

    // Each micromap's states start on a 4-byte boundary.
    static constexpr usize kStateAlignment{ 4 };
    static constexpr u32 kBitsPerByte{ 8 };

    // The RGBA channel that carries alpha.
    static constexpr u32 kAlphaChannel{ 3 };
    static constexpr u32 kAlphaChannels{ 4 };
    static constexpr f32 kByteScale{ 1.0f / 255.0f };

    // ---------------------------------------------------------------------------------------------
    // Micro-triangle order
    // ---------------------------------------------------------------------------------------------
    // The bird curve: micro-triangle i of a level-L triangle as three barycentric corners ( u, v ),
    // the reference mapping of the Vulkan specification's micromap appendix ( also OptiX 7.6 ).

    static auto ExtractEvenBits( u32 x ) -> u32 {
        x &= 0x55555555u;
        x = ( x | ( x >> 1 ) ) & 0x33333333u;
        x = ( x | ( x >> 2 ) ) & 0x0f0f0f0fu;
        x = ( x | ( x >> 4 ) ) & 0x00ff00ffu;
        x = ( x | ( x >> 8 ) ) & 0x0000ffffu;
        return x;
    }

    // Exclusive prefix XOR.
    static auto PrefixEor( u32 x ) -> u32 {
        x ^= x >> 1;
        x ^= x >> 2;
        x ^= x >> 4;
        x ^= x >> 8;
        return x;
    }

    // Distance along the curve to discrete barycentrics.
    static auto IndexToDiscreteBarycentrics( const u32 index, u32 &u, u32 &v, u32 &w ) -> void {
        const u32 b0{ ExtractEvenBits( index ) };
        const u32 b1{ ExtractEvenBits( index >> 1 ) };
        const u32 fx{ PrefixEor( b0 ) };
        const u32 fy{ PrefixEor( b0 & ~b1 ) };
        const u32 t{ fy ^ b1 };

        u = ( fx & ~t ) | ( b0 & ~t ) | ( ~b0 & ~fx & t );
        v = fy ^ b0;
        w = ( ~fx & ~t ) | ( b0 & ~t ) | ( ~b0 & fx & t );
    }

    // The micro-triangle's three corners in the triangle's ( u, v ) barycentrics.
    static auto GetMicroTriangle( const u32 index, const u32 level ) -> eastl::array<float2, 3> {
        if ( level == 0 ) {
            return { float2{ 0.0f, 0.0f }, float2{ 1.0f, 0.0f }, float2{ 0.0f, 1.0f } };
        }

        u32 iu{};
        u32 iv{};
        u32 iw{};
        IndexToDiscreteBarycentrics( index, iu, iv, iw );

        const u32 mask{ ( 1u << level ) - 1u };
        iu &= mask;
        iv &= mask;
        iw &= mask;

        // Upright micro-triangles have an odd coordinate sum; the others point the other way.
        const bool upright{ ( ( iu ^ iv ^ iw ) & 1u ) != 0 };

        if ( !upright ) {
            ++iu;
            ++iv;
        }

        const f32 scale{ std::ldexp( 1.0f, -as<i32>( level ) ) };
        const f32 step{ upright ? scale : -scale };
        const float2 corner{ as<f32>( iu ) * scale, as<f32>( iv ) * scale };

        return { corner, corner + float2{ step, 0.0f }, corner + float2{ 0.0f, step } };
    }

    // ---------------------------------------------------------------------------------------------
    // Coverage bounds
    // ---------------------------------------------------------------------------------------------

    // The image's alpha, with the largest per row and per column, for boxes wider than the image.
    struct AlphaImage {
        u32 mWidth{};
        u32 mHeight{};
        eastl::vector<f32> mAlpha{};
        eastl::vector<f32> mRowMaximum{};
        eastl::vector<f32> mColumnMaximum{};
        f32 mMaximum{};
    };

    static auto ReadAlpha( const asset::Image &image ) -> eastl::optional<AlphaImage> {
        const bool bytes{ image.mFormat == asset::ImageFormat::eRGBA8_UINT };
        const bool floats{ image.mFormat == asset::ImageFormat::eRGBA32_FLOAT };

        if ( ( !bytes && !floats ) || image.mChannels != kAlphaChannels || !image.mBufferSpan || !image.mWidth || !image.mHeight ) {
            return eastl::nullopt;
        }

        AlphaImage result{ .mWidth = image.mWidth, .mHeight = image.mHeight };
        const usize count{ usize{ image.mWidth } * image.mHeight };
        result.mAlpha.resize( count );
        result.mRowMaximum.assign( image.mHeight, 0.0f );
        result.mColumnMaximum.assign( image.mWidth, 0.0f );

        const void *data{ image.mBufferSpan->GetData() };

        for ( usize texel{}; texel < count; ++texel ) {
            const f32 alpha{ bytes ? static_cast<const ubyte *>( data )[texel * kAlphaChannels + kAlphaChannel] * kByteScale
                                   : static_cast<const f32 *>( data )[texel * kAlphaChannels + kAlphaChannel] };
            const u32 x{ as<u32>( texel % image.mWidth ) };
            const u32 y{ as<u32>( texel / image.mWidth ) };
            result.mAlpha[texel] = alpha;
            result.mRowMaximum[y] = glm::max( result.mRowMaximum[y], alpha );
            result.mColumnMaximum[x] = glm::max( result.mColumnMaximum[x], alpha );
            result.mMaximum = glm::max( result.mMaximum, alpha );
        }

        return result;
    }

    // Repeat addressing, as the path tracer's material sampler.
    static auto Wrap( const i64 coordinate, const u32 size ) -> u32 {
        const i64 wrapped{ coordinate % i64{ size } };
        return as<u32>( wrapped < 0 ? wrapped + size : wrapped );
    }

    // The largest alpha any lookup inside a texel-space box could read; empty when the box is too
    // large to search, which keeps the micro-triangle opaque.
    static auto GetMaximumAlpha( const AlphaImage &image, const float2 minimum, const float2 maximum ) -> eastl::optional<f32> {
        // Bilinear lookups read the texels around the point less half a texel, plus the margin.
        const i64 x0{ as<i64>( std::floor( minimum.x - 0.5f - kTexelMargin ) ) };
        const i64 y0{ as<i64>( std::floor( minimum.y - 0.5f - kTexelMargin ) ) };
        const i64 x1{ as<i64>( std::floor( maximum.x - 0.5f + kTexelMargin ) ) + 1 };
        const i64 y1{ as<i64>( std::floor( maximum.y - 0.5f + kTexelMargin ) ) + 1 };
        const bool allColumns{ x1 - x0 + 1 >= i64{ image.mWidth } };
        const bool allRows{ y1 - y0 + 1 >= i64{ image.mHeight } };

        if ( allColumns && allRows ) {
            return image.mMaximum;
        }

        f32 largest{};

        if ( allColumns ) {
            for ( i64 y{ y0 }; y <= y1; ++y ) {
                largest = glm::max( largest, image.mRowMaximum[Wrap( y, image.mHeight )] );
            }

            return largest;
        }

        if ( allRows ) {
            for ( i64 x{ x0 }; x <= x1; ++x ) {
                largest = glm::max( largest, image.mColumnMaximum[Wrap( x, image.mWidth )] );
            }

            return largest;
        }

        if ( as<usize>( ( x1 - x0 + 1 ) * ( y1 - y0 + 1 ) ) > kMaxTexelsPerQuery ) {
            return eastl::nullopt;
        }

        for ( i64 y{ y0 }; y <= y1; ++y ) {
            const usize row{ usize{ Wrap( y, image.mHeight ) } * image.mWidth };

            for ( i64 x{ x0 }; x <= x1; ++x ) {
                largest = glm::max( largest, image.mAlpha[row + Wrap( x, image.mWidth )] );
            }
        }

        return largest;
    }

    // Whether a coverage bound means every hit there is rejected.
    static auto IsRejected( const OpacityMicromapInputs &inputs, const f32 coverage ) -> bool {
        return inputs.mBlend ? coverage <= 0.0f : coverage < inputs.mCutoff;
    }

    // The base colour's lookup coordinate, as the shader forms it: the material's UV transform,
    // then the role's texture transform rows ( KHR_texture_transform ).
    static auto TransformUv( const OpacityMicromapInputs &inputs, const float2 uv ) -> float2 {
        const float2 material{ uv * float2{ inputs.mUvTransform.x, inputs.mUvTransform.y } + float2{ inputs.mUvTransform.z, inputs.mUvTransform.w } };
        const auto &rows{ inputs.mTextureTransform };

        return float2{ rows[0].x * material.x + rows[0].y * material.y + rows[0].z, rows[1].x * material.x + rows[1].y * material.y + rows[1].z };
    }

    // ---------------------------------------------------------------------------------------------
    // Baking
    // ---------------------------------------------------------------------------------------------

    auto BakeOpacityMicromap( const OpacityMicromapInputs &inputs ) -> eastl::optional<rhi::OpacityMicromapCreateDescription> {
        eastl::optional<AlphaImage> image{};

        if ( inputs.mImage ) {
            image = ReadAlpha( *inputs.mImage );

            if ( !image ) {
                return eastl::nullopt;
            }
        }

        const float2 size{ image ? float2{ as<f32>( image->mWidth ), as<f32>( image->mHeight ) } : float2{ 1.0f } };
        const usize triangleCount{ inputs.mIndices.size() / 3 };

        rhi::OpacityMicromapCreateDescription result{ .mName = "Opacity Micromap" };
        result.mIndices.resize( triangleCount );

        // Identical micromaps ( repeated cards with the same UVs ) are stored once.
        eastl::hash_map<u64, i32> unique{};
        eastl::vector<ubyte> states{};
        bool anyTransparent{};

        for ( usize triangle{}; triangle < triangleCount; ++triangle ) {
            eastl::array<float2, 3> texels{};
            f32 vertexAlpha{};

            for ( u32 corner{}; corner < 3; ++corner ) {
                const u32 vertex{ inputs.mIndices[triangle * 3 + corner] };
                const float2 uv{ vertex < inputs.mUvs.size() ? inputs.mUvs[vertex] : float2{ 0.0f } };
                texels[corner] = TransformUv( inputs, uv ) * size;
                // Vertex alpha is linear over the triangle: its largest value is at a corner.
                vertexAlpha = glm::max( vertexAlpha, vertex < inputs.mColors.size() ? inputs.mColors[vertex].w : 1.0f );
            }

            const f32 scale{ inputs.mOpacity * vertexAlpha };
            const float2 minimum{ glm::min( texels[0], glm::min( texels[1], texels[2] ) ) };
            const float2 maximum{ glm::max( texels[0], glm::max( texels[1], texels[2] ) ) };

            // Untextured coverage is constant over the triangle.
            const auto whole{ image ? GetMaximumAlpha( *image, minimum, maximum ) : eastl::optional<f32>{ 1.0f } };

            if ( whole && IsRejected( inputs, *whole * scale ) ) {
                result.mIndices[triangle] = rhi::kOpacityMicromapFullyTransparent;
                anyTransparent = true;
                continue;
            }

            if ( !image ) {
                result.mIndices[triangle] = rhi::kOpacityMicromapFullyOpaque;
                continue;
            }

            const f32 extent{ glm::max( maximum.x - minimum.x, maximum.y - minimum.y ) };
            const u32 level{ extent > kMicroTriangleTexels
                                 ? glm::min( as<u32>( std::ceil( std::log2( extent / kMicroTriangleTexels ) ) ), kMaxSubdivisionLevel )
                                 : 0u };
            const u32 microTriangles{ 1u << ( 2 * level ) };
            const usize bytes{ ( ( microTriangles + kBitsPerByte - 1 ) / kBitsPerByte + kStateAlignment - 1 ) / kStateAlignment * kStateAlignment };

            states.assign( bytes, ubyte{ 0 } );
            bool transparent{};

            for ( u32 micro{}; micro < microTriangles; ++micro ) {
                const auto corners{ GetMicroTriangle( micro, level ) };
                float2 low{ std::numeric_limits<f32>::max() };
                float2 high{ std::numeric_limits<f32>::lowest() };

                for ( const auto &barycentric: corners ) {
                    const float2 texel{ texels[0] * ( 1.0f - barycentric.x - barycentric.y ) + texels[1] * barycentric.x + texels[2] * barycentric.y };
                    low = glm::min( low, texel );
                    high = glm::max( high, texel );
                }

                const auto alpha{ GetMaximumAlpha( *image, low, high ) };

                if ( alpha && IsRejected( inputs, *alpha * scale ) ) {
                    transparent = true;
                }
                else {
                    states[micro / kBitsPerByte] |= ubyte( 1u << ( micro % kBitsPerByte ) );
                }
            }

            if ( !transparent ) {
                result.mIndices[triangle] = rhi::kOpacityMicromapFullyOpaque;
                continue;
            }

            anyTransparent = true;

            // FNV-1a over the level and the states.
            u64 hash{ 1469598103934665603ull ^ level };

            for ( const auto byte: states ) {
                hash = ( hash ^ byte ) * 1099511628211ull;
            }

            const auto [slot, added]{ unique.try_emplace( hash, as<i32>( result.mMicromaps.size() ) ) };

            if ( added ) {
                result.mMicromaps.push_back( rhi::OpacityMicromapTriangle{
                    .mByteOffset = as<u32>( result.mStates.size() ),
                    .mSubdivisionLevel = as<u16>( level ),
                    .mFormat = rhi::OpacityMicromapFormat::eTwoState,
                } );
                result.mStates.insert( result.mStates.end(), states.begin(), states.end() );
            }

            result.mIndices[triangle] = slot->second;
        }

        if ( !anyTransparent ) {
            return eastl::nullopt;
        }

        return result;
    }

    // =================================================
    // Its making in the background
    // =================================================

    // Each holds a decoded image, so not one per worker.
    static constexpr u32 kMaximumJobs{ 4 };

    struct OpacityMicromapQueue::Batch {
        std::mutex mMutex{};
        eastl::vector<eastl::vector<OpacityMicromapRequest>> mGroups{};
        eastl::vector<OpacityMicromapResult> mResults{};
        u32 mRunningJobs{};

        /** The next image's surfaces, or none. */
        MKT_NODISCARD auto Take() -> eastl::vector<OpacityMicromapRequest>;

        auto Bake() -> void;
    };

    auto OpacityMicromapQueue::Batch::Take() -> eastl::vector<OpacityMicromapRequest> {
        const std::lock_guard lock{ mMutex };

        if ( mGroups.empty() ) {
            --mRunningJobs;
            return {};
        }

        auto group{ eastl::move( mGroups.back() ) };
        mGroups.pop_back();
        return group;
    }

    auto OpacityMicromapQueue::Batch::Bake() -> void {
        MKT_BEGIN_PROFILER();

        for ( auto group{ Take() }; !group.empty(); group = Take() ) {
            const auto &path{ group.front().mImagePath };
            asset::ImageHandle image{};
            bool isReadable{ true };

            try {
                if ( !path.IsEmpty() ) {
                    image = asset::DecompressImage( asset::ProcessImage2D( path ) );
                    isReadable = !image.IsEmpty();
                }
            } catch ( const std::exception &error ) {
                isReadable = false;
                MKT_CORE_LOGGER_WARN( "No opacity micromaps for '{}': {}", path.GetC_Str(), error.what() );
            }

            for ( auto &request: group ) {
                OpacityMicromapResult result{ .mKey = request.mKey };

                if ( isReadable ) {
                    request.mInputs.mUvs = request.mUvs;
                    request.mInputs.mColors = request.mColors;
                    request.mInputs.mIndices = request.mIndices;
                    request.mInputs.mImage = image.GetPtr();
                    result.mMicromap = BakeOpacityMicromap( request.mInputs );
                }

                const std::lock_guard lock{ mMutex };
                mResults.push_back( eastl::move( result ) );
            }
        }
    }

    auto OpacityMicromapQueue::Add( OpacityMicromapRequest request ) -> void {
        mAdded[request.mImagePath.GetC_Str()].push_back( eastl::move( request ) );
    }

    auto OpacityMicromapQueue::Submit() -> void {
        const memory::AllocationScope memoryOwner{ "Renderer/Ray tracing" };

        // One batch at a time; what comes meanwhile goes with the next.
        if ( mAdded.empty() || mRunning ) {
            return;
        }

        mRunning = eastl::make_shared<Batch>();

        for ( auto &[path, group]: mAdded ) {
            mRunning->mGroups.push_back( eastl::move( group ) );
        }

        mAdded.clear();
        mRunning->mRunningJobs = eastl::min( kMaximumJobs, static_cast<u32>( mRunning->mGroups.size() ) );

        const u32 jobs{ mRunning->mRunningJobs };

        for ( u32 job{}; job < jobs; ++job ) {
            threading::TaskService::Get()->ExecuteWorkerTask( [batch = mRunning]() -> void {
                batch->Bake();
            } );
        }
    }

    auto OpacityMicromapQueue::TakeResults() -> eastl::vector<OpacityMicromapResult> {
        if ( !mRunning ) {
            return {};
        }

        {
            const std::lock_guard lock{ mRunning->mMutex };

            if ( mRunning->mRunningJobs != 0 ) {
                return {};
            }
        }

        auto results{ eastl::move( mRunning->mResults ) };
        mRunning.reset();
        return results;
    }

}// namespace mikoto::graphics
