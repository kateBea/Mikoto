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

// SMAA, pass three: the mix ( base/Smaa_Helpers.slang, renderer/SmaaModule ).

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/Smaa_Helpers.slang"

struct SmaaParameters {
    uint2 mSize;
    uint mColor;
    uint mWeights;
    uint mOutput;
    uint mIsSrgb;
};
MKT_DECLARE_PUSH_CONSTANT( SmaaParameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( any( thread.xy >= parameters.mSize ) ) {
        return;
    }

    int2 pixel = int2( thread.xy );
    int2 last = int2( parameters.mSize ) - 1;
    images[parameters.mOutput][pixel] = BlendSmaa( textures[parameters.mColor], textures[parameters.mWeights], pixel, last, parameters.mIsSrgb != 0 );
}
