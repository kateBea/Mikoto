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

// Takes small, very bright highlights out of the gather and lists them as sprites. A gather samples
// too sparsely to turn a few bright pixels into an even disk; a sprite draws the disk itself.

#include "base/DepthOfField.slang"

// Smallest half-resolution blur worth a sprite: from here on the full-resolution gather leaves the
// pixel to the layers, so its light doesn't show twice.
static const float kMinimumSpriteRadius = 0.5 * float( kDofFocusReach );

// A highlight is what exceeds this many times its surroundings, sampled this far away.
static const float kHighlightContrast = 2.0;
static const float kSurroundingsReach = 4.0;
static const uint kSurroundingsTaps = 8;

// Spread over its disk, a highlight has to add this much of the surroundings' light to be seen.
// Sprites fade in up to twice as much, so none pops.
static const float kVisibleShare = 0.02;
static const float kDarkestSurroundings = 1.0e-5;

// Full-resolution pixels whose CoC differs by less than this share belong to one highlight.
static const float kSameBlur = 0.1;

struct Parameters {
    Pointer mFrame;
    Pointer mArguments;// one indirect draw per layer, then one counter per layer
    Pointer mSprites;
    uint mColor;// full resolution
    uint mDepth;
    uint mInput;// half-resolution colour and CoC
    uint mOutput;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

static const uint kDrawWords = 4;
static const uint kInstanceCountWord = 1;
static const uint kCounterWord = 2 * kDrawWords;

// The light of the highlight inside a half-resolution pixel. Half-resolution colour is that of one
// layer alone, so a lamp covering a quarter of the pixel would shine four times too bright, with the
// blur of whatever the pixel's layer is. Here the brightest full-resolution pixel gives the blur, and
// those as blurred give their share of the light and its centre.
DofSprite GetHighlight( int2 halfPixel, DofFrame frame ) {
    float4 samples[kBilinearTapCount];
    uint brightest = 0;

    for ( uint index = 0; index < kBilinearTapCount; ++index ) {
        int2 source = halfPixel * 2 + int2( index & 1, index >> 1 );
        samples[index] = float4( DofClampColor( DofLoad( parameters.mColor, source ).rgb ), 0.5 * GetFullCoC( DofLoad( parameters.mDepth, source ).x, frame ) );
        brightest = GetLuminance( samples[index].rgb ) > GetLuminance( samples[brightest].rgb ) ? index : brightest;
    }

    float coc = samples[brightest].a;
    float3 light = 0.0;
    float2 center = 0.0;
    float total = 0.0;

    for ( uint index = 0; index < kBilinearTapCount; ++index ) {
        float similarity = saturate( 1.0 - abs( samples[index].a - coc ) / max( kSameBlur * abs( coc ), kDofFocusRadius ) );
        float luminance = GetLuminance( samples[index].rgb ) * similarity;
        light += samples[index].rgb * similarity / float( kBilinearTapCount );
        center += ( float2( index & 1, index >> 1 ) + 0.5 ) * 0.5 * luminance;
        total += luminance;
    }

    DofSprite sprite;
    sprite.mColor = float4( light, 0.0 );
    sprite.mCenter = float4( float2( halfPixel ) + center / max( total, 1e-6 ), coc, 0.0 );
    return sprite;
}

// Adds a sprite to a layer's list; false when the list is full.
bool AddSprite( DofFrame frame, uint layer, DofSprite sprite ) {
    uint slot = InterlockedAddBufferUint( parameters.mArguments, ( kCounterWord + layer ) * sizeof( uint ), 1 );

    if ( slot >= frame.mSpriteCapacity ) {
        return false;
    }

    InterlockedAddBufferUint( parameters.mArguments, ( layer * kDrawWords + kInstanceCountWord ) * sizeof( uint ), 1 );
    StoreBufferValue<DofSprite>( parameters.mSprites, ( layer * frame.mSpriteCapacity + slot ) * sizeof( DofSprite ), sprite );
    return true;
}

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    DofFrame frame = LoadBufferValue<DofFrame>( parameters.mFrame, 0 );

    if ( any( thread.xy >= uint2( frame.mHalfWidth, frame.mHalfHeight ) ) ) {
        return;
    }

    float4 center = DofLoad( parameters.mInput, int2( thread.xy ) );
    float radius = abs( center.a );
    float share = 0.0;

    if ( frame.mSpriteCapacity > 0 && radius >= kMinimumSpriteRadius ) {
        float surroundings = 0.0;

        for ( uint tap = 0; tap < kSurroundingsTaps; ++tap ) {
            float angle = 2.0 * kAperturePi * float( tap ) / float( kSurroundingsTaps );
            int2 offset = int2( round( kSurroundingsReach * float2( cos( angle ), sin( angle ) ) ) );
            surroundings += GetLuminance( DofLoad( parameters.mInput, int2( thread.xy ) + offset ).rgb ) / float( kSurroundingsTaps );
        }

        float luminance = GetLuminance( center.rgb );
        float excess = max( luminance - kHighlightContrast * surroundings, 0.0 );
        float spread = excess / ( kAperturePi * radius * radius * frame.mApertureArea );
        share = excess / max( luminance, 1e-6 ) * smoothstep( kVisibleShare, 2.0 * kVisibleShare, spread / max( surroundings, kDarkestSurroundings ) );

        if ( share > 0.0 ) {
            DofSprite sprite = GetHighlight( int2( thread.xy ), frame );
            sprite.mColor *= share;

            // Nothing to draw where the light itself is in focus. With no room left, the light stays
            // in the gather: none is lost.
            if ( abs( sprite.mCenter.z ) < 1.0 || !AddSprite( frame, sprite.mCenter.z < 0.0 ? kDofForeground : kDofBackground, sprite ) ) {
                share = 0.0;
            }
        }
    }

    dofOutputs[parameters.mOutput][thread.xy] = float4( center.rgb * ( 1.0 - share ), center.a );
}
