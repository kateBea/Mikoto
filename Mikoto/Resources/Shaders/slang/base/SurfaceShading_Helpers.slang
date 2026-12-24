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

// The raster looks beside OpenPBR ( SurfaceModel* in MaterialParameters ): face orientation and the
// toon and cell ramps. OpenPBR itself shades through openpbr/OpenPbr_Raster.slang.

#pragma once

#include "MaterialParameters.slang"

bool SurfaceStylized( uint model ) {
    return model == SurfaceModelToon || model == SurfaceModelCell;
}

// Geometric normal n = normalize( dP/dx x dP/dy ), oriented to the authored surface normal.
// Derivatives must be evaluated before discard. The orientation step makes the result
// independent of framebuffer Y and mirrored transforms.
float3 SurfaceFaceNormal( float3 dx, float3 dy, float3 authored ) {
    float3 n = cross( dx, dy );
    float lengthSquared = dot( n, n );
    if ( lengthSquared < 1e-20 ) {
        return normalize( authored );
    }

    n *= rsqrt( lengthSquared );

    return dot( n, authored ) < 0 ? -n : n;
}

// Bands of the cell look, and where its highlight starts on n.h ( narrowing with roughness ).
static const float kCellMinBands = 2.0;
static const float kCellMaxBands = 16.0;
static const float kStylizedHighlightStart = 0.98;
static const float kStylizedHighlightEnd = 0.99;
static const float kStylizedHighlightRoughnessShift = 0.25;

/** Direct light for the toon and cell looks: the visible illumination n.l times visibility, put
 *  through a ramp, lights the diffuse colour over pi, with a hard highlight on top:
 *
 *    toon:  smoothstep( threshold - softness, threshold + softness, n.l v )
 *    cell:  floor( n.l v bands ) / ( bands - 1 )
 *
 *  stylized: MaterialRaster::mStylized ( toon threshold, toon softness, cell bands, contour width ). */
float3 StylizedDirect( float3 diffuse, float3 f0, float roughness, float3 n, float3 v, float3 l, uint model, float4 stylized,
                       float visibility = 1.0, float lightWeight = 1.0 ) {
    // Quantize visible illumination together, rather than multiplying a smooth PCF shadow over an
    // already quantized lighting band.
    float visibleNl = saturate( dot( n, l ) ) * saturate( visibility );
    float ramp;
    if ( model == SurfaceModelToon ) {
        ramp = smoothstep( stylized.x - stylized.y, stylized.x + stylized.y, visibleNl );
    }
    else {
        float count = clamp( round( stylized.z ), kCellMinBands, kCellMaxBands );
        ramp = min( floor( visibleNl * count ), count - 1 ) / ( count - 1 );
    }

    float3 sum = l + v;
    float nh = saturate( dot( n, sum * rsqrt( max( dot( sum, sum ), 1e-8 ) ) ) );
    // Rough materials may have a broader highlight, but not the same full-strength white disc as
    // glossy ones.
    float gloss = 1 - saturate( roughness );
    float shift = roughness * kStylizedHighlightRoughnessShift;
    float highlight = smoothstep( kStylizedHighlightStart - shift, kStylizedHighlightEnd - shift, nh ) * gloss * gloss;

    // No light leaks at the terminator, including threshold == 0.
    return visibleNl > 0 ? ( diffuse * ramp / 3.14159265 + f0 * highlight * ramp ) * lightWeight : float3( 0 );
}
