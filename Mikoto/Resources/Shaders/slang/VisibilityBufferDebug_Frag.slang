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

// What the visibility buffer holds: a color for each object and a shade of it for each of its
// triangles. Terrain has no triangle numbers there, so it is one gray. The sky is black.

#include "base/Base.slang"
#include "base/DebugColor_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "base/VisibilityBuffer_Helpers.slang"

struct Parameters {
    uint mVisibility;
    uint mDepth;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<uint2> ) visibility;
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) depths;

static const float3 kTerrainColor = float3( 0.35 );
static const float kDarkestTriangle = 0.45;

[shader( "fragment" )]
float4 main( float2 uv : TEXCOORD0 ) : SV_Target0 {
    uint width;
    uint height;
    depths[parameters.mDepth].GetDimensions( width, height );
    const int3 pixel = int3( min( uint2( uv * float2( width, height ) ), uint2( width, height ) - 1 ), 0 );

    // Cleared pixels hold the first object's numbers; only the depth tells them apart.
    if ( depths[parameters.mDepth].Load( pixel ).r >= 1.0 ) {
        return float4( 0.0, 0.0, 0.0, 1.0 );
    }

    const uint2 packed = visibility[parameters.mVisibility].Load( pixel );

    if ( IsVisibilityForeign( packed ) ) {
        return float4( kTerrainColor, 1.0 );
    }

    const VisibilitySample visible = UnpackVisibility( packed );
    const float shade = float( HashDebugId( visible.mTriangle + 1 ) & 255u ) / 255.0;
    return float4( GetDebugColor( visible.mSlot + 1 ) * lerp( kDarkestTriangle, 1.0, shade ), 1.0 );
}
