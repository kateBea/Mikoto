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

// Analytic intersections of an endless grid and pixel-filtered line coverage. The grid and axes are
// evaluated from a camera ray, then composited using scene-depth visibility.

#pragma once

// The world origin's grid ( World::kOriginGrid ): the origin is always a multiple of it.
static const float kGridWorldOriginStep = 1024.0;

struct GridDrawParams {
    uint4 mCamera;// x = buffer descriptor; yzw = the world origin as float bits ( GetGridWorldOrigin ).

    float4 mMinorColor;
    float4 mMajorColor;
    float4 mXAxisColor;
    float4 mZAxisColor;

    float4 mWidths;// minor, major, X axis, Z axis, in pixels
    float4 mYAxisColor;
    float4 mGrid;// cell size, opacity, vertical-axis draw, on X and Y instead of X and Z
};

// The grid is computed on the plane of X and Z. One on X and Y is the same with Y and Z swapped,
// before and after.
float3 ToGridSpace( float3 value, GridDrawParams parameters ) {
    return parameters.mGrid.w > 0.5 ? value.xzy : value;
}

// Unnormalized view ray of a pixel, reconstructed in camera space before rotating into the
// world: two unprojected world points near the eye lose their small difference at kilometre
// coordinates. Perspective rays start at the camera; orthographic rays start at the pixel's
// point on the view plane and run along -z.
bool GridViewRay( float4x4 inverseProjection, float3x3 viewRotation,
    float3 cameraPosition, bool perspective, float2 ndc, out float3 origin, out float3 ray ) {
    float4 a = mul( inverseProjection, float4( ndc, .5, 1 ) );
    origin = cameraPosition;
    ray = 0;
    if ( abs( a.w ) < 1e-10 ) {
        return false;
    }

    float3 local = a.xyz / a.w;
    if ( perspective ) {
        ray = mul( transpose( viewRotation ), a.xyz );
    }
    else {
        origin += mul( transpose( viewRotation ), float3( local.xy, 0 ) );
        ray = mul( transpose( viewRotation ), float3( 0, 0, -1 ) );
    }

    return dot( ray, ray ) > 1e-12;
}

// Intersection with the ground plane y = 0, t = -o_y / d_y, in front of the ray only.
bool GridPlaneIntersection( float3 origin, float3 ray, out float3 world ) {
    world = 0;
    if ( abs( ray.y ) <= 1e-6 * length( ray ) ) {
        return false;
    }

    float distance = -origin.y / ray.y;
    if ( distance < 0 ) {
        return false;
    }

    world = float3( origin.x + distance * ray.x, 0, origin.z + distance * ray.z );
    return true;
}

bool GridPlaneIntersection( float4x4 inverseProjection, float3x3 viewRotation,
    float3 cameraPosition, bool perspective, float2 ndc, out float3 world, out float3 ray ) {
    float3 origin;
    bool valid = GridViewRay( inverseProjection, viewRotation, cameraPosition, perspective, ndc, origin, ray );

    return GridPlaneIntersection( origin, ray, world ) && valid;
}

// Closest point between the view ray and the world Y axis. In XZ the ray reaches it at
// t = -o.d / |d|^2, and the signed separation is the 2D cross product
// ( o_x d_z - o_z d_x ) / |d_xz|, which has stable derivatives across the line, unlike length() at zero.
bool GridYAxisIntersection( float3 origin, float3 ray, out float3 world, out float separation ) {
    world = 0;
    separation = 0;

    float denominator = dot( ray.xz, ray.xz );
    if ( denominator <= 1e-12 * dot( ray, ray ) ) {
        return false;
    }

    float distance = -dot( origin.xz, ray.xz ) / denominator;
    world = float3( 0, origin.y + distance * ray.y, 0 );
    separation = ( origin.x * ray.z - origin.z * ray.x ) * rsqrt( denominator );

    return distance > 0;
}

bool GridPlaneIntersection( float4x4 inverseViewProjection, float2 ndc, out float3 world, out float3 ray ) {
    // An interior depth avoids cancellation/division by zero at a very distant
    // or infinite far plane. Works for both perspective and orthographic views.
    float4 a = mul( inverseViewProjection, float4( ndc, 0.0, 1.0 ) );
    float4 b = mul( inverseViewProjection, float4( ndc, 0.5, 1.0 ) );

    world = 0;
    ray = 0;

    if ( abs( a.w ) < 1e-10 || abs( b.w ) < 1e-10 ) {
        return false;
    }

    float3 origin = a.xyz / a.w;
    ray = b.xyz / b.w - origin;
    if ( abs( ray.y ) <= 1e-6 * length( ray ) ) {
        return false;
    }

    float t = -origin.y / ray.y;
    if ( t < 0.0 ) {
        return false;
    }

    world = origin + t * ray;

    return true;
}

// Antialiased coverage of the grid line nearest to a coordinate, in cells. With d the distance
// to the line in pixels ( distance / footprint ) and width w in pixels:
//
//   coverage = 1 - smoothstep( w / 2 - 0.5, w / 2 + 0.5, d )
//
// faded out as the cell spacing approaches a pixel, so subpixel grids do not become a solid sheet.
float GridLineCoverage( float coordinate, float footprint, float width ) {
    footprint = max( footprint, 1e-6 );
    float distance = abs( frac( coordinate + 0.5 ) - 0.5 );
    float coverage = 1.0 - smoothstep( max( 0.0, width * 0.5 - 0.5 ), width * 0.5 + 0.5, distance / footprint );

    // Remove frequencies finer than a pixel instead of drawing a solid sheet.
    return coverage * ( 1.0 - smoothstep( 0.25, 0.75, footprint ) );
}

// Coverage of the two line families of a grid with the given spacing.
// The world origin the grid's positions are relative to ( camera-relative rendering, phase
// 30b ). Exact in float: a multiple of kGridWorldOriginStep. Zero for previews.
float3 GetGridWorldOrigin( GridDrawParams parameters ) {
    return asfloat( parameters.mCamera.yzw );
}

// Where the origin falls within a period of `spacing`, in periods. frac( origin / spacing )
// cancels at large origins, so the step count k = origin / 1024 ( an exact integer ) splits it:
//
//   origin / spacing = k * n + k * f,   n = floor( 1024 / spacing ),   f = frac( 1024 / spacing )
//
// k * n is a whole number of periods, so the phase is frac( k * f ). The rounding of f moves the
// lattice by under 0.1 mm per origin step, so an origin shift moves no line visibly.
float2 GridOriginPhase( float2 origin, float spacing ) {
    float2 steps = origin / kGridWorldOriginStep;
    return frac( steps * frac( kGridWorldOriginStep / spacing ) );
}

// Lines at absolute multiples of `spacing`; `position` is origin-relative.
float GridCoverage( float2 position, float2 origin, float2 footprint, float spacing, float width ) {
    float2 coordinate = position / spacing + GridOriginPhase( origin, spacing );
    return max( GridLineCoverage( coordinate.x, footprint.x / spacing, width ),
        GridLineCoverage( coordinate.y, footprint.y / spacing, width ) );
}

// Coverage of a single axis line at signed distance from it, as for grid lines.
float AxisCoverage( float distance, float footprint, float width ) {
    return 1.0 - smoothstep( max( 0.0, width * 0.5 - 0.5 ), width * 0.5 + 0.5, abs( distance ) / max( footprint, 1e-6 ) );
}

// Porter-Duff over: rgb = c a + rgb_behind ( 1 - a ),  alpha = a + alpha_behind ( 1 - a ).
float4 GridOver( float4 behind, float4 color, float coverage ) {
    float alpha = saturate( color.a * coverage );

    return float4( color.rgb * alpha + behind.rgb * ( 1.0 - alpha ), alpha + behind.a * ( 1.0 - alpha ) );
}

// Grid colour at a ground point. Three decimal levels cross-fade continuously as a pixel covers
// more world space:
//
//   lod     = max( 0, log10( 8 footprint / cell ) )
//   spacing = cell * 10^floor( lod ),   blend = frac( lod )
//
// The fine level fades out, the middle level morphs from major to minor style, and the coarse
// level fades in as major lines; the X and Z axes are drawn last, on top.
float4 InfiniteGridColor( float2 world, float2 footprint, GridDrawParams parameters ) {
    float cellSize = max( parameters.mGrid.x, 0.01 );
    float lod = max( 0.0, log10( max( footprint.x, footprint.y ) * 8.0 / cellSize ) );
    float spacing = cellSize * pow( 10.0, floor( lod ) );
    float blend = frac( lod );

    float2 origin = ToGridSpace( GetGridWorldOrigin( parameters ), parameters ).xz;
    float fine = GridCoverage( world, origin, footprint, spacing, parameters.mWidths.x );
    float medium = GridCoverage( world, origin, footprint, spacing * 10.0, lerp( parameters.mWidths.y, parameters.mWidths.x, blend ) );
    float coarse = GridCoverage( world, origin, footprint, spacing * 100.0, parameters.mWidths.y );

    float4 color = GridOver( float4( 0 ), parameters.mMinorColor, fine * ( 1.0 - blend ) );
    color = GridOver( color, lerp( parameters.mMajorColor, parameters.mMinorColor, blend ), medium );
    color = GridOver( color, parameters.mMajorColor, coarse * blend );

    // X runs along absolute z=0, Z along absolute x=0. Draw each once after the gray lattice.
    color = GridOver( color, parameters.mXAxisColor, AxisCoverage( world.y + origin.y, footprint.y, parameters.mWidths.z ) );

    return GridOver( color, parameters.mZAxisColor, AxisCoverage( world.x + origin.x, footprint.x, parameters.mWidths.w ) );
}
