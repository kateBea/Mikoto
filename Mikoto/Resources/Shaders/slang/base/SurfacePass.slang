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

// The material of each pixel a mesh covers ( SurfaceModule.hh ), from the triangle the depth passes
// kept: its three vertices are fetched, skinned and moved again exactly as those passes did, and
// interpolated with analytic barycentric derivatives. Writes what raster leaves for later passes
// ( base/SurfaceGuides.slang ) and, for the deferred path, everything its lighting needs
// ( base/DeferredSurface.slang ).
//
// SurfacePlain_Comp and SurfaceGraph_Comp share this: materials without a graph are most of a scene
// and get a shader without the interpreter.

#pragma once

#define MKT_PBR_COMPUTE

#include "Animation_Helpers.slang"
#include "DeferredSurface.slang"
#include "Geometry_Helpers.slang"
#include "PbrShading.slang"
#include "SurfaceMaterials.slang"
#include "SurfaceTiles.slang"
#include "VisibilityBuffer_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( SurfaceParameters, surfaceParameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<uint2> ) visibilityIds;
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) depths;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<uint4> ) surfaces;

struct ReconstructedPoint {
    FSInput mInput;
    PbrSurfaceDerivatives mDerivatives;
};

// Screen derivative of normalize( n ) from the derivative of n.
float3 NormalizedDerivative( float3 normal, float3 derivative ) {
    const float normalLength = max( length( normal ), 1e-12 );
    const float3 direction = normal / normalLength;
    return ( derivative - direction * dot( direction, derivative ) ) / normalLength;
}

// What the rasterizer would have interpolated.
ReconstructedPoint ReconstructPoint( GeometryInstance mesh, VisibilitySample visibilitySample, uint2 pixel, float depth, CameraInfo camera ) {
    uint3 corners = LoadGeometryTriangle( mesh, visibilitySample.mTriangle );

    float3 worlds[3];
    float3 normals[3];
    float2 uv0s[3];
    float2 uv1s[3];
    float4 colors[3];
    float4 clips[3];

    for ( uint corner = 0; corner < 3; ++corner ) {
        VertexDescription vertex = PullShadingVertex( mesh, corners[corner] );
        SkinningResult skinned = ApplySkinning( vertex, mesh );

        worlds[corner] = skinned.mPosition.xyz;
        normals[corner] = skinned.mNormal;
        uv0s[corner] = vertex.mUv0;
        uv1s[corner] = vertex.mUv1;
        colors[corner] = vertex.mColor;
        // Same clip position as the depth passes, so barycentrics match the rasterized triangle.
        clips[corner] = CameraClipPosition( skinned.mPosition, camera );
    }

    float2 targetSize = camera.mScreenDimensions.xy;
    float2 pixelNdc = ( float2( pixel ) + 0.5 ) / targetSize * float2( 2.0, -2.0 ) + float2( -1.0, 1.0 );
    VisibilityBarycentrics barycentrics = GetVisibilityBarycentrics( clips[0], clips[1], clips[2], pixelNdc, targetSize );

    VisibilityFloat3 world = InterpolateVisibility( barycentrics, worlds[0], worlds[1], worlds[2] );
    VisibilityFloat3 normal = InterpolateVisibility( barycentrics, normals[0], normals[1], normals[2] );
    VisibilityFloat2 uv0 = InterpolateVisibility( barycentrics, uv0s[0], uv0s[1], uv0s[2] );
    VisibilityFloat2 uv1 = InterpolateVisibility( barycentrics, uv1s[0], uv1s[1], uv1s[2] );

    ReconstructedPoint point;
    point.mInput.mFragmentViewPos = mul( camera.mViewMatrix, float4( world.mValue, 1.0 ) ).xyz;
    point.mInput.mFragmentWorldPos = world.mValue;
    point.mInput.mNormal = normal.mValue;
    point.mInput.mTexCoord0 = uv0.mValue;
    point.mInput.mTexCoord1 = uv1.mValue;
    point.mInput.mVertexColor = InterpolateVisibility( barycentrics, colors[0], colors[1], colors[2] ).mValue;
    point.mInput.mMaterialIndex = mesh.mMaterialIndex;
    point.mInput.mFaceFlags = mesh.mFaceFlags;
    point.mInput.mDrawIdentity = visibilitySample.mSlot + 1;
    point.mInput.mScreenPos = float4( float2( pixel ) + 0.5, depth, 1.0 );
    point.mInput.mIsFrontFace = IsVisibilityFrontFacing( worlds[0], worlds[1], worlds[2], camera.mViewPosition.xyz );

    // Raw interpolant derivatives; EvaluatePbrSurface applies the material's UV transform.
    point.mDerivatives.mUv0Dx = uv0.mDdx;
    point.mDerivatives.mUv0Dy = uv0.mDdy;
    point.mDerivatives.mUv1Dx = uv1.mDdx;
    point.mDerivatives.mUv1Dy = uv1.mDdy;
    point.mDerivatives.mWorldDx = world.mDdx;
    point.mDerivatives.mWorldDy = world.mDdy;
    point.mDerivatives.mNormalDx = NormalizedDerivative( normal.mValue, normal.mDdx );
    point.mDerivatives.mNormalDy = NormalizedDerivative( normal.mValue, normal.mDdy );
    return point;
}

void ShadeSurfacePixel( uint2 pixel, CameraInfo camera, uint kind ) {
    if ( any( pixel >= uint2( camera.mScreenDimensions.xy ) ) ) {
        return;
    }

    float depth = depths[surfaceParameters.mDepth].Load( int3( pixel, 0 ) ).r;
    uint2 packed = visibilityIds[surfaceParameters.mVisibility].Load( int3( pixel, 0 ) );
    if ( depth >= 1.0 || IsVisibilityForeign( packed ) ) {
        return;
    }

    VisibilitySample visibilitySample = UnpackVisibility( packed );
    GeometryInstance mesh = LoadVisibleInstance( LoadGeometryScene( surfaceParameters.mScene ), visibilitySample.mSlot, visibilitySample.mTriangle );
    MaterialParameters material = LoadMaterial( surfaceParameters.mMaterials, mesh.mMaterialIndex );
    if ( GetSurfaceMaterialKind( material ) != kind ) {
        return;
    }

    ReconstructedPoint reconstructed = ReconstructPoint( mesh, visibilitySample, pixel, depth, camera );
    PbrSurfacePoint point;
    float alpha;
    EvaluatePbrSurface( reconstructed.mInput, reconstructed.mDerivatives, camera, point, alpha );

    images[surfaceParameters.mDistance][pixel] = float4( -reconstructed.mInput.mFragmentViewPos.z );
    images[surfaceParameters.mNormal][pixel] = EncodeGuideNormal( normalize( point.mNormal ) );
    float4 color = EncodeGuideColor( point.mOpenPbr.mBaseColor, FollowsExposure( camera, point.mModel, material.mFlags.y, point.mOpenPbr.mEmission ) );
    images[surfaceParameters.mEmissive][pixel] = ( material.mFlags.y & MaterialBloomBit ) != 0 ? float4( point.mOpenPbr.mEmission, 1.0 ) : float4( 0.0 );

    // Only visible opaque toon and cell pixels take part in crease contours.
    float4 contour = float4( 0.0 );
    if ( SurfaceStylized( GetSurfaceModel( material ) ) && material.mAlphaMode == AlphaModeOpaque ) {
        MaterialRaster raster = LoadMaterialRaster( material );
        contour = float4( raster.mContourColor.rgb, saturate( raster.mStylized.w / kContourWidthRange ) );
    }
    else if ( point.mModel == SurfaceModelAnime ) {
        MaterialAnime anime = LoadMaterialAnime( material );
        contour = GetAnimeOutline( anime, point.mOpenPbr.mBaseColor );
        color.a = EncodeGuideAnime( uint( anime.mLight.w ), anime.mLight.z );
    }
    images[surfaceParameters.mColor][pixel] = color;
    images[surfaceParameters.mContour][pixel] = contour;

    if ( surfaceParameters.mSurface != kInvalidTextureIndex ) {
        SurfaceLayerPool pool = { surfaceParameters.mLayers, surfaceParameters.mLayerCount, surfaceParameters.mLayerCapacity };
        surfaces[surfaceParameters.mSurface][pixel] = StoreSurfaceLayers( point, pool );
    }
}

void ShadeSurfaceTile( uint2 group, uint2 lane, uint kind ) {
    uint2 origin;
    if ( !GetSurfaceTilePixel( surfaceParameters.mLists, kind, group, origin ) ) {
        return;
    }

    parameters = ( DrawParams )0;
    parameters.mScene = surfaceParameters.mScene;
    parameters.mMaterialsPtr = surfaceParameters.mMaterials;
    parameters.mCameraPtr = surfaceParameters.mCamera;
    parameters.mSamplerBasicID = surfaceParameters.mSampler;

    CameraInfo camera = LoadBufferValue<CameraInfo>( surfaceParameters.mCamera, 0 );
    ShadeSurfacePixel( origin + lane, camera, kind );
}
