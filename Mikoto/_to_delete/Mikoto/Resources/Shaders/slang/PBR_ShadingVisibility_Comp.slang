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

// Opaque forward shading from the visibility buffer. Replaces the PBR_Radiance
// raster pass (a fourth scene raster) when the visibility buffer is on: each
// pixel decodes the triangle the depth passes kept, re-evaluates its three
// vertices exactly as PBR_Shading_Mesh does, and interpolates them with analytic
// barycentric derivatives. Lighting is PBR_Shading_Frag's ShadePbrSurface with
// those derivatives, so both paths share one shading body.

#define MKT_PBR_VISIBILITY
#define MKT_SSR_CAPTURE

#include "PBR_Shading_Frag.slang"

#include "base/Animation_Helpers.slang"
#include "base/Geometry_Helpers.slang"
#include "base/VisibilityBuffer_Helpers.slang"

static const uint kPbrVisibilityInvalid = 0xffffffffu;

// Everything in DrawParams that is not a descriptor index, written by the
// PBR_VisibilityFrame transfer pass. Field order keeps std430 and scalar
// layouts identical (matches PbrVisibilityFrame in GeometryShadingModule.cc).
struct PbrVisibilityFrame {
    Pointer mScene;
    Pointer mCamera;
    Pointer mMaterials;
    Pointer mCluster;
    Pointer mLights;
    Pointer mPadding2;// keeps mClearColor 16-byte aligned in both layouts
    float4 mClearColor;
    float2 mGridSize1;
    float mGridSizeZ;
    uint mClusterBufferSize;
    float mSsaoIntensity;
    uint mActiveLightCount;
    uint mPrefilterMipLevelsAndSkybox;
    float mScaleIblAmbient;
    uint mShadowRecordCount;
    uint mClearBackground;
    uint2 mPadding;
};

// Descriptor indices are allocated by the dispatching pass itself.
struct PbrVisibilityParameters {
    Pointer mFrame;
    uint mRayIndirect;
    uint mSsaoTextureID;
    uint mBrdfColorTargetID;
    uint mPrefilterCubeRtID;
    uint mIrradianceCubeRtID;
    uint mSamplerCubeID;
    uint mSamplerBasicID;
    uint mRayDirect;
    uint mShadowInfoBufferID;
    uint mVisibility;
    uint mDepth;
    uint mColor;
    uint mSurfaceResponse;
    uint mEnvironmentSpecular;
};

MKT_DECLARE_PUSH_CONSTANT( PbrVisibilityParameters, visibilityParameters );

MKT_DECLARE_TEXTURE_SRV( Texture2D<uint2> ) visibilityIds;
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) visibilityDepths;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) visibilityImages;

DrawParams BuildPbrDrawParameters( PbrVisibilityFrame frame ) {
    DrawParams result;
    result.mScene = frame.mScene;
    result.mInstances = 0;
    result.mCameraPtr = frame.mCamera;
    result.mMaterialsPtr = frame.mMaterials;
    result.mClusterPtr = frame.mCluster;
    result.mLightsPtr = frame.mLights;
    result.mGridSize1 = frame.mGridSize1;
    result.mGridSizeZ = frame.mGridSizeZ;
    result.mRayIndirect = visibilityParameters.mRayIndirect;
    result.mClusterBufferSize = frame.mClusterBufferSize;
    result.mSsaoIntensity = frame.mSsaoIntensity;
    result.mSsaoTextureID = visibilityParameters.mSsaoTextureID;
    result.mBrdfColorTargetID = visibilityParameters.mBrdfColorTargetID;
    result.mPrefilterCubeRtID = visibilityParameters.mPrefilterCubeRtID;
    result.mIrradianceCubeRtID = visibilityParameters.mIrradianceCubeRtID;
    result.mSamplerCubeID = visibilityParameters.mSamplerCubeID;
    result.mSamplerBasicID = visibilityParameters.mSamplerBasicID;
    result.mActiveLightCount = frame.mActiveLightCount;
    result.mPrefilterMipLevelsAndSkybox = frame.mPrefilterMipLevelsAndSkybox;
    result.mScaleIblAmbient = frame.mScaleIblAmbient;
    result.mRayDirect = visibilityParameters.mRayDirect;
    result.mShadowInfoBufferID = visibilityParameters.mShadowInfoBufferID;
    result.mShadowRecordCount = frame.mShadowRecordCount;
    return result;
}

// What PBR_Shading_Mesh would have interpolated for this pixel.
struct PbrVisibilitySurface {
    VisibilityFloat3 mWorld;
    VisibilityFloat3 mNormal;
    VisibilityFloat2 mUv0;
    VisibilityFloat2 mUv1;
    float4 mColor;
    uint mInstance;
    uint mMaterialIndex;
    uint mFaceFlags;
    bool mFrontFacing;
};

PbrVisibilitySurface ReconstructPbrSurface( PbrVisibilityFrame frame, VisibilitySample visibilitySample, uint2 pixel,
    float2 targetSize, CameraInfo camera ) {
    GeometryInstance mesh = LoadGeometryInstance( LoadGeometryScene( frame.mScene ), visibilitySample.mSlot );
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

    float2 pixelNdc = ( float2( pixel ) + 0.5 ) / targetSize * float2( 2.0, -2.0 ) + float2( -1.0, 1.0 );
    VisibilityBarycentrics barycentrics = GetVisibilityBarycentrics( clips[0], clips[1], clips[2], pixelNdc, targetSize );

    PbrVisibilitySurface surface;
    surface.mWorld = InterpolateVisibility( barycentrics, worlds[0], worlds[1], worlds[2] );
    surface.mNormal = InterpolateVisibility( barycentrics, normals[0], normals[1], normals[2] );
    surface.mUv0 = InterpolateVisibility( barycentrics, uv0s[0], uv0s[1], uv0s[2] );
    surface.mUv1 = InterpolateVisibility( barycentrics, uv1s[0], uv1s[1], uv1s[2] );
    surface.mColor = InterpolateVisibility( barycentrics, colors[0], colors[1], colors[2] ).mValue;
    surface.mInstance = visibilitySample.mSlot;
    surface.mMaterialIndex = mesh.mMaterialIndex;
    surface.mFaceFlags = mesh.mFaceFlags;
    surface.mFrontFacing = IsVisibilityFrontFacing( worlds[0], worlds[1], worlds[2], camera.mViewPosition.xyz );
    return surface;
}

// Screen derivative of normalize( n ) from the derivative of n.
float3 NormalizedDerivative( float3 normal, float3 derivative ) {
    const float normalLength = max( length( normal ), 1e-12 );
    const float3 direction = normal / normalLength;
    return ( derivative - direction * dot( direction, derivative ) ) / normalLength;
}

// Uncovered pixel: the raster pass clears to the clear colour only when the
// background is a clear colour; otherwise the skybox already in the target stays.
void WritePbrBackground( PbrVisibilityFrame frame, uint2 pixel ) {
    if ( frame.mClearBackground != 0 ) {
        visibilityImages[visibilityParameters.mColor][pixel] = frame.mClearColor;
    }
}

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint width;
    uint height;
    visibilityImages[visibilityParameters.mColor].GetDimensions( width, height );

    if ( any( thread.xy >= uint2( width, height ) ) ) {
        return;
    }

    const uint2 pixel = thread.xy;
    const PbrVisibilityFrame frame = LoadBufferValue<PbrVisibilityFrame>( visibilityParameters.mFrame, 0 );
    parameters = BuildPbrDrawParameters( frame );

    // The raster pass clears the SSR capture targets; every pixel is written here.
    const bool captureReflections = visibilityParameters.mSurfaceResponse != kPbrVisibilityInvalid;
    if ( captureReflections ) {
        visibilityImages[visibilityParameters.mSurfaceResponse][pixel] = float4( 0.0 );
        visibilityImages[visibilityParameters.mEnvironmentSpecular][pixel] = float4( 0.0 );
    }

    const float depth = visibilityDepths[visibilityParameters.mDepth].Load( int3( pixel, 0 ) ).r;
    const uint2 packed = visibilityIds[visibilityParameters.mVisibility].Load( int3( pixel, 0 ) );

    // Far depth: nothing drawn. Foreign: terrain won this pixel after the mesh
    // depth passes; its own colour pass shades it after this one.
    if ( depth >= 1.0 || IsVisibilityForeign( packed ) ) {
        WritePbrBackground( frame, pixel );
        return;
    }

    const CameraInfo camera = LoadBufferValue<CameraInfo>( frame.mCamera, 0 );
    const PbrVisibilitySurface surface = ReconstructPbrSurface( frame, UnpackVisibility( packed ), pixel, float2( width, height ), camera );

    FSInput input;
    input.mFragmentViewPos = mul( camera.mViewMatrix, float4( surface.mWorld.mValue, 1.0 ) ).xyz;
    input.mFragmentWorldPos = surface.mWorld.mValue;
    input.mNormal = surface.mNormal.mValue;
    input.mTexCoord0 = surface.mUv0.mValue;
    input.mTexCoord1 = surface.mUv1.mValue;
    input.mVertexColor = surface.mColor;
    input.mMaterialIndex = surface.mMaterialIndex;
    input.mFaceFlags = surface.mFaceFlags;
    input.mDrawIdentity = surface.mInstance + 1;
    input.mScreenPos = float4( float2( pixel ) + 0.5, depth, 1.0 );
    input.mIsFrontFace = surface.mFrontFacing;

    // Raw interpolant derivatives; ShadePbrSurface applies the material UV transform.
    PbrSurfaceDerivatives derivatives;
    derivatives.mUv0Dx = surface.mUv0.mDdx;
    derivatives.mUv0Dy = surface.mUv0.mDdy;
    derivatives.mUv1Dx = surface.mUv1.mDdx;
    derivatives.mUv1Dy = surface.mUv1.mDdy;
    derivatives.mWorldDx = surface.mWorld.mDdx;
    derivatives.mWorldDy = surface.mWorld.mDdy;
    derivatives.mNormalDx = NormalizedDerivative( surface.mNormal.mValue, surface.mNormal.mDdx );
    derivatives.mNormalDy = NormalizedDerivative( surface.mNormal.mValue, surface.mNormal.mDdy );

    FSOutput output;

    // A rejected pixel (coverage or sidedness the depth pass decided slightly
    // differently) keeps what the raster pass would have left there.
    if ( !ShadePbrSurface( input, derivatives, output ) ) {
        WritePbrBackground( frame, pixel );
        return;
    }

    visibilityImages[visibilityParameters.mColor][pixel] = output.mColor;

    if ( captureReflections ) {
        visibilityImages[visibilityParameters.mSurfaceResponse][pixel] = output.mSurfaceResponse;
        visibilityImages[visibilityParameters.mEnvironmentSpecular][pixel] = output.mEnvironmentSpecular;
    }
}
