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

// Distance from a point to a glyph's outline, for lines, shadows and light around letters. The
// closest point of each quadratic curve is found from the curve itself, so there is no distance
// field with a resolution of its own.
// https://pomax.github.io/bezierinfo/#projections ( the closest point as the roots of a cubic )

#pragma once

float GlyphDistancePolynomial( float4 c, float t ) {
    return ((c.x * t + c.y) * t + c.z) * t + c.w;
}

// Sample-relative quadratic B(t)=a*t*t+b*t+c. Extrema of squared distance
// satisfy dot(B,B')=0 (a cubic). Partition at the cubic's derivative roots,
// then bisect each monotone interval so multiple minima cannot be missed.
// Fixed refinement budget for a nearest-curve root.
static const uint kGlyphRootIterations = 20;

float2 GetNearestCurvePoint( float2 p0, float2 p1, float2 p2 ) {
    float2 a = p0 - 2 * p1 + p2;
    float2 b = 2 * (p1 - p0);
    float2 c = p0;
    float2 nearest = dot(p0,p0) < dot(p2,p2) ? p0 : p2;
    float4 poly = float4(2*dot(a,a), 3*dot(a,b), dot(b,b)+2*dot(a,c), dot(b,c));
    // Exact linear/point cases avoid dividing by a zero leading coefficient.
    if ( poly.x == 0 ) {
        float t = dot(b,b) > 0 ? saturate(-dot(b,c)/dot(b,b)) : 0;
        return c + b*t;
    }
    float cuts[4];
    cuts[0] = 0;
    uint count = 1;
    float A = 3*poly.x;
    float B = 2*poly.y;
    float C = poly.z;
    float discriminant = B*B - 4*A*C;
    if ( discriminant > 0 ) {
        // Stable quadratic formula avoids cancellation for nearly linear curves.
        float q = -0.5 * (B + (B >= 0 ? 1 : -1) * sqrt(discriminant));
        float r0 = q/A;
        float r1 = q != 0 ? C/q : r0;
        float lo = min(r0,r1);
        float hi = max(r0,r1);
        if ( lo > 0 && lo < 1 ) cuts[count++] = lo;
        if ( hi > 0 && hi < 1 ) cuts[count++] = hi;
    }
    cuts[count++] = 1;
    for ( uint i = 0; i + 1 < count; ++i ) {
        float lo = cuts[i];
        float hi = cuts[i+1];
        // Include partition boundaries, including repeated stationary roots.
        float2 point = (a*lo+b)*lo+c;
        if ( dot(point,point) < dot(nearest,nearest) ) nearest = point;
        float fLo = GlyphDistancePolynomial(poly,lo);
        float fHi = GlyphDistancePolynomial(poly,hi);
        if ( (fLo < 0) == (fHi < 0) ) continue;
        for ( uint iteration = 0; iteration < kGlyphRootIterations; ++iteration ) {
            float mid = (lo+hi)*0.5;
            float fMid = GlyphDistancePolynomial(poly,mid);
            if ( (fMid < 0) == (fLo < 0) ) {
                lo = mid;
                fLo = fMid;
            }
            else hi = mid;
        }
        float t = (lo+hi)*0.5;
        point = (a*t+b)*t+c;
        if ( dot(point,point) < dot(nearest,nearest) ) nearest = point;
    }
    return nearest;
}

// The vector from a point to the nearest curve, no longer than reach. Curves lie in a list of two
// texels each, ( p0, p1 ) and ( p2, - ); those whose control points are all farther than the best
// found so far are skipped, as a curve never leaves the box around its control points.
float2 GetNearestOutlinePoint( Texture2D curves, uint first, uint count, float2 position, float reach ) {
    uint width;
    uint height;
    curves.GetDimensions( width, height );
    float2 nearest = float2( reach, 0.0 );

    for ( uint index = 0; index < count; ++index ) {
        uint address = first + 2 * index;
        float4 p01 = curves.Load( int3( address % width, address / width, 0 ) );
        ++address;
        float2 p2 = curves.Load( int3( address % width, address / width, 0 ) ).xy;

        float2 lower = min( min( p01.xy, p01.zw ), p2 ) - position;
        float2 upper = max( max( p01.xy, p01.zw ), p2 ) - position;
        float2 outside = max( max( lower, -upper ), float2( 0.0 ) );

        if ( dot( outside, outside ) >= dot( nearest, nearest ) ) {
            continue;
        }

        float2 candidate = GetNearestCurvePoint( p01.xy - position, p01.zw - position, p2 - position );

        if ( dot( candidate, candidate ) < dot( nearest, nearest ) ) {
            nearest = candidate;
        }
    }

    return nearest;
}
