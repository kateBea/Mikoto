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
// it. The frame holds gamma-encoded colour,
// so the average happens in linear light: decode with the 2.2 gamma, average, encode again.

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"

MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) levels;

// Mirrors mediaplayer::PictureMipParameters ( MediaPlayer/Video/ScreenPicture.hh ).
struct Parameters {
    float2 mInverseSize;// 1 / this level's size
    float2 mSourceSize;
    uint mSource;       // the level above
    uint mTarget;
    uint2 mPadding;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

static const float kMaterialGamma = 2.2;

[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 pixel : SV_DispatchThreadID ) {
    const float2 uv = ( float2( pixel.xy ) + 0.5 ) * parameters.mInverseSize;

    if ( any( uv > 1.0 ) ) {
        return;
    }

    // The texels at the quarter points: the 2 x 2 block, and the nearest ones where the source size is odd.
    const float2 quarter = 0.25 * parameters.mInverseSize;
    float3 sum = 0.0;

    for ( uint corner = 0; corner < 4; ++corner ) {
        const float2 side = float2( ( corner & 1 ) != 0 ? 1.0 : -1.0, ( corner & 2 ) != 0 ? 1.0 : -1.0 );
        sum += pow( levels[parameters.mSource][uint2( ( uv + side * quarter ) * parameters.mSourceSize )].rgb, kMaterialGamma );
    }

    levels[parameters.mTarget][pixel.xy] = float4( pow( sum * 0.25, 1.0 / kMaterialGamma ), 1.0 );
}
