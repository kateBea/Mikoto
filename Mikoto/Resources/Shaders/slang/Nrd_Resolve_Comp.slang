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

// NRD's picture averaged over frames ( NrdDenoiser ). Every frame looks through another point of the
// pixel, so the mean smooths edges and fine texture. The history is found where the surface was last
// frame; once anything moves, it is held to the colors around the pixel, so nothing leaves a trail.

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"

struct Parameters {
    float4x4 mReprojection; // this frame's clip space to the last one's
    float4 mDepthToClip;    // clip z = x * viewZ + y, clip w = z * viewZ + w
    uint mColor;
    uint mHistory;
    uint mViewDepth;
    uint mOutput;
    uint mSampler;
    uint mSize; // width | height << 16
    float mWeight; // the new frame's share
    uint mIsStill;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;
MKT_DECLARE_SAMPLERS samplers;

// Pixels without a surface for NRD hold a depth past its range; they move like something this far away.
static const float kBackgroundDepth = 100000.0;

float2 GetPreviousUv( uint2 pixel, float2 size ) {
    float4 terms = parameters.mDepthToClip;
    float depth = textures[parameters.mViewDepth].Load( int3( pixel, 0 ) ).x;
    if ( abs( depth ) > kBackgroundDepth ) {
        depth = terms.z > 0.0 ? kBackgroundDepth : -kBackgroundDepth;
    }

    float2 ndc = ( ( float2( pixel ) + 0.5 ) / size * 2.0 - 1.0 ) * float2( 1.0, -1.0 );
    float w = terms.z * depth + terms.w;
    float4 previous = mul( parameters.mReprojection, float4( ndc * w, terms.x * depth + terms.y, w ) );
    return previous.w > 0.0 ? previous.xy / previous.w * float2( 0.5, -0.5 ) + 0.5 : float2( -1.0 );
}

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint2 size = uint2( parameters.mSize & 0xffffu, parameters.mSize >> 16 );
    if ( any( thread.xy >= size ) ) {
        return;
    }

    int2 pixel = int2( thread.xy );
    float3 color = textures[parameters.mColor].Load( int3( pixel, 0 ) ).rgb;
    float weight = parameters.mWeight;
    float3 history = color;

    if ( parameters.mIsStill != 0 ) {
        history = textures[parameters.mHistory].Load( int3( pixel, 0 ) ).rgb;
    }
    else {
        float2 uv = GetPreviousUv( thread.xy, float2( size ) );
        if ( all( uv >= 0.0 ) && all( uv <= 1.0 ) ) {
            float3 darkest = color;
            float3 brightest = color;
            for ( int y = -1; y <= 1; ++y ) {
                for ( int x = -1; x <= 1; ++x ) {
                    int2 neighbor = clamp( pixel + int2( x, y ), int2( 0 ), int2( size ) - 1 );
                    float3 value = textures[parameters.mColor].Load( int3( neighbor, 0 ) ).rgb;
                    darkest = min( darkest, value );
                    brightest = max( brightest, value );
                }
            }
            history = clamp( textures[parameters.mHistory].SampleLevel( samplers[parameters.mSampler], uv, 0 ).rgb, darkest, brightest );
        }
    }

    images[parameters.mOutput][pixel] = float4( lerp( history, color, weight ), 1.0 );
}
