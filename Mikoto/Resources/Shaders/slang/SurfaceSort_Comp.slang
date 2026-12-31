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

// Which kinds of materials each tile of 8 x 8 pixels shows ( base/SurfaceTiles.slang ), one group per
// tile. Pixels without a mesh, the sky's and the terrain's, are written here once and for all.

#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/Geometry_Helpers.slang"
#include "base/Material_Helpers.slang"
#include "base/SurfaceMaterials.slang"
#include "base/Lighting_Helpers.slang"
#include "base/VisibilityBuffer_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( SurfaceParameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<uint2> ) visibility;
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) depths;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<uint4> ) surfaces;

static const uint kNoSurfaceTexture = 0xFFFFFFFFu;

groupshared uint sKinds;

void WriteBackground( uint2 pixel ) {
    images[parameters.mDistance][pixel] = float4( 0.0 );
    images[parameters.mNormal][pixel] = float4( 0.0 );
    images[parameters.mColor][pixel] = float4( 0.0 );
    images[parameters.mEmissive][pixel] = float4( 0.0 );
    images[parameters.mContour][pixel] = float4( 0.0 );

    if ( parameters.mSurface != kNoSurfaceTexture ) {
        surfaces[parameters.mSurface][pixel] = uint4( 0 );
    }
}

[shader( "compute" )]
[numthreads( kSurfaceTileSize, kSurfaceTileSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID, uint3 group : SV_GroupID, uint lane : SV_GroupIndex ) {
    if ( lane == 0 ) {
        sKinds = 0;
    }
    GroupMemoryBarrierWithGroupSync();

    uint2 pixel = thread.xy;
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );

    if ( all( pixel < uint2( camera.mScreenDimensions.xy ) ) ) {
        float depth = depths[parameters.mDepth].Load( int3( pixel, 0 ) ).r;
        uint2 packed = visibility[parameters.mVisibility].Load( int3( pixel, 0 ) );

        if ( parameters.mDepthColor != kNoSurfaceTexture ) {
            images[parameters.mDepthColor][pixel] = depth >= 1.0 ? float4( 0.0, 0.0, 0.0, 1.0 )
                : GetDepthViewColor( LinearDepth( depth, camera.mPlanes.xy ), camera.mPlanes.xy );
        }

        if ( depth >= 1.0 || IsVisibilityForeign( packed ) ) {
            WriteBackground( pixel );
        }
        else {
            GeometryInstanceRecord instance = LoadGeometryInstanceRecord( LoadGeometryScene( parameters.mScene ), UnpackVisibility( packed ).mSlot );
            InterlockedOr( sKinds, 1u << GetSurfaceMaterialKind( LoadMaterial( parameters.mMaterials, instance.mMaterial ) ) );
        }
    }

    GroupMemoryBarrierWithGroupSync();

    if ( lane != 0 ) {
        return;
    }

    for ( uint kind = 0; kind < kSurfaceMaterialKindCount; ++kind ) {
        if ( ( sKinds & ( 1u << kind ) ) != 0 ) {
            AddSurfaceTile( parameters.mLists, kind, group.xy );
        }
    }
}
