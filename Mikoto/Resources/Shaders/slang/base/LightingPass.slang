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

// Lights the surfaces of the deferred path ( base/DeferredSurface.slang ), tile by tile, with the same
// code as the forward passes ( base/PbrShading.slang ). LightingBase_Comp, LightingLayered_Comp and
// LightingStylized_Comp share this; what only layers need folds away in the first.

#pragma once

#define MKT_PBR_COMPUTE
#define MKT_SSR_CAPTURE

#include "DeferredSurface.slang"
#include "PbrShading.slang"
#include "SurfaceTiles.slang"

// LightingKind: the lists of the tiles. A tile with layers is lit whole by that shader.
static const uint kLightingBase = 0;
static const uint kLightingLayered = 1;
static const uint kLightingStylized = 2;
static const uint kLightingKindCount = 3;

// What lighting needs besides descriptors ( LightingFrame in GeometryShadingModule.cc ).
struct LightingFrame {
    float4 mClearColor;
    uint64_t mScene;
    uint64_t mCamera;
    float mSsaoIntensity;
    uint mPrefilterMipLevelsAndSkybox;
    float mScaleIblAmbient;
    uint mShadowRecordCount;
    uint mClearBackground;
    uint mPadding[3];
};

struct LightingParameters {
    uint64_t mFrame;
    uint64_t mLayers;
    SurfaceTileLists mLists;
    uint mSurface;
    uint mDistance;
    uint mNormal;
    uint mDepth;
    uint mColor;              // storage images from here on
    uint mSurfaceResponse;    // 0xFFFFFFFF without screen-space reflections
    uint mEnvironmentSpecular;
    uint mRayIndirect;        // sampled again
    uint mRayDirect;
    uint mSsaoTextureID;
    uint mBrdfColorTargetID;
    uint mPrefilterCubeRtID;
    uint mIrradianceCubeRtID;
    uint mSamplerCubeID;
    uint mSamplerBasicID;
    uint mShadowInfoBufferID;
};

MKT_DECLARE_PUSH_CONSTANT( LightingParameters, lightingParameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<uint4> ) surfaces;
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) guides;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;

DrawParams MakeDrawParameters( LightingFrame frame ) {
    DrawParams result = ( DrawParams )0;
    result.mScene = frame.mScene;
    result.mCameraPtr = frame.mCamera;
    result.mSsaoIntensity = frame.mSsaoIntensity;
    result.mPrefilterMipLevelsAndSkybox = frame.mPrefilterMipLevelsAndSkybox;
    result.mScaleIblAmbient = frame.mScaleIblAmbient;
    result.mShadowRecordCount = frame.mShadowRecordCount;
    result.mRayIndirect = lightingParameters.mRayIndirect;
    result.mRayDirect = lightingParameters.mRayDirect;
    result.mSsaoTextureID = lightingParameters.mSsaoTextureID;
    result.mBrdfColorTargetID = lightingParameters.mBrdfColorTargetID;
    result.mPrefilterCubeRtID = lightingParameters.mPrefilterCubeRtID;
    result.mIrradianceCubeRtID = lightingParameters.mIrradianceCubeRtID;
    result.mSamplerCubeID = lightingParameters.mSamplerCubeID;
    result.mSamplerBasicID = lightingParameters.mSamplerBasicID;
    result.mShadowInfoBufferID = lightingParameters.mShadowInfoBufferID;
    return result;
}

// Whether the shader of a list lights a pixel of a tile in it.
bool IsLitBy( uint4 surface, uint kind ) {
    if ( !HasSurface( surface ) ) {
        return false;
    }

    return SurfaceStylized( GetPackedSurfaceModel( surface ) ) == ( kind == kLightingStylized );
}

void LightSurfaceTile( uint2 group, uint2 lane, uint kind ) {
    uint2 origin;
    if ( !GetSurfaceTilePixel( lightingParameters.mLists, kind, group, origin ) ) {
        return;
    }

    LightingFrame frame = LoadBufferValue<LightingFrame>( lightingParameters.mFrame, 0 );
    CameraInfo camera = LoadBufferValue<CameraInfo>( frame.mCamera, 0 );
    uint2 pixel = origin + lane;
    if ( any( pixel >= uint2( camera.mScreenDimensions.xy ) ) ) {
        return;
    }

    uint4 surface = surfaces[lightingParameters.mSurface].Load( int3( pixel, 0 ) );
    if ( !IsLitBy( surface, kind ) ) {
        return;
    }

    parameters = MakeDrawParameters( frame );

    PbrSurfacePoint point = UnpackSurface( surface, LoadGuideNormal( guides[lightingParameters.mNormal], int2( pixel ) ) );
    if ( kind != kLightingBase && HasSurfaceLayers( surface ) ) {
        UnpackSurfaceLayers( LoadBufferValue<PackedSurfaceLayers>( lightingParameters.mLayers, surface.w * sizeof( PackedSurfaceLayers ) ), point );
    }

    PbrPixel place;
    place.mViewPosition = LoadGuidePosition( guides[lightingParameters.mDistance], int2( pixel ), camera ).xyz;
    place.mWorldPosition = CameraWorldFromView( camera, place.mViewPosition );
    place.mScreenPosition = float4( float2( pixel ) + 0.5, guides[lightingParameters.mDepth].Load( int3( pixel, 0 ) ).r, 1.0 );

    FSOutput output = LightPbrSurface( place, camera, point, 1.0 );
    images[lightingParameters.mColor][pixel] = output.mColor;

    if ( lightingParameters.mSurfaceResponse != kInvalidTextureIndex ) {
        images[lightingParameters.mSurfaceResponse][pixel] = output.mSurfaceResponse;
        images[lightingParameters.mEnvironmentSpecular][pixel] = output.mEnvironmentSpecular;
    }
}
