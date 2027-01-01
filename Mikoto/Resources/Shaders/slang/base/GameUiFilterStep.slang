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

// Filters and composites a UI layer ( GameUiReplay ). Colours are premultiplied throughout, and
// a source outside its bounds counts as transparent for blurs and shadows.

#pragma once

#include "GameUi_Clip.slang"

// GameUiFilterParameters::mMode, as GameUiReplay::FilterMode.
static const uint kGameUiFilterColor = 0; // copy, through a colour matrix if there is one
static const uint kGameUiFilterBlur = 1;
static const uint kGameUiFilterShadow = 2;
static const uint kGameUiFilterMask = 3;

struct GameUiFilter {
    float4x4 mMatrix;// applied to a premultiplied colour, so its constant column scales with alpha
    float4 mColor;   // a shadow's, premultiplied
    float2 mOffset;
    float mSigma;
    uint mKind;
};

// What a step does with its source, from where in the target.
struct GameUiFilterStep {
    float4 mBounds;   // source pixels that may be read
    float2 mScale;    // source position of a target pixel: pixel * scale + offset
    float2 mOffset;
    float2 mDirection;// a blur's, one axis
    float mSigma;
    uint mMode;
    uint mClipLevel;
    bool mHasFilter;
    GameUiFilter mFilter;
};

static const int kMaxBlurRadius = 9;
static const float kBlurRadiusSigmas = 3.0;
static const uint kGameUiFilterCorners = 6;

// The two triangles of a step's rectangle, in the target's pixels.
float4 GetGameUiFilterCorner( uint vertexID, float4 rectangle, float2 targetSize ) {
    static const float2 corners[kGameUiFilterCorners] = { float2( 0, 0 ), float2( 1, 0 ), float2( 1, 1 ), float2( 0, 0 ), float2( 1, 1 ), float2( 0, 1 ) };
    float2 pixel = lerp( rectangle.xy, rectangle.zw, corners[vertexID] );

    return float4( pixel / targetSize * float2( 2, -2 ) + float2( -1, 1 ), 0, 1 );
}

float4 SampleGameUiSource( GameUiFilterStep step, Texture2D source, SamplerState sampler, float2 position ) {
    float2 size;
    source.GetDimensions( size.x, size.y );

    // Half a texel in from the edge, so a filtered read never takes what lies outside.
    float2 inside = clamp( position, step.mBounds.xy + 0.5, max( step.mBounds.zw - 0.5, step.mBounds.xy + 0.5 ) );

    return source.SampleLevel( sampler, inside / size, 0 );
}

float4 SampleGameUiBounded( GameUiFilterStep step, Texture2D source, SamplerState sampler, float2 position ) {
    bool inside = all( position >= step.mBounds.xy ) && all( position < step.mBounds.zw );

    return inside ? SampleGameUiSource( step, source, sampler, position ) : float4( 0 );
}

// A Gaussian along one axis: w( i ) = exp( -i^2 / ( 2 sigma^2 ) ), normalized, over three sigmas.
// Wide blurs run on a smaller image, so the radius stays short ( GameUiReplay::Blur ).
float4 BlurGameUiSource( GameUiFilterStep step, Texture2D source, SamplerState sampler, float2 position ) {
    int radius = min( int( ceil( step.mSigma * kBlurRadiusSigmas ) ), kMaxBlurRadius );
    float4 sum = 0;
    float total = 0;

    for ( int i = -radius; i <= radius; ++i ) {
        float weight = exp( -float( i * i ) / ( 2 * step.mSigma * step.mSigma ) );
        sum += SampleGameUiBounded( step, source, sampler, position + step.mDirection * i ) * weight;
        total += weight;
    }

    return sum / total;
}

// @param second The mask image, or the clip mask when compositing.
float4 ApplyGameUiFilter( GameUiFilterStep step, Texture2D source, Texture2D second, SamplerState sampler, float2 target ) {
    float2 position = target * step.mScale + step.mOffset;

    if ( step.mMode == kGameUiFilterBlur ) {
        return BlurGameUiSource( step, source, sampler, position );
    }

    if ( step.mMode == kGameUiFilterMask ) {
        return SampleGameUiSource( step, source, sampler, position ) * second.Load( int3( int2( position ), 0 ) ).a;
    }

    if ( step.mMode == kGameUiFilterShadow ) {
        return step.mFilter.mColor * SampleGameUiBounded( step, source, sampler, position ).a;
    }

    if ( !IsInsideGameUiClip( second, step.mClipLevel, target ) ) {
        discard;
    }

    float4 color = SampleGameUiSource( step, source, sampler, position );

    return step.mHasFilter ? saturate( mul( step.mFilter.mMatrix, color ) ) : color;
}
