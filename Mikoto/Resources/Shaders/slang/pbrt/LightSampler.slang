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

// PBRT v4's BVHLightSampler ( 12.6.3 ): a bounding volume hierarchy over the bounded lights
// ( point and spot lights, emissive triangles ), traversed from the root by choosing each child in
// proportion to its importance at the receiving point. Infinite lights ( directional lights, the
// sky ) are chosen uniformly beside the tree:
//
//   P( infinite ) = n_infinite / ( n_infinite + 1 ),   P( tree ) = 1 - P( infinite )
//
// A node's importance ( 12.6.1, LightBounds::Importance ) bounds what its lights can deliver to p
// with normal n:
//
//   I = phi cos theta' / d^2  [ * cos theta'_i ]
//
// d is the distance to the bounds' centre ( at least half the diagonal ), theta' the smallest
// angle between the emission cone and the direction to p, widened by the angle the bounds
// subtend and limited by theta_e, and theta'_i the same for the receiver's normal. The pmf of a
// light is the product of the child probabilities along its path, which the CPU stores as a bit
// trail ( 1 = second child ).

#pragma once

#include "Sampling.slang"
#include "Scattering.slang"

// Mirrors LightTreeHeader ( Graphics/Modules/RayTracing/RayTracing.hh ).
struct LightTreeHeader {
    float3 mMinimum;
    uint mNodeCount;
    float3 mMaximum;
    uint mPadding;
};

// Mirrors LightTreeNode: PBRT's LightBVHNode with CompactLightBounds.
struct LightTreeNode {
    float mPhi;
    uint mChildOrLight;
    uint mDirection;  // octahedral, 16 bits per coordinate
    uint mCosines;    // cos theta_o ( bits 0-14 ), cos theta_e ( 15-29 ), two-sided ( 30 )
    uint3 mBounds;    // 16-bit minimum and maximum per axis within the header's bounds
    uint mPadding;
};

static const uint kLightTreeLeafBit = 1u << 31;
static const uint kLightTreeEmitterBit = 1u << 30;
static const uint kLightTreePayloadMask = kLightTreeEmitterBit - 1u;

// Quantization of CompactLightBounds and OctahedralVector ( 3.8.3 ).
static const float kCosineQuantization = 32767.0;
static const float kBoundsQuantization = 65535.0;
static const float kOctahedralQuantization = 65535.0;
static const uint kCosineMask = 0x7fffu;
static const uint kCosineEShift = 15;
static const uint kTwoSidedBit = 1u << 30;
static const uint kHalfMask = 0xffffu;
static const uint kHighHalfShift = 16;

// The traversal stops at this depth even on malformed data ( bit trails hold 32 levels ).
static const uint kMaxLightTreeDepth = 32;

struct LightBoundsSample {
    float3 mMinimum;
    float3 mMaximum;
    float mPhi;
    float3 mDirection;
    float mCosThetaO;
    float mCosThetaE;
    bool mTwoSided;
};

float3 DecodeOctahedral( uint packed ) {
    float3 v;
    v.x = -1.0 + 2.0 * float( packed & kHalfMask ) / kOctahedralQuantization;
    v.y = -1.0 + 2.0 * float( packed >> kHighHalfShift ) / kOctahedralQuantization;
    v.z = 1.0 - ( abs( v.x ) + abs( v.y ) );

    // The lower hemisphere is folded over the diagonals.
    if ( v.z < 0.0 ) {
        float x = v.x;
        v.x = ( 1.0 - abs( v.y ) ) * ( x >= 0.0 ? 1.0 : -1.0 );
        v.y = ( 1.0 - abs( x ) ) * ( v.y >= 0.0 ? 1.0 : -1.0 );
    }

    return normalize( v );
}

LightBoundsSample DecodeLightBounds( LightTreeNode node, LightTreeHeader tree ) {
    LightBoundsSample bounds;
    bounds.mPhi = node.mPhi;
    bounds.mDirection = DecodeOctahedral( node.mDirection );
    bounds.mCosThetaO = 2.0 * float( node.mCosines & kCosineMask ) / kCosineQuantization - 1.0;
    bounds.mCosThetaE = 2.0 * float( ( node.mCosines >> kCosineEShift ) & kCosineMask ) / kCosineQuantization - 1.0;
    bounds.mTwoSided = ( node.mCosines & kTwoSidedBit ) != 0;

    float3 low = float3( node.mBounds & kHalfMask ) / kBoundsQuantization;
    float3 high = float3( node.mBounds >> kHighHalfShift ) / kBoundsQuantization;
    bounds.mMinimum = lerp( tree.mMinimum, tree.mMaximum, low );
    bounds.mMaximum = lerp( tree.mMinimum, tree.mMaximum, high );
    return bounds;
}

// cos( a - b ) and sin( a - b ), clamped to 1 and 0 once a < b ( the angle cannot go below zero ).
float CosSubClamped( float sinA, float cosA, float sinB, float cosB ) {
    return cosA > cosB ? 1.0 : cosA * cosB + sinA * sinB;
}

float SinSubClamped( float sinA, float cosA, float sinB, float cosB ) {
    return cosA > cosB ? 0.0 : sinA * cosB - cosA * sinB;
}

float SafeSqrtOneMinus( float x ) {
    return sqrt( max( 0.0, 1.0 - x * x ) );
}

/** LightBounds::Importance ( 12.6.1 ) at p with normal n ( zero in media ). */
float LightImportance( LightBoundsSample bounds, float3 p, float3 n ) {
    float3 center = 0.5 * ( bounds.mMinimum + bounds.mMaximum );
    float3 diagonal = bounds.mMaximum - bounds.mMinimum;
    float3 toPoint = p - center;
    float d2 = max( dot( toPoint, toPoint ), 0.5 * length( diagonal ) );
    float distance = length( toPoint );
    float3 wi = distance > 0.0 ? toPoint / distance : bounds.mDirection;

    float cosThetaW = dot( bounds.mDirection, wi );
    cosThetaW = bounds.mTwoSided ? abs( cosThetaW ) : cosThetaW;
    float sinThetaW = SafeSqrtOneMinus( cosThetaW );

    // The cone of directions the bounds subtend from p ( BoundSubtendedDirections, 3.8.4 ):
    // the whole sphere from inside the bounding sphere.
    float radius = 0.5 * length( diagonal );
    float cosThetaB = dot( toPoint, toPoint ) < radius * radius ? -1.0 : sqrt( max( 0.0, 1.0 - radius * radius / dot( toPoint, toPoint ) ) );
    float sinThetaB = SafeSqrtOneMinus( cosThetaB );

    // theta' = max( 0, theta_w - theta_o - theta_b ).
    float sinThetaO = SafeSqrtOneMinus( bounds.mCosThetaO );
    float cosThetaX = CosSubClamped( sinThetaW, cosThetaW, sinThetaO, bounds.mCosThetaO );
    float sinThetaX = SinSubClamped( sinThetaW, cosThetaW, sinThetaO, bounds.mCosThetaO );
    float cosThetaP = CosSubClamped( sinThetaX, cosThetaX, sinThetaB, cosThetaB );

    if ( cosThetaP <= bounds.mCosThetaE ) {
        return 0.0;
    }

    float importance = bounds.mPhi * cosThetaP / d2;

    // The receiver's cosine, as generous as the bounds allow.
    if ( any( n != 0.0 ) ) {
        float cosThetaI = abs( dot( wi, n ) );
        float sinThetaI = SafeSqrtOneMinus( cosThetaI );
        importance *= CosSubClamped( sinThetaI, cosThetaI, sinThetaB, cosThetaB );
    }

    return max( importance, 0.0 );
}

LightTreeHeader LoadLightTreeHeader( uint offset ) {
    return LoadBufferValue<LightTreeHeader>( Parameters.mData, offset );
}

LightTreeNode LoadLightTreeNode( uint offset, uint index ) {
    return LoadBufferValue<LightTreeNode>( Parameters.mData, offset + sizeof( LightTreeHeader ) + index * sizeof( LightTreeNode ) );
}

float NodeImportance( uint offset, LightTreeHeader tree, uint index, float3 p, float3 n ) {
    return LightImportance( DecodeLightBounds( LoadLightTreeNode( offset, index ), tree ), p, n );
}

/** Descends the tree at `offset` from the root, choosing each child by importance at ( p, n ).
 *  Returns the leaf payload, or false when no light can reach p. pmf multiplies in each choice. */
bool SampleLightTree( uint offset, float3 p, float3 n, float u, inout float pmf, out uint payload ) {
    payload = 0;
    LightTreeHeader tree = LoadLightTreeHeader( offset );
    uint index = 0;

    for ( uint depth = 0; depth <= kMaxLightTreeDepth; ++depth ) {
        LightTreeNode node = LoadLightTreeNode( offset, index );

        if ( ( node.mChildOrLight & kLightTreeLeafBit ) != 0 ) {
            // A lone light is only taken if it can reach p at all.
            if ( index > 0 || LightImportance( DecodeLightBounds( node, tree ), p, n ) > 0.0 ) {
                payload = node.mChildOrLight & ~kLightTreeLeafBit;
                return true;
            }

            return false;
        }

        float first = NodeImportance( offset, tree, index + 1, p, n );
        float second = NodeImportance( offset, tree, node.mChildOrLight, p, n );

        if ( first == 0.0 && second == 0.0 ) {
            return false;
        }

        // Reuse u for the next level: rescale it within the chosen interval ( SampleDiscrete ).
        float pFirst = first / ( first + second );

        if ( u < pFirst ) {
            pmf *= pFirst;
            u = min( u / pFirst, kOneMinusEpsilon );
            index = index + 1;
        }
        else {
            pmf *= 1.0 - pFirst;
            u = min( ( u - pFirst ) / ( 1.0 - pFirst ), kOneMinusEpsilon );
            index = node.mChildOrLight;
        }
    }

    return false;
}

/** The probability SampleLightTree picks the leaf at the end of `bitTrail`, given ( p, n ). */
float LightTreePMF( uint offset, float3 p, float3 n, uint bitTrail ) {
    LightTreeHeader tree = LoadLightTreeHeader( offset );
    uint index = 0;
    float pmf = 1.0;

    for ( uint depth = 0; depth <= kMaxLightTreeDepth; ++depth ) {
        LightTreeNode node = LoadLightTreeNode( offset, index );

        if ( ( node.mChildOrLight & kLightTreeLeafBit ) != 0 ) {
            return pmf;
        }

        float first = NodeImportance( offset, tree, index + 1, p, n );
        float second = NodeImportance( offset, tree, node.mChildOrLight, p, n );

        if ( first + second <= 0.0 ) {
            return 0.0;
        }

        bool takeSecond = ( bitTrail & 1u ) != 0;
        pmf *= ( takeSecond ? second : first ) / ( first + second );
        index = takeSecond ? node.mChildOrLight : index + 1;
        bitTrail >>= 1;
    }

    return 0.0;
}
