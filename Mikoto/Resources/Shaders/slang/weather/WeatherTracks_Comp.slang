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

// How high snow may stand around the camera: what moves through it presses it down, and fresh snow fills the tracks
// again. The map holds heights in the world, so it needs to know nothing about the ground.
//
// Barre-Brisebois, "Deformable Snow Rendering in Batman: Arkham Origins", GDC 2014.
// https://www.gdcvault.com/play/1020379/Deformable-Snow-Rendering-in-Batman

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"

struct SnowPress {
    float4x4 mToShape;// from the world to metres around its middle
    float4 mShape;    // half its size; w: radius of its edges
};

struct Parameters {
    uint64_t mPresses;
    uint mPressCount;
    uint mOutput;
    float2 mMiddle;
    float2 mPreviousMiddle;
    float mHalfWidth;
    float mRise;   // metres the snow grows in this frame
    uint mIsReset;
    uint mPadding;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float> ) trackOutputs;

static const float kUntouched = 1e5;
static const float kDeepest = 2.0;// metres a body reaches down at most

// The lowest point of a body over a place, found by a few steps from below; kUntouched beside it.
float GetUnderside( SnowPress press, float2 place, float middle ) {
    float3 from = float3( place.x, middle - kDeepest, place.y );
    float travelled = 0.0;

    for ( uint step = 0; step < 24 && travelled < 2.0 * kDeepest; ++step ) {
        float3 q = abs( mul( press.mToShape, float4( from + float3( 0.0, travelled, 0.0 ), 1.0 ) ).xyz ) - press.mShape.xyz;
        float distance = length( max( q, 0.0 ) ) + min( max( q.x, max( q.y, q.z ) ), 0.0 ) - press.mShape.w;

        if ( distance < 0.005 ) {
            return from.y + travelled;
        }

        travelled += distance;
    }

    return kUntouched;
}

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint2 thread : SV_DispatchThreadID ) {
    uint side;
    uint height;
    trackOutputs[parameters.mOutput].GetDimensions( side, height );
    float width = 2.0 * parameters.mHalfWidth;

    // A texel stands for one place out of a grid of them; the one near the camera counts.
    float2 local = ( float2( thread ) + 0.5 ) / float( side ) * width;
    float2 place = local + width * round( ( parameters.mMiddle - local ) / width );
    bool isNew = parameters.mIsReset != 0 || any( abs( place - parameters.mPreviousMiddle ) > parameters.mHalfWidth );
    float top = isNew ? kUntouched : trackOutputs[parameters.mOutput][thread];
    top = top < 0.5 * kUntouched ? top + parameters.mRise : top;

    for ( uint index = 0; index < parameters.mPressCount; ++index ) {
        SnowPress press = LoadBufferValue<SnowPress>( parameters.mPresses, index * sizeof( SnowPress ) );
        // The transform is rigid: its middle is -R^T t.
        float3 shift = float3( press.mToShape[0][3], press.mToShape[1][3], press.mToShape[2][3] );
        float3 middle = -mul( shift, ( float3x3 )press.mToShape );

        if ( length( place - middle.xz ) < length( press.mShape.xyz ) + press.mShape.w ) {
            top = min( top, GetUnderside( press, place, middle.y ) );
        }
    }

    trackOutputs[parameters.mOutput][thread] = top;
}
