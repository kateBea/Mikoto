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

// Whether textures are as large as the picture needs them, one color per material: green has it all,
// yellow over orange to red misses one level to four or more. Gray materials have no streamed
// textures; landscape and sky are dark.

#include "base/Base.slang"
#include "base/Geometry_Helpers.slang"
#include "base/MaterialParameters.slang"
#include "base/Memory_Helpers.slang"
#include "base/VisibilityBuffer_Helpers.slang"
#include "base/DebugColor_Helpers.slang"

struct Parameters {
    uint64_t mScene;
    uint64_t mMaterials;
    uint mVisibility;
    uint mDepth;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<uint2> ) visibility;
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) depths;

static const float3 kNothingColor = float3( 0.05 );
static const float3 kWholeColor = float3( 0.35 );
static const float3 kCompleteColor = float3( 0.1, 0.65, 0.2 );
static const float3 kBehindColor = float3( 0.95, 0.8, 0.1 );
static const float3 kFarBehindColor = float3( 0.9, 0.05, 0.05 );
static const float kFarBehindLevels = 4.0;

// Neighbouring materials of one color stay apart.
static const float kDarkestMaterial = 0.7;

[shader( "fragment" )]
float4 main( float2 uv : TEXCOORD0 ) : SV_Target0 {
    uint width;
    uint height;
    depths[parameters.mDepth].GetDimensions( width, height );
    const int3 pixel = int3( min( uint2( uv * float2( width, height ) ), uint2( width, height ) - 1 ), 0 );
    const uint2 packed = visibility[parameters.mVisibility].Load( pixel );

    if ( depths[parameters.mDepth].Load( pixel ).r >= 1.0 || IsVisibilityForeign( packed ) ) {
        return float4( kNothingColor, 1.0 );
    }

    const uint materialIndex = LoadGeometryInstance( LoadGeometryScene( parameters.mScene ), UnpackVisibility( packed ).mSlot ).mMaterialIndex;
    const uint missing = LoadMaterial( parameters.mMaterials, materialIndex ).mMissingLevels;
    const float shade = lerp( kDarkestMaterial, 1.0, float( HashDebugId( materialIndex + 1 ) & 255u ) / 255.0 );

    float3 color = missing == 0 ? kWholeColor : kCompleteColor;
    if ( missing > 1 ) {
        color = lerp( kBehindColor, kFarBehindColor, saturate( float( missing - 2 ) / ( kFarBehindLevels - 1.0 ) ) );
    }
    return float4( color * shade, 1.0 );
}
