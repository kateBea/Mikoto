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

// Frosted backdrop of the renderer info overlay ( DebugModule ). The presented image is reduced
// by kBlurDownsample with a box filter, then blurred by a separable Gaussian in two passes:
//
//   g( x ) = exp( -x^2 / ( 2 sigma^2 ) ),   B( p ) = sum_{|x| <= r} g( x ) I( p + x e ) / sum g( x ),
//
// with e the pass axis, sigma = kBlurSigma and r = kBlurRadius texels of the reduced image. The
// panel samples the result, so the scene behind it stays visible but no longer competes with
// the overlay's text.

#include "base/Memory_Helpers.slang"

static const uint kBlurGroupSize = 8;
static const uint kBlurDownsample = 4;   // InfoOverlayBlur_Comp's reduction, mirrored in DebugModule.
static const int kBlurRadius = 6;
static const float kBlurSigma = 3.0;

static const uint kStageDownsample = 0;
static const uint kStageHorizontal = 1;
static const uint kStageVertical = 2;

struct Parameters {
    uint mSource;
    uint mTarget;
    uint2 mSize;// Of the reduced image.
    uint mStage;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) blurSources;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) blurTargets;

float4 LoadClamped( Texture2D<float4> source, int2 pixel, int2 limit ) {
    return source.Load( int3( clamp( pixel, int2( 0, 0 ), limit ), 0 ) );
}

[shader( "compute" )]
[numthreads( kBlurGroupSize, kBlurGroupSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( any( thread.xy >= parameters.mSize ) ) {
        return;
    }

    Texture2D<float4> source = blurSources[parameters.mSource];
    int2 pixel = int2( thread.xy );
    float4 sum = 0;

    if ( parameters.mStage == kStageDownsample ) {
        uint width;
        uint height;
        source.GetDimensions( width, height );
        int2 limit = int2( width, height ) - 1;

        for ( uint y = 0; y < kBlurDownsample; ++y ) {
            for ( uint x = 0; x < kBlurDownsample; ++x ) {
                sum += LoadClamped( source, pixel * int( kBlurDownsample ) + int2( x, y ), limit );
            }
        }

        blurTargets[parameters.mTarget][thread.xy] = sum / float( kBlurDownsample * kBlurDownsample );
        return;
    }

    int2 axis = parameters.mStage == kStageHorizontal ? int2( 1, 0 ) : int2( 0, 1 );
    int2 limit = int2( parameters.mSize ) - 1;
    float total = 0;

    for ( int offset = -kBlurRadius; offset <= kBlurRadius; ++offset ) {
        float weight = exp( -float( offset * offset ) / ( 2.0 * kBlurSigma * kBlurSigma ) );
        sum += LoadClamped( source, pixel + axis * offset, limit ) * weight;
        total += weight;
    }

    blurTargets[parameters.mTarget][thread.xy] = sum / total;
}
