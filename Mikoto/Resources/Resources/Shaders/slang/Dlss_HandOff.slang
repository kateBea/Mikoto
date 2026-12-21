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

// The hand-off to OIDN ( DlssModule ): DLSS RR's noisy input averaged while the view holds still.
// Each frame weighs its share of the samples gathered since the view changed, w = n_frame / n_total,
// so the result is the plain mean of every sample; w = 1 starts over.

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"

struct Parameters {
    uint mSource;
    uint mAccumulation;
    uint mWidth;
    uint mHeight;
    float mWeight;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( thread.x >= parameters.mWidth || thread.y >= parameters.mHeight ) {
        return;
    }

    float3 color = textures[parameters.mSource].Load( int3( thread.xy, 0 ) ).rgb;
    float3 previous = parameters.mWeight >= 1.0 ? color : images[parameters.mAccumulation][thread.xy].rgb;
    images[parameters.mAccumulation][thread.xy] = float4( lerp( previous, color, parameters.mWeight ), 1.0 );
}
