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
#include "ShadingRate.slang"
#include "SurfaceTiles.slang"

// LightingKind: the lists of the tiles. A tile with layers is lit whole by that shader.
static const uint kLightingBase = 0;
static const uint kLightingLayered = 1;
static const uint kLightingStylized = 2;
static const uint kLightingAnime = 3;
static const uint kLightingShared = 4;// everyday surfaces that take a neighbor's light ( base/ShadingRate.slang )
static const uint kLightingKindCount = 5;

// Neighbors this much nearer or farther, as a share of the distance, are another surface.
static const float kSameSurfaceTolerance = 0.02;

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

    uint mRateFlags;// kRate...Bit
    uint mPadding[2];
    float4x4 mPreviousViewProjection;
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
    uint mRateChange;// the last frame's ( ShadingRate_Comp ), read while sorting
    uint mRates;     // what sorting chose, for the debug view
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

// How the normal changes from a pixel to the one beside it, on the side that is more likely the same
// surface. Nothing across an edge.
float3 GetNormalChange( int2 pixel, int2 step, float3 normal, float distance ) {
    float before = guides[lightingParameters.mDistance].Load( int3( pixel - step, 0 ) ).r;
    float after = guides[lightingParameters.mDistance].Load( int3( pixel + step, 0 ) ).r;
    bool isBefore = abs( before - distance ) < abs( after - distance );

    if ( abs( ( isBefore ? before : after ) - distance ) > kSameSurfaceTolerance * distance ) {
        return float3( 0.0 );
    }

    return LoadGuideNormal( guides[lightingParameters.mNormal], isBefore ? pixel - step : pixel + step ) - normal;
}

// Whether the shader of a list lights a pixel of a tile in it.
bool IsLitBy( uint4 surface, uint kind ) {
    if ( !HasSurface( surface ) ) {
        return false;
    }

    uint model = GetPackedSurfaceModel( surface );
    return ( model == SurfaceModelAnime ) == ( kind == kLightingAnime ) && SurfaceStylized( model ) == ( kind == kLightingStylized );
}

PbrPixel GetSurfacePlace( CameraInfo camera, uint2 pixel ) {
    PbrPixel place;
    place.mViewPosition = LoadGuidePosition( guides[lightingParameters.mDistance], int2( pixel ), camera ).xyz;
    place.mWorldPosition = CameraWorldFromView( camera, place.mViewPosition );
    place.mScreenPosition = float4( float2( pixel ) + 0.5, guides[lightingParameters.mDepth].Load( int3( pixel, 0 ) ).r, 1.0 );
    return place;
}

FSOutput LightSurfacePixel( LightingFrame frame, CameraInfo camera, uint2 pixel, uint4 surface, uint kind ) {
    PbrSurfacePoint point = UnpackSurface( surface, LoadGuideNormal( guides[lightingParameters.mNormal], int2( pixel ) ) );
    if ( kind != kLightingBase && kind != kLightingShared && HasSurfaceLayers( surface ) ) {
        UnpackSurfaceLayers( LoadBufferValue<PackedSurfaceLayers>( lightingParameters.mLayers, surface.w * sizeof( PackedSurfaceLayers ) ), point );
    }

    if ( ( frame.mPrefilterMipLevelsAndSkybox & kPbrSoftGlintsBit ) != 0 ) {
        float distance = guides[lightingParameters.mDistance].Load( int3( pixel, 0 ) ).r;
        point.mOpenPbr.mSpecularRoughness = SoftenGlints( point.mOpenPbr.mSpecularRoughness,
            GetNormalChange( int2( pixel ), int2( 1, 0 ), point.mNormal, distance ), GetNormalChange( int2( pixel ), int2( 0, 1 ), point.mNormal, distance ) );
    }

    return LightPbrSurface( GetSurfacePlace( camera, pixel ), camera, point, 1.0 );
}

void WriteLitPixel( uint2 pixel, float4 color, FSOutput output ) {
    images[lightingParameters.mColor][pixel] = color;

    if ( lightingParameters.mSurfaceResponse != kInvalidTextureIndex ) {
        images[lightingParameters.mSurfaceResponse][pixel] = output.mSurfaceResponse;
        images[lightingParameters.mEnvironmentSpecular][pixel] = output.mEnvironmentSpecular;
    }
}

// The pixel a lane of a list's shader lights; false for the ones it leaves to others.
bool GetTileSurface( uint2 group, uint2 lane, uint kind, out LightingFrame frame, out CameraInfo camera, out uint2 pixel, out uint4 surface ) {
    frame = LoadBufferValue<LightingFrame>( lightingParameters.mFrame, 0 );
    camera = LoadBufferValue<CameraInfo>( frame.mCamera, 0 );
    pixel = 0;
    surface = 0;

    uint2 origin;
    if ( !GetSurfaceTilePixel( lightingParameters.mLists, kind, group, origin ) ) {
        return false;
    }

    pixel = origin + lane;
    if ( any( pixel >= uint2( camera.mScreenDimensions.xy ) ) ) {
        return false;
    }

    surface = surfaces[lightingParameters.mSurface].Load( int3( pixel, 0 ) );
    return IsLitBy( surface, kind );
}

void LightSurfaceTile( uint2 group, uint2 lane, uint kind ) {
    LightingFrame frame;
    CameraInfo camera;
    uint2 pixel;
    uint4 surface;
    if ( !GetTileSurface( group, lane, kind, frame, camera, pixel, surface ) ) {
        return;
    }

    parameters = MakeDrawParameters( frame );
    FSOutput output = LightSurfacePixel( frame, camera, pixel, surface, kind );
    WriteLitPixel( pixel, output.mColor, output );
}

/** Lights one pixel of a tile's four by four quads, and gives its light to the other three. */
void LightSurfaceQuad( uint2 group, uint lane ) {
    uint slot = ( group.y * kSurfaceTileRow + group.x ) * kRateTilesPerGroup + lane / kRateQuads;
    uint2 origin;
    if ( !GetSurfaceTileAt( lightingParameters.mLists, kLightingShared, slot, origin ) ) {
        return;
    }

    LightingFrame frame = LoadBufferValue<LightingFrame>( lightingParameters.mFrame, 0 );
    CameraInfo camera = LoadBufferValue<CameraInfo>( frame.mCamera, 0 );
    uint quad = lane % kRateQuads;
    origin += uint2( quad % kRateQuadsAcross, quad / kRateQuadsAcross ) * kRateQuadSide;

    uint2 chosen = origin + GetRateOffset( frame.mRateFlags );
    uint4 surface = surfaces[lightingParameters.mSurface].Load( int3( chosen, 0 ) );
    parameters = MakeDrawParameters( frame );
    FSOutput output = LightSurfacePixel( frame, camera, chosen, surface, kLightingShared );
    float3 light = output.mColor.rgb / GetSurfaceReflectance( surface );

    for ( uint index = 0; index < kRateQuadSide * kRateQuadSide; ++index ) {
        uint2 pixel = origin + uint2( index % kRateQuadSide, index / kRateQuadSide );
        WriteLitPixel( pixel, float4( light * GetSurfaceReflectance( surfaces[lightingParameters.mSurface].Load( int3( pixel, 0 ) ) ), output.mColor.a ), output );
    }
}
