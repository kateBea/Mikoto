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

// The pages of the sun's virtual shadow map that each pixel looks up: a color per level, shaded per page. Pages that are drawn
// this frame are red, and where none is there yet it is black.

#include "base/Camera_Helpers.slang"
#include "base/DebugColor_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "base/ShadowPages.slang"

struct Parameters {
    uint64_t mFrame;
    uint64_t mCamera;
    uint mDepth;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) depths;

static const float3 kDrawnColor = float3( 0.9, 0.1, 0.08 );
static const float kDarkestPage = 0.55;

[shader( "fragment" )]
float4 main( float2 uv : TEXCOORD0 ) : SV_Target0 {
    uint width;
    uint height;
    depths[parameters.mDepth].GetDimensions( width, height );
    int3 pixel = int3( min( uint2( uv * float2( width, height ) ), uint2( width, height ) - 1 ), 0 );
    float depth = depths[parameters.mDepth].Load( pixel ).r;
    if ( depth >= 1.0 ) {
        return float4( 0.0, 0.0, 0.0, 1.0 );
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float3 world = CameraWorldFromDepth( camera, float2( uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0 ), depth );
    ShadowPagesHead head = LoadShadowPages( parameters.mFrame );
    float2 plane = GetShadowPlane( head, world );

    for ( uint level = GetShadowLevel( head, world ); level < head.mLevels; ++level ) {
        int2 page = int2( floor( plane / ( GetShadowTexel( head, level ) * float( kShadowPageSide ) ) ) );
        uint entry = LoadBufferValue<uint>( head.mTable, GetShadowTableIndex( level, page ) * sizeof( uint ) );

        if ( IsInShadowWindow( page, LoadShadowWindow( parameters.mFrame, level ) ) && ( entry & kShadowPageHereBit ) != 0 ) {
            uint hash = HashDebugId( uint( page.x ) * 0x9e3779b9u ^ uint( page.y ) * 0x85ebca6bu );
            float shade = lerp( kDarkestPage, 1.0, float( hash & 255u ) / 255.0 );
            return float4( ( ( entry & kShadowPageDrawnBit ) != 0 ? kDrawnColor : GetDebugColor( level + 1 ) ) * shade, 1.0 );
        }
    }

    return float4( 0.0, 0.0, 0.0, 1.0 );
}
