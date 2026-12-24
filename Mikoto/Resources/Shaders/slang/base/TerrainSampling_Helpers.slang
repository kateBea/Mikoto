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

// Intersect rays with terrain bounds and triangles for terrain-aware visibility. Height bounds
// reduce the number of detailed triangle tests along a sun ray.

#pragma once

#include "TerrainGrid_Helpers.slang"

// Slab test: t = ( bound - o ) / d per axis, interval = [ max of near, min of far ]. The inverse
// keeps the direction's sign for zero components. Starts nearer than 0.02 count as misses.
bool TerrainRayBox( float3 origin, float3 ray, float3 lower, float3 upper, out float2 interval ) {
    float3 inverse = ( 2 * step( 0.0, ray ) - 1 ) / max( abs( ray ), 1e-12 );
    float3 a = ( lower - origin ) * inverse;
    float3 b = ( upper - origin ) * inverse;
    float3 lo = min( a, b );
    float3 hi = max( a, b );
    interval = float2( max( lo.x, max( lo.y, lo.z ) ), min( hi.x, min( hi.y, hi.z ) ) );

    return interval.y >= max( interval.x, .02 );
}

// Moller-Trumbore ray/triangle test, with e1 = b - a, e2 = c - a, s = o - a:
//
//   det = e1.( d x e2 ),   u = s.( d x e2 ) / det,   v = d.( s x e1 ) / det,   t = e2.( s x e1 ) / det
//
// A hit needs u, v >= 0, u + v <= 1 (with a small tolerance) and t inside the sunlight segment.
bool TerrainRayTriangle( float3 origin, float3 ray, float3 a, float3 b, float3 c, float end ) {
    float3 e1 = b - a;
    float3 e2 = c - a;
    float3 h = cross( ray, e2 );
    float determinant = dot( e1, h );
    if ( abs( determinant ) < 1e-12 ) {
        return false;
    }

    float inverse = 1 / determinant;
    float3 s = origin - a;
    float u = dot( s, h ) * inverse;
    float3 q = cross( s, e1 );
    float v = dot( ray, q ) * inverse;
    float t = dot( e2, q ) * inverse;

    return u >= -1e-6 && v >= -1e-6 && u + v <= 1.000001 && t > .02 && t <= end + .001;
}

// Sun visibility through the generated heightfields' actual triangles. Each terrain's bounding
// box rejects points above every peak immediately; inside it, a 2D grid DDA in XZ visits the
// cells the ray crosses and tests both triangles of each quad. Traversal is independent of
// the view and the shadow cascades' range.
float TerrainSunVisibility( Pointer grids, Pointer bounds, float3 position, float3 direction, float maximumDistance = 1e30 ) {
    if ( grids == 0 || bounds == 0 ) {
        return 1;
    }

    uint count = GetTerrainGridCount( grids );
    for ( uint terrainIndex = 0; terrainIndex < count; ++terrainIndex ) {
        TerrainGrid terrain = LoadTerrainGrid( grids, terrainIndex );
        float3 origin = mul( terrain.mWorldToLocal, float4( position, 1 ) ).xyz;
        float3 ray = mul( terrain.mWorldToLocal, float4( direction, 0 ) ).xyz;
        float3 lower = LoadBufferValue<float4>( bounds, terrainIndex * 32 ).xyz - .001;
        float3 upper = LoadBufferValue<float4>( bounds, terrainIndex * 32 + 16 ).xyz + .001;

        float2 interval;
        if ( !TerrainRayBox( origin, ray, lower, upper, interval ) ) {
            continue;
        }

        interval.y = min( interval.y, maximumDistance );
        if ( interval.x >= interval.y ) {
            continue;
        }

        int2 quads = GetTerrainLastPoint( terrain );
        float spacing = terrain.mSpacing;
        float time = max( interval.x, .02 );
        float2 p = ( ( origin + ray * ( time + .001 ) ).xz - terrain.mOrigin ) / spacing;
        int2 cell = clamp( int2( floor( p ) ), 0, quads - 1 );

        int2 advance = int2( ray.x >= 0 ? 1 : -1, ray.z >= 0 ? 1 : -1 );
        float2 delta = spacing / max( abs( ray.xz ), 1e-12 );
        float2 edge = terrain.mOrigin + ( float2( cell ) + float2( advance.x > 0 ? 1 : 0, advance.y > 0 ? 1 : 0 ) ) * spacing;
        float2 crossing = ( edge - origin.xz ) / ( ( 2 * step( 0.0, ray.xz ) - 1 ) * max( abs( ray.xz ), 1e-12 ) );
        if ( abs( ray.x ) < 1e-10 ) {
            crossing.x = 1e30;
        }
        if ( abs( ray.z ) < 1e-10 ) {
            crossing.y = 1e30;
        }

        uint budget = terrain.mColumns + terrain.mRows + 2;
        for ( uint stepIndex = 0; stepIndex < budget && time <= interval.y; ++stepIndex ) {
            float3 a = LoadTerrainPoint( terrain, cell ).xyz;
            float3 b = LoadTerrainPoint( terrain, cell + int2( 1, 0 ) ).xyz;
            float3 c = LoadTerrainPoint( terrain, cell + int2( 0, 1 ) ).xyz;
            float3 d = LoadTerrainPoint( terrain, cell + int2( 1, 1 ) ).xyz;
            bool hit = TerrainRayTriangle( origin, ray, a, b, c, interval.y ) || TerrainRayTriangle( origin, ray, b, d, c, interval.y );
            if ( hit && !IsTerrainHole( terrain, cell ) ) {
                return 0;
            }

            bool x = crossing.x <= crossing.y;
            time = x ? crossing.x : crossing.y;
            if ( x ) {
                cell.x += advance.x;
                crossing.x += delta.x;
            }
            else {
                cell.y += advance.y;
                crossing.y += delta.y;
            }

            if ( any( cell < 0 ) || any( cell >= quads ) ) {
                break;
            }
        }
    }

    return 1;
}
