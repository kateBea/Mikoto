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

// Drawn characters ( base/AnimeLighting.slang ). The finished picture's surfaces are known here, so a face finds the
// hair beside it and gets its clean shadow, which no shadow map is fine enough for.

#include "base/LightingPass.slang"

// The hair's shadow falls this far beside the hair on a face, in metres, and always a little below it.
static const float kHairShadeReach = 0.016;
static const float kHairShadeDrop = 0.25;
static const float kHairShadeGap = 0.002;// that the hair is nearer, at least

struct NearbyHair : IFaceShade {
    CameraInfo mCamera;

    float GetHairLight( PbrPixel pixel, float3 toLight ) {
        float3 light = mul( ( float3x3 )mCamera.mViewMatrix, toLight );
        float distance = -pixel.mViewPosition.z;
        float w = mCamera.mProjection[3][2] * pixel.mViewPosition.z + mCamera.mProjection[3][3];
        float2 scale = 0.5 * mCamera.mScreenDimensions.xy * float2( mCamera.mProjection[0][0], -mCamera.mProjection[1][1] ) / max( w, 1e-3 );
        int2 beside = int2( pixel.mScreenPosition.xy + float2( light.x, max( light.y, kHairShadeDrop ) ) * kHairShadeReach * scale );

        if ( any( beside < 0 ) || any( beside >= int2( mCamera.mScreenDimensions.xy ) ) ) {
            return 1.0;
        }

        uint4 surface = surfaces[lightingParameters.mSurface].Load( int3( beside, 0 ) );
        bool isHair = HasSurface( surface ) && GetPackedSurfaceModel( surface ) == SurfaceModelAnime && GetPackedAnimePart( surface ) == AnimePartHair;
        float other = guides[lightingParameters.mDistance].Load( int3( beside, 0 ) ).r;
        return isHair && other < distance - kHairShadeGap && other > distance - kAnimeFaceReach * 2.0 ? 0.0 : 1.0;
    }

    float GetReach() {
        return kAnimeFaceReach;
    }
};

[shader( "compute" )]
[numthreads( kSurfaceTileSize, kSurfaceTileSize, 1 )]
void main( uint3 group : SV_GroupID, uint3 lane : SV_GroupThreadID ) {
    LightingFrame frame;
    CameraInfo camera;
    uint2 pixel;
    uint4 surface;
    if ( !GetTileSurface( group.xy, lane.xy, kLightingAnime, frame, camera, pixel, surface ) ) {
        return;
    }

    parameters = MakeDrawParameters( frame );
    PbrSurfacePoint point = UnpackSurface( surface, LoadGuideNormal( guides[lightingParameters.mNormal], int2( pixel ) ) );
    point.mAnime = MakePlainAnimePoint( GetPackedAnimePart( surface ) );

    if ( HasSurfaceLayers( surface ) ) {
        UnpackAnimeLayers( LoadBufferValue<PackedSurfaceLayers>( lightingParameters.mLayers, surface.w * sizeof( PackedSurfaceLayers ) ), point );
    }

    NearbyHair hair = { camera };
    FSOutput output = ( FSOutput )0;
    output.mColor = float4( LightAnimeSurface( GetSurfacePlace( camera, pixel ), camera, point, hair ), 1.0 );
    WriteLitPixel( pixel, output.mColor, output );
}
