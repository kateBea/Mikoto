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


// Where light was worked out for one pixel of four, green, and where for every one, red ( base/ShadingRate.slang ).

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/SurfaceTiles.slang"

struct Parameters {
    uint mRates;
    uint mWidth;// of the view
    uint mHeight;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;

static const float3 kNothing = float3( 0.03 );
static const float3 kShared = float3( 0.10, 0.62, 0.25 );
static const float3 kWhole = float3( 0.60, 0.12, 0.08 );

[shader( "fragment" )]
float4 main( float2 uv : TEXCOORD0 ) : SV_Target0 {
    int2 pixel = int2( uv * float2( parameters.mWidth, parameters.mHeight ) );
    float2 rate = textures[parameters.mRates].Load( int3( pixel / int( kSurfaceTileSize ), 0 ) ).rg;
    return float4( rate.x > 0.5 ? kShared : rate.y > 0.5 ? kWhole : kNothing, 1.0 );
}
