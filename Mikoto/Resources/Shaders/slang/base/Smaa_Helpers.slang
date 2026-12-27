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

// Subpixel morphological anti-aliasing after Jimenez, Echevarria, Sousa and Gutierrez, "SMAA: Enhanced
// Subpixel Morphological Antialiasing", Eurographics 2012. MIT, https://github.com/iryoku/smaa
//
// Three passes over the finished picture: where its edges are, how the line each edge belongs to really
// runs, and the mix that puts it there. Lines along rows and columns only, not diagonals. The original
// looks the covered areas up in a table ( Scripts/AreaTex.py ); here they are computed.
//
// Nothing but Load(), so a picture that lies upside down, as OpenGL's do, comes out the same.

#pragma once

#include "Srgb_Helpers.slang"

static const float3 kSmaaLuminance = float3( 0.2126, 0.7152, 0.0722 );

// An edge is dropped beside one that is this much stronger: the eye only sees that one.
static const float kSmaaContrastRatio = 2.0;

// How far a line is followed each way, in pixels.
static const int kSmaaMaxSteps = 32;

// Short lines with both ends on one side bend less than their area says.
static const float kSmaaSmoothDistance = 32.0;

// How much of its mix the corner of a real box keeps, so that boxes stay boxes.
static const float kSmaaCornerRounding = 0.25;

static const float kSmaaSmallestWeight = 1e-5;

/** One of the two directions lines run in. Edge textures hold in x the edge to the left of a pixel, in y the one above it. */
struct SmaaAxis {
    int2 mAlong;
    int2 mAcross;
    float2 mLine; // picks the edge that the line consists of
    float2 mCross;// picks the edges that end it
};

SmaaAxis GetSmaaRow() {
    SmaaAxis axis;
    axis.mAlong = int2( 1, 0 );
    axis.mAcross = int2( 0, 1 );
    axis.mLine = float2( 0.0, 1.0 );
    axis.mCross = float2( 1.0, 0.0 );
    return axis;
}

SmaaAxis GetSmaaColumn() {
    SmaaAxis axis;
    axis.mAlong = int2( 0, 1 );
    axis.mAcross = int2( 1, 0 );
    axis.mLine = float2( 1.0, 0.0 );
    axis.mCross = float2( 0.0, 1.0 );
    return axis;
}

float GetSmaaLuminance( Texture2D<float4> color, int2 pixel, int2 last ) {
    return dot( color.Load( int3( clamp( pixel, int2( 0 ), last ), 0 ) ).rgb, kSmaaLuminance );
}

/** The edges to the left of and above a pixel, 0 or 1. @p color is encoded for the display, @p last the last pixel. */
float2 FindSmaaEdges( Texture2D<float4> color, int2 pixel, int2 last, float threshold ) {
    float center = GetSmaaLuminance( color, pixel, last );
    float left = GetSmaaLuminance( color, pixel - int2( 1, 0 ), last );
    float top = GetSmaaLuminance( color, pixel - int2( 0, 1 ), last );
    float2 change = abs( center - float2( left, top ) );
    float2 edges = step( threshold, change );

    if ( edges.x + edges.y == 0.0 ) {
        return float2( 0.0 );
    }

    float right = GetSmaaLuminance( color, pixel + int2( 1, 0 ), last );
    float bottom = GetSmaaLuminance( color, pixel + int2( 0, 1 ), last );
    float farLeft = GetSmaaLuminance( color, pixel - int2( 2, 0 ), last );
    float farTop = GetSmaaLuminance( color, pixel - int2( 0, 2 ), last );
    float2 beside = max( abs( center - float2( right, bottom ) ), abs( float2( left, top ) - float2( farLeft, farTop ) ) );
    float strongest = max( max( change.x, change.y ), max( beside.x, beside.y ) );

    return edges * step( strongest, kSmaaContrastRatio * change );
}

float2 LoadSmaaEdges( Texture2D<float4> edges, int2 pixel, int2 last ) {
    if ( any( pixel < int2( 0 ) ) || any( pixel > last ) ) {
        return float2( 0.0 );
    }

    return edges.Load( int3( pixel, 0 ) ).xy;
}

bool HasSmaaEdge( Texture2D<float4> edges, int2 pixel, int2 last, float2 which ) {
    return dot( LoadSmaaEdges( edges, pixel, last ), which ) > 0.5;
}

/** Whether something ends the line in front of this pixel: x on the far side of it, y on this one. */
bool2 GetSmaaCrossing( Texture2D<float4> edges, SmaaAxis axis, int2 pixel, int2 last ) {
    return bool2( HasSmaaEdge( edges, pixel - axis.mAcross, last, axis.mCross ), HasSmaaEdge( edges, pixel, last, axis.mCross ) );
}

/**
 * The areas that a line of heights @p from and @p to leaves over a stretch of a pixel: x below the edge,
 * y above it.
 */
float2 GetSmaaArea( float from, float to, float width ) {
    if ( from * to >= 0.0 ) {
        float area = ( from + to ) * 0.5 * width;
        return float2( max( -area, 0.0 ), max( area, 0.0 ) );
    }

    float middle = from / ( from - to );
    float2 parts = 0.5 * width * float2( abs( from ) * middle, abs( to ) * ( 1.0 - middle ) );
    return from < 0.0 ? parts : parts.yx;
}

/** @p ends: the heights the line has at its ends, -0.5, 0 or 0.5. @p steps: how far away those are. */
float2 GetSmaaCoverage( float2 ends, int2 steps ) {
    float length = float( steps.x + steps.y + 1 );
    float start = float( steps.x );

    // From one side to the other.
    if ( ends.x * ends.y < 0.0 ) {
        return GetSmaaArea( lerp( ends.x, ends.y, start / length ), lerp( ends.x, ends.y, ( start + 1.0 ) / length ), 1.0 );
    }

    // Down to the edge in the middle, and back up when both ends lie on one side.
    float middle = 0.5 * length;
    float2 first = float2( 0.0 );
    float2 second = float2( 0.0 );

    if ( start < middle ) {
        float stop = min( start + 1.0, middle );
        first = GetSmaaArea( ends.x * ( 1.0 - start / middle ), ends.x * ( 1.0 - stop / middle ), stop - start );
    }

    if ( start + 1.0 > middle ) {
        float begin = max( start, middle );
        second = GetSmaaArea( ends.y * ( begin / middle - 1.0 ), ends.y * ( ( start + 1.0 ) / middle - 1.0 ), start + 1.0 - begin );
    }

    if ( ends.x * ends.y > 0.0 ) {
        float share = saturate( length / kSmaaSmoothDistance );
        first = lerp( 0.5 * sqrt( 2.0 * first ), first, share );
        second = lerp( 0.5 * sqrt( 2.0 * second ), second, share );
    }

    return first + second;
}

/** The height of an end with edges on the far side ( x ) and on this one ( y ). */
float GetSmaaEnd( bool2 crossing ) {
    return crossing.x == crossing.y ? 0.0 : crossing.x ? 0.5 : -0.5;
}

/** For the edge between a pixel and the one across it: how much of that one this one takes, then the reverse. */
float2 GetSmaaLineWeights( Texture2D<float4> edges, SmaaAxis axis, int2 pixel, int2 last ) {
    int2 steps = int2( 0 );
    bool2 near = GetSmaaCrossing( edges, axis, pixel, last );

    while ( steps.x < kSmaaMaxSteps && !any( near ) && HasSmaaEdge( edges, pixel - axis.mAlong * ( steps.x + 1 ), last, axis.mLine ) ) {
        ++steps.x;
        near = GetSmaaCrossing( edges, axis, pixel - axis.mAlong * steps.x, last );
    }

    bool2 far = GetSmaaCrossing( edges, axis, pixel + axis.mAlong, last );

    while ( steps.y < kSmaaMaxSteps && !any( far ) && HasSmaaEdge( edges, pixel + axis.mAlong * ( steps.y + 1 ), last, axis.mLine ) ) {
        ++steps.y;
        far = GetSmaaCrossing( edges, axis, pixel + axis.mAlong * ( steps.y + 1 ), last );
    }

    float2 ends = float2( GetSmaaEnd( near ), GetSmaaEnd( far ) );

    // An end with edges on both sides goes to where the other one doesn't.
    if ( all( near ) ) {
        ends.x = -ends.y;
    }
    if ( all( far ) ) {
        ends.y = -ends.x;
    }
    if ( all( near ) && all( far ) ) {
        ends = float2( 0.0 );
    }

    if ( ends.x == 0.0 && ends.y == 0.0 ) {
        return float2( 0.0 );
    }

    float2 areas = GetSmaaCoverage( ends, steps );

    // Edges that go on past the end belong to a corner, not to a slope.
    float2 nearest = float2( steps.x <= steps.y ? 1.0 : 0.0, steps.y <= steps.x ? 1.0 : 0.0 );
    nearest *= ( 1.0 - kSmaaCornerRounding ) / ( nearest.x + nearest.y );
    int2 nearPixel = pixel - axis.mAlong * steps.x;
    int2 farPixel = pixel + axis.mAlong * ( steps.y + 1 );
    float2 kept = float2( 1.0 );
    kept.x -= nearest.x * ( HasSmaaEdge( edges, nearPixel + axis.mAcross, last, axis.mCross ) ? 1.0 : 0.0 );
    kept.x -= nearest.y * ( HasSmaaEdge( edges, farPixel + axis.mAcross, last, axis.mCross ) ? 1.0 : 0.0 );
    kept.y -= nearest.x * ( HasSmaaEdge( edges, nearPixel - 2 * axis.mAcross, last, axis.mCross ) ? 1.0 : 0.0 );
    kept.y -= nearest.y * ( HasSmaaEdge( edges, farPixel - 2 * axis.mAcross, last, axis.mCross ) ? 1.0 : 0.0 );

    return areas * saturate( kept );
}

/** xy for the edge above a pixel, zw for the one to its left. */
float4 GetSmaaWeights( Texture2D<float4> edges, int2 pixel, int2 last ) {
    float2 own = LoadSmaaEdges( edges, pixel, last );
    float4 weights = float4( 0.0 );

    if ( own.y > 0.5 ) {
        weights.xy = GetSmaaLineWeights( edges, GetSmaaRow(), pixel, last );
    }
    if ( own.x > 0.5 ) {
        weights.zw = GetSmaaLineWeights( edges, GetSmaaColumn(), pixel, last );
    }

    return weights;
}

float4 LoadSmaaWeights( Texture2D<float4> weights, int2 pixel, int2 last ) {
    return any( pixel > last ) ? float4( 0.0 ) : weights.Load( int3( pixel, 0 ) );
}

/** The picture with each pixel mixed with the neighbors its edges say. Mixes light, not its sRGB code. */
float4 BlendSmaa( Texture2D<float4> color, Texture2D<float4> weights, int2 pixel, int2 last, bool isSrgb ) {
    float4 own = LoadSmaaWeights( weights, pixel, last );
    float2 rows = float2( own.x, LoadSmaaWeights( weights, pixel + int2( 0, 1 ), last ).y );
    float2 columns = float2( own.z, LoadSmaaWeights( weights, pixel + int2( 1, 0 ), last ).w );
    float4 center = color.Load( int3( pixel, 0 ) );

    if ( rows.x + rows.y + columns.x + columns.y < kSmaaSmallestWeight ) {
        return center;
    }

    bool isColumn = max( columns.x, columns.y ) > max( rows.x, rows.y );
    float2 shares = isColumn ? columns : rows;
    int2 step = isColumn ? int2( 1, 0 ) : int2( 0, 1 );
    float3 before = color.Load( int3( max( pixel - step, int2( 0 ) ), 0 ) ).rgb;
    float3 after = color.Load( int3( min( pixel + step, last ), 0 ) ).rgb;
    float3 middle = center.rgb;

    if ( isSrgb ) {
        before = DecodeSrgb( before );
        after = DecodeSrgb( after );
        middle = DecodeSrgb( middle );
    }

    float3 mixed = ( shares.x * lerp( middle, before, shares.x ) + shares.y * lerp( middle, after, shares.y ) ) / ( shares.x + shares.y );
    return float4( isSrgb ? EncodeSrgb( mixed ) : mixed, center.a );
}
