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

// Analytically filter the procedural checkerboard over the pixel footprint. Integrating cell
// coverage avoids distant checker frequencies folding into visible moire bands.

#pragma once

// Antiderivative of the +-1 square wave of period 2 (a triangle wave):
//
//   I( x ) = 1 - | 1 - 2 frac( x / 2 ) |
//
// so the average over [ x - w/2, x + w/2 ] is ( I( x + w/2 ) - I( x - w/2 ) ) / w.
float CheckerboardIntegral( float coordinate ) {
    return 1.0 - abs( 1.0 - 2.0 * frac( coordinate * 0.5 ) );
}

// One checker axis ( +-1 ) filtered over a footprint of w cells:
//
//   w < 1e-4       the exact cell sign
//   w <= 0.125     the exact box average from the integral above
//   w >= 1         0, the mean
//   in between     blend towards the square wave's Fourier series ( 4 / pi ) sum( sin( k phi ) / k )
//                  over the first four odd harmonics, each tapered by max( 1 - w k, 0 )
float CheckerboardAxis( float coordinate, float footprint ) {
    // Flat faces have no footprint along their normal; averaging that axis
    // across a cell boundary would incorrectly turn the entire face grey.
    if ( footprint < 1e-4 ) {
        return frac( coordinate * 0.5 ) < 0.5 ? 1.0 : -1.0;
    }

    float average = ( CheckerboardIntegral( coordinate + footprint * 0.5 ) -
                      CheckerboardIntegral( coordinate - footprint * 0.5 ) ) / footprint;
    if ( footprint <= 0.125 ) {
        return average;
    }

    if ( footprint >= 1.0 ) {
        return 0.0;
    }

    // A square wave has arbitrarily high harmonics. A box integral alone
    // retains enough of them to beat into bands even before the fundamental
    // crosses Nyquist. Taper its Fourier harmonics with a Fejer window and drop
    // every harmonic above the pixel sampling limit. Four odd terms cover the
    // transition; nearby squares keep the exact area integral above.
    float4 harmonics = float4( 1.0, 3.0, 5.0, 7.0 );
    float phase = 6.28318530718 * frac( coordinate * 0.5 );
    float4 weights = max( 1.0 - footprint * harmonics, 0.0 );
    float filtered = 1.27323954474 * dot( sin( phase * harmonics ), weights / harmonics );

    return lerp( average, filtered, smoothstep( 0.125, 0.25, footprint ) );
}

// How much of [ x - w/2, x + w/2 ] lies on lines of width l, one centred on each whole number. The lines on [ 0, x ] cover
//
//   I( x ) = l floor( x + 1/2 ) + clamp( frac( x + 1/2 ) - 1/2 + l/2, 0, l )
//
// Where the footprint holds several lines, single ones would beat with the pixels: only their mean stays.
float GridAxis( float coordinate, float footprint, float lineWidth ) {
    footprint = max( footprint, 1e-4 );
    float2 ends = coordinate + float2( 0.5, -0.5 ) * footprint + 0.5;
    float2 covered = clamp( frac( ends ) - 0.5 + 0.5 * lineWidth, 0.0, lineWidth );
    float coverage = ( ( floor( ends.x ) - floor( ends.y ) ) * lineWidth + covered.x - covered.y ) / footprint;
    return lerp( coverage, lineWidth, smoothstep( 0.35, 1.0, footprint ) );
}

// How much of a surface the lines of a grid cover; @p weights blends the three ways it can face.
float GridShare( float3 coordinate, float3 footprint, float3 weights, float lineWidth ) {
    float3 gaps = 1.0 - float3( GridAxis( coordinate.x, footprint.x, lineWidth ),
        GridAxis( coordinate.y, footprint.y, lineWidth ), GridAxis( coordinate.z, footprint.z, lineWidth ) );
    return saturate( 1.0 - dot( weights, float3( gaps.y * gaps.z, gaps.x * gaps.z, gaps.x * gaps.y ) ) );
}

// Small squares inside the large ones: how many along a side, the width of their lines beside the large ones', how
// strong those are, and how much darker every other large square is.
static const float kSmallSquares = 4.0;
static const float kSmallLineWidth = 0.32;
static const float kSmallLineStrength = 0.35;
static const float kOtherSquareShade = 0.85;

// Matches the C++ side: 0 without a pattern, 1 with one, 2 with small squares in it.
static const float kCheckerboardHasSmallSquares = 1.5;

// Two-colour checker on a 3D surface. Each face orientation uses the product of its two
// in-plane axes, blended by normalized |n|^4 weights:
//
//   parity = sum_i w_i ( a_j a_k ) contrast_i,   colour = lerp( A, B, 0.5 - 0.5 parity )
//
// contrast_i fades the pattern as the combined footprint of its two axes approaches a cell, so
// subpixel cells converge to their average instead of generating distant bands.
//
// With a line width it is a grid instead: color A with lines of color B between the cells. With small squares every
// other cell is a little darker, and faint lines divide each.
float3 CheckerboardColor( float3 worldPosition, float3 worldFootprint, float3 worldNormal,
    float4 colorA, float4 colorBAndCellSize, float4 offsetAndLineWidth ) {
    float cellSize = max( colorBAndCellSize.w, 1e-4 );
    float3 coordinate = ( worldPosition - offsetAndLineWidth.xyz ) / cellSize;
    float3 footprint = worldFootprint / cellSize;
    // Project onto the surface instead of multiplying all three axes. A step
    // exactly on a cell-height boundary must not change colour with roundoff
    // in its constant Y coordinate. Blend projections on sloped/curved faces.
    float3 weights = abs( worldNormal );
    weights /= max( max( weights.x, max( weights.y, weights.z ) ), 1e-20 );
    weights *= weights;
    weights *= weights;
    weights /= max( weights.x + weights.y + weights.z, 1e-8 );

    bool hasSmallSquares = colorA.w > kCheckerboardHasSmallSquares;
    float lineWidth = saturate( offsetAndLineWidth.w / cellSize );

    if ( lineWidth > 0.0 && !hasSmallSquares ) {
        return lerp( colorA.rgb, colorBAndCellSize.rgb, GridShare( coordinate, footprint, weights, lineWidth ) );
    }

    float3 axes = float3( CheckerboardAxis( coordinate.x, footprint.x ),
        CheckerboardAxis( coordinate.y, footprint.y ), CheckerboardAxis( coordinate.z, footprint.z ) );

    // A checker multiplies two axes. On a diagonal view their frequencies add
    // along a screen pixel, so filtering each axis alone can still produce beats.
    // Use their combined footprint for the final contrast roll-off.
    float3 projectedFootprint = float3( footprint.y + footprint.z,
        footprint.x + footprint.z, footprint.x + footprint.y );
    float3 contrast = 1.0 - smoothstep( float3( 0.35 ), float3( 1.0 ), projectedFootprint );
    float parity = dot( weights, float3( axes.y * axes.z, axes.x * axes.z, axes.x * axes.y ) * contrast );

    float other = saturate( 0.5 - 0.5 * parity );

    if ( !hasSmallSquares ) {
        return lerp( colorA.rgb, colorBAndCellSize.rgb, other );
    }

    float smallLines = GridShare( coordinate * kSmallSquares, footprint * kSmallSquares, weights, saturate( lineWidth * kSmallLineWidth * kSmallSquares ) );
    float3 square = lerp( colorA.rgb * lerp( 1.0, kOtherSquareShade, other ), colorBAndCellSize.rgb, smallLines * kSmallLineStrength );
    return lerp( square, colorBAndCellSize.rgb, GridShare( coordinate, footprint, weights, lineWidth ) );
}
