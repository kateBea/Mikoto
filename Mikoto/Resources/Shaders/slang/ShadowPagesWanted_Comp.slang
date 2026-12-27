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

// Which pages of the sun's virtual shadow map the picture needs: those that its pixels look up.

#include "base/Camera_Helpers.slang"
#include "base/DepthSurface.slang"
#include "base/Memory_Helpers.slang"
#include "base/ShadowPages.slang"

struct Parameters {
    uint64_t mFrame;
    uint64_t mCamera;
    uint mDepth;
    uint mMeshDistance;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;

// A pixel this close to a page's border, in pages, wants the page behind it too: its rays may cross over.
static const float kBorder = 0.125;

void Want( ShadowPagesHead head, uint level, int2 page, int2 window ) {
    if ( IsInShadowWindow( page, window ) ) {
        uint offset = GetShadowTableIndex( level, page ) * sizeof( uint );

        // Most pixels want what others wanted before.
        if ( LoadRWBufferValue<uint>( head.mWanted, offset ) == 0 ) {
            StoreBufferValue<uint>( head.mWanted, offset, 1u );
        }
    }
}

[shader( "compute" )]
[numthreads( 8, 8, 1 )]
void main( uint2 pixel : SV_DispatchThreadID ) {
    uint width;
    uint height;
    textures[parameters.mDepth].GetDimensions( width, height );
    if ( pixel.x >= width || pixel.y >= height ) {
        return;
    }

    float depth = textures[parameters.mDepth].Load( int3( pixel, 0 ) ).r;
    if ( depth >= 1.0 ) {
        return;
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    int2 size = int2( width, height );
    float3 view = CameraViewFromDepth( camera, GetPixelNdc( int2( pixel ), size ), depth );
    if ( -view.z >= kFarSurface ) {
        float distance = LoadSurfaceDistance( textures[parameters.mDepth], textures[parameters.mMeshDistance], int2( pixel ), camera );
        view = GetGuidePosition( camera, int2( pixel ), float2( size ), distance );
    }

    float3 world = CameraWorldFromView( camera, view );

    ShadowPagesHead head = LoadShadowPages( parameters.mFrame );
    uint level = GetShadowLevel( head, world );
    int2 window = LoadShadowWindow( parameters.mFrame, level );
    float2 place = GetShadowPlane( head, world ) / ( GetShadowTexel( head, level ) * float( kShadowPageSide ) );
    int2 page = int2( floor( place ) );
    float2 inside = place - floor( place );
    int2 side = int2( inside.x < kBorder ? -1 : inside.x > 1.0 - kBorder ? 1 : 0, inside.y < kBorder ? -1 : inside.y > 1.0 - kBorder ? 1 : 0 );

    Want( head, level, page, window );
    if ( side.x != 0 ) {
        Want( head, level, page + int2( side.x, 0 ), window );
    }

    if ( side.y != 0 ) {
        Want( head, level, page + int2( 0, side.y ), window );
    }

    if ( all( side != 0 ) ) {
        Want( head, level, page + side, window );
    }
}
