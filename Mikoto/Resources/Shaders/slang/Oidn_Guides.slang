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

// OIDN's guides ( OidnDenoiser ): the first surface's color, matte and mirrored light together so metals
// have one too, and its normal. Guides that come frame by frame are averaged like the picture they
// belong to; w = 1 takes them as they are.

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"

struct Parameters {
    uint mDiffuse;
    uint mSpecular;
    uint mNormal;
    uint mOutputAlbedo;
    uint mOutputNormal;
    uint mWidth;
    uint mHeight;
    float mWeight;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;

void Average( uint image, uint2 pixel, float3 value ) {
    float3 previous = parameters.mWeight >= 1.0 ? value : images[image][pixel].rgb;
    images[image][pixel] = float4( lerp( previous, value, parameters.mWeight ), 1.0 );
}

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( thread.x >= parameters.mWidth || thread.y >= parameters.mHeight ) {
        return;
    }

    int3 texel = int3( thread.xy, 0 );
    float3 albedo = textures[parameters.mDiffuse].Load( texel ).rgb + textures[parameters.mSpecular].Load( texel ).rgb;
    Average( parameters.mOutputAlbedo, thread.xy, saturate( albedo ) );
    Average( parameters.mOutputNormal, thread.xy, textures[parameters.mNormal].Load( texel ).xyz );
}
