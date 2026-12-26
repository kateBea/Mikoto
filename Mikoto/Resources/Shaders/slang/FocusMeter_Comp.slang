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

// How far away the picture is around a camera's focus point ( FocusMeterModule ): the median of
// samples spread over a small disk. A median is always the distance of something that is there; a
// mean between a face and the wall behind it is not.

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"

struct Parameters {
    Pointer mOutput;  // one float: metres along the view axis, 0 where the point is on the sky
    float2 mPoint;    // 0..1 across the picture, from the top left
    float mRadius;    // a share of the picture's height
    float mNearPlane;
    float mFarPlane;
    uint mDepth;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;

static const uint kSamples = 32;
static const float kGoldenAngle = 2.39996323;

[shader( "compute" )]
[numthreads( 1, 1, 1 )]
void main() {
    uint width;
    uint height;
    textures[parameters.mDepth].GetDimensions( width, height );
    int2 last = int2( width, height ) - 1;

    float distances[kSamples];
    uint count = 0;

    for ( uint index = 0; index < kSamples; ++index ) {
        // Vogel's spiral: every sample stands for the same area.
        float radius = sqrt( ( float( index ) + 0.5 ) / float( kSamples ) ) * parameters.mRadius * float( height );
        float angle = float( index ) * kGoldenAngle;
        int2 pixel = int2( parameters.mPoint * float2( width, height ) + radius * float2( cos( angle ), sin( angle ) ) );
        float depth = textures[parameters.mDepth].Load( int3( clamp( pixel, int2( 0 ), last ), 0 ) ).r;
        if ( depth >= 1.0 ) {
            continue;
        }

        // d = n f / ( f - z ( f - n ) ), for the depth z from 0 near to 1 far; kept sorted.
        float distance = parameters.mNearPlane * parameters.mFarPlane / ( parameters.mFarPlane - depth * ( parameters.mFarPlane - parameters.mNearPlane ) );
        uint place = count++;
        while ( place > 0 && distances[place - 1] > distance ) {
            distances[place] = distances[place - 1];
            --place;
        }
        distances[place] = distance;
    }

    // Mostly sky: there is nothing to focus on.
    float result = count * 2 > kSamples ? distances[count / 2] : 0.0;
    StoreBufferValue( parameters.mOutput, 0, result );
}
