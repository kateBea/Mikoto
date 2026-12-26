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

// The picture a view shows ( DenoiserModule ): the denoiser's, blended over to the one for still pictures while the
// view stands still, and another one left of a line when two are compared. Pictures of any size cover
// the whole view.

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"

struct Parameters {
    uint mPicture;
    uint mStill;
    uint mCompared;
    uint mOutput;
    uint mSampler;
    uint mWidth;
    uint mHeight;
    float mStillWeight;
    float mLine;// what is left of it shows mCompared; zero shows none
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;
MKT_DECLARE_SAMPLERS samplers;

float3 Sample( uint picture, float2 uv ) {
    return textures[picture].SampleLevel( samplers[parameters.mSampler], uv, 0.0 ).rgb;
}

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( thread.x >= parameters.mWidth || thread.y >= parameters.mHeight ) {
        return;
    }

    float2 uv = ( float2( thread.xy ) + 0.5 ) / float2( parameters.mWidth, parameters.mHeight );
    float3 color;

    if ( uv.x < parameters.mLine ) {
        color = Sample( parameters.mCompared, uv );
    }
    else {
        color = Sample( parameters.mPicture, uv );

        if ( parameters.mStillWeight > 0.0 ) {
            color = lerp( color, Sample( parameters.mStill, uv ), parameters.mStillWeight );
        }
    }

    images[parameters.mOutput][thread.xy] = float4( color, 1.0 );
}
