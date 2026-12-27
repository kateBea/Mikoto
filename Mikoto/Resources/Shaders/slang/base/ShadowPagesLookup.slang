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

// What the sun's virtual shadow map says about a point ( base/ShadowPages.slang ).

#pragma once

#include "ShadowPages.slang"

static const uint kShadowRaySteps = 8;
static const uint kShadowFirstRays = 4;     // when they agree, the others would too
static const float kShadowRayHeight = 50.0; // meters that the steps cover; what is higher counts at the last one
static const float kGoldenAngle = 2.39996323;
static const float kNotCovered = 1e30;
static const float kRiseMargin = 2.0;
static const float kFlattestLight = 0.05;    // cosine of its angle to the normal, for the bias

/** Depth along the light of what it meets first, in meters, from @p level on or the next coarser one that is there: that one
 * is @p found. */
bool LoadShadowDepth( ShadowPagesHead head, uint64_t frame, float2 place, uint level, out float depth, out uint found ) {
    depth = 0.0;
    found = level;
    for ( ; level < head.mLevels; ++level ) {
        int2 texel = int2( floor( place / GetShadowTexel( head, level ) ) );
        int2 page = texel >> kShadowPageBits;
        if ( !IsInShadowWindow( page, LoadShadowWindow( frame, level ) ) ) {
            continue;
        }

        uint entry = LoadBufferValue<uint>( head.mTable, GetShadowTableIndex( level, page ) * sizeof( uint ) );
        if ( ( entry & kShadowPageHereBit ) == 0 ) {
            continue;
        }

        uint offset = GetShadowTexelOffset( entry & kShadowPagePlaceMask, uint2( texel ) & ( kShadowPageSide - 1 ) );
        depth = head.mDown.w + head.mForward.w * LoadBufferValue<float>( head.mPool, offset );
        found = level;
        return true;
    }

    return false;
}

bool LoadShadowDepth( ShadowPagesHead head, uint64_t frame, float2 place, uint level, out float depth ) {
    uint found;
    return LoadShadowDepth( head, frame, place, level, depth, found );
}

uint HashShadowPoint( float3 world, uint frame ) {
    uint3 bits = asuint( world );
    uint hash = ( bits.x ^ ( bits.y * 0x9e3779b9u ) ^ ( bits.z * 0x85ebca6bu ) ^ ( frame * 0xc2b2ae35u ) ) * 0x27d4eb2fu;
    hash = ( hash ^ ( hash >> 15 ) ) * 0x2c1b3c6du;
    return hash ^ ( hash >> 12 );
}

/** How much of the sun a surface point sees. @p normal is the triangle's.
 *
 * Rays go to points of the sun's disk and compare their height above the surface with the map's at a few steps. A step
 * only counts what stands between its own height and the next one's: whatever is higher, the ray may still pass by.
 * After Unreal's shadow map ray tracing.
 *
 * The map knows the highest thing at a place only. Below the edge of a dome, a ray runs under the dome first and then over
 * the roof beside it, and the map never said that the roof goes on below the dome. So a ray that comes out from under
 * something higher is taken to have met what it then finds below itself. */
float SampleShadowPages( uint64_t frame, float3 world, float3 normal ) {
    ShadowPagesHead head = LoadShadowPages( frame );
    uint level = GetShadowLevel( head, world );
    float texel = GetShadowTexel( head, level );

    // Off the surface, or its own texels would shadow it: more the flatter the light falls on it.
    float towards = -dot( normal, head.mForward.xyz );
    float slope = 1.0 - saturate( abs( towards ) );
    float lift = 0.75 + 1.5 * slope;// texels
    float3 start = world + normal * ( ( towards < 0.0 ? -1.0 : 1.0 ) * texel * lift );
    float2 place = GetShadowPlane( head, start );
    float depth = dot( head.mForward.xyz, start );

    // Of a coarser level that stands in, the surface needs the lift that its texels ask for, here along the light.
    float flat = max( abs( towards ), kFlattestLight );
    float liftAlongLight = lift / flat;
    float rise = kRiseMargin * sqrt( saturate( 1.0 - flat * flat ) ) / flat;// of the surface itself, per meter to the side

    uint hash = HashShadowPoint( world, head.mNoise );
    float turn = float( hash & 0xffffu ) * ( 6.2831853 / 65536.0 );
    float shift = float( hash >> 16 ) / 65536.0;
    uint lit = 0;
    uint cast = 0;

    for ( uint ray = 0; ray < head.mRays; ++ray ) {
        // The first few are spread over the whole disk, the others fill it up.
        float radius = head.mSunRadius * sqrt( frac( ( float( ray ) + 0.5 ) / float( kShadowFirstRays ) + shift ) );
        float2 direction = radius * float2( cos( turn + float( ray ) * kGoldenAngle ), sin( turn + float( ray ) * kGoldenAngle ) );
        bool isBlocked = false;
        float height = 0.0;
        float covered = kNotCovered;// the height from which on something higher was above the ray

        for ( uint step = 0; step < kShadowRaySteps && !isBlocked; ++step ) {
            float share = ( float( step ) + 1.0 ) / float( kShadowRaySteps );
            float next = step + 1 < kShadowRaySteps ? kShadowRayHeight * share * share * share : 1e30;
            float blocker;
            uint found;

            if ( LoadShadowDepth( head, frame, place + direction * height, level, blocker, found ) ) {
                float above = depth - blocker;
                float coarse = GetShadowTexel( head, found );
                float bias = coarse * ( 0.5 + slope ) + ( coarse - texel ) * liftAlongLight;
                float lowest = covered < height ? covered + rise * radius * height : height;
                isBlocked = above > max( lowest, bias ) && above <= next;
                covered = above > next ? min( covered, height ) : kNotCovered;
            }
            else {
                covered = kNotCovered;
            }

            height = next;
        }

        lit += isBlocked ? 0 : 1;
        ++cast;
        if ( cast == kShadowFirstRays && ( lit == 0 || lit == cast ) ) {
            break;
        }
    }

    return float( lit ) / float( max( cast, 1u ) );
}

/** The same for a point in the air, with one comparison. */
float SampleShadowPagesInAir( uint64_t frame, float3 world ) {
    ShadowPagesHead head = LoadShadowPages( frame );
    uint level = max( GetShadowLevel( head, world ), min( kShadowCoarseLevel, head.mLevels - 1 ) );
    float blocker;
    return !LoadShadowDepth( head, frame, GetShadowPlane( head, world ), level, blocker ) ||
        dot( head.mForward.xyz, world ) - blocker <= GetShadowTexel( head, level ) ? 1.0 : 0.0;
}
