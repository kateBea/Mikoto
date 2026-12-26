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

// The kept picture back in the scene's color, sharpened ( renderer/TemporalModule ). A finer one is averaged
// down first.
//
// The sharpening is the last step of AMD's FidelityFX CAS and FSR 1, "RCAS": as strong as it can be without
// any channel leaving the range of its neighbors.
// https://gpuopen.com/fidelityfx-superresolution/

#include "base/Temporal_Helpers.slang"

struct OutputParameters {
    Pointer mFrame;
    uint mHistory;
    uint mColor;
};
MKT_DECLARE_PUSH_CONSTANT( OutputParameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;

// Beyond this the center would weigh nothing.
static const float kStrongestLobe = 0.1875;
static const float kSmallestRange = 1e-4;

float3 LoadPixel( TemporalFrame frame, int2 pixel ) {
    int scale = int( frame.mHistorySize.x / frame.mSize.x );
    int2 first = clamp( pixel, int2( 0 ), int2( frame.mSize ) - 1 ) * scale;
    float3 sum = float3( 0.0 );

    for ( int y = 0; y < scale; ++y ) {
        for ( int x = 0; x < scale; ++x ) {
            sum += CompressColor( textures[parameters.mHistory].Load( int3( first + int2( x, y ), 0 ) ).rgb, frame.mExposure );
        }
    }

    return sum / float( scale * scale );
}

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    TemporalFrame frame = LoadBufferValue<TemporalFrame>( parameters.mFrame, 0 );
    int2 pixel = int2( thread.xy );
    if ( any( thread.xy >= frame.mSize ) ) {
        return;
    }

    float3 center = LoadPixel( frame, pixel );
    float3 result = center;

    if ( frame.mSharpness > 0.0 ) {
        float3 up = LoadPixel( frame, pixel - int2( 0, 1 ) );
        float3 left = LoadPixel( frame, pixel - int2( 1, 0 ) );
        float3 right = LoadPixel( frame, pixel + int2( 1, 0 ) );
        float3 down = LoadPixel( frame, pixel + int2( 0, 1 ) );

        float3 lowest = min( min( up, left ), min( right, down ) );
        float3 highest = max( max( up, left ), max( right, down ) );
        float3 toBlack = min( lowest, center ) / max( 4.0 * highest, kSmallestRange );
        float3 toWhite = ( 1.0 - max( highest, center ) ) / min( 4.0 * lowest - 4.0, -kSmallestRange );
        float3 lobes = max( -toBlack, toWhite );
        float lobe = clamp( GetLargestChannel( lobes ), -kStrongestLobe, 0.0 ) * frame.mSharpness;

        result = ( center + lobe * ( up + left + right + down ) ) / ( 1.0 + 4.0 * lobe );
    }

    images[parameters.mColor][pixel] = float4( ExpandColor( result, frame.mExposure ), 1.0 );
}
