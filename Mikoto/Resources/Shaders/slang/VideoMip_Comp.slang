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

// One level of a video frame's mip chain: each texel is the average of the 2 x 2 texels above
// it, taken with one bilinear tap at their shared corner. The frame holds gamma-encoded colour,
// so the average happens in linear light: decode with the 2.2 gamma, average, encode again.

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"

MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) outputs;

// Mirrors mediaplayer::PictureMipParameters ( MediaPlayer/Video/ScreenPicture.hh ).
struct Parameters {
    float2 mInverseSize;// 1 / this level's size
    uint mSource;       // the level above ( its mip 0 )
    uint mTarget;
    uint mSampler;      // linear clamp
    uint3 mPadding;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

static const float kMaterialGamma = 2.2;

[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 pixel : SV_DispatchThreadID ) {
    const float2 uv = ( float2( pixel.xy ) + 0.5 ) * parameters.mInverseSize;

    if ( any( uv > 1.0 ) ) {
        return;
    }

    // Four taps at the quarter points average the 2 x 2 block even when the source size is odd.
    const float2 quarter = 0.25 * parameters.mInverseSize;
    Texture2D<float4> source = textures[parameters.mSource];
    SamplerState sampleState = samplers[parameters.mSampler];

    float3 sum = 0.0;
    sum += pow( source.SampleLevel( sampleState, uv + float2( -quarter.x, -quarter.y ), 0.0 ).rgb, kMaterialGamma );
    sum += pow( source.SampleLevel( sampleState, uv + float2( quarter.x, -quarter.y ), 0.0 ).rgb, kMaterialGamma );
    sum += pow( source.SampleLevel( sampleState, uv + float2( -quarter.x, quarter.y ), 0.0 ).rgb, kMaterialGamma );
    sum += pow( source.SampleLevel( sampleState, uv + float2( quarter.x, quarter.y ), 0.0 ).rgb, kMaterialGamma );

    outputs[parameters.mTarget][pixel.xy] = float4( pow( sum * 0.25, 1.0 / kMaterialGamma ), 1.0 );
}
