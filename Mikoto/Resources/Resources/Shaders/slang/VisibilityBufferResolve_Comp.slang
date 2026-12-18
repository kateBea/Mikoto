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

// Rebuild the G-buffer guides from the visibility buffer instead of rasterizing
// the scene a third time. Each pixel decodes the job/record/triangle written by
// the depth passes, re-evaluates that triangle's three vertices with the same
// skinning and wind as GBuffer_*Mesh, and interpolates them with analytic
// barycentric derivatives. The material evaluation is GBuffer_Frag's, with
// explicit gradients in place of helper-lane derivatives. Coverage was already
// decided by the depth pass, so nothing is discarded here.

#include "base/Animation_Helpers.slang"
#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/Lighting_Helpers.slang"
#include "base/Material_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "base/SurfaceShading_Helpers.slang"
#include "base/Geometry_Helpers.slang"
#include "base/VisibilityBuffer_Helpers.slang"
#include "base/DecalBuffer_Helpers.slang"

struct VisibilityResolveParameters {
    uint64_t mScene;
    uint64_t mCamera;
    uint64_t mMaterials;
    uint mVisibility;
    uint mDepth;
    uint mPosition;
    uint mNormal;
    uint mColor;
    uint mEmissive;
    uint mContour;
    uint mDepthColor;
    uint mSampler;
    uint mGeometryEnabled;
};

MKT_DECLARE_PUSH_CONSTANT( VisibilityResolveParameters, parameters );

MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;
MKT_DECLARE_TEXTURE_SRV( Texture2D<uint2> ) visibility;
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) depths;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;

// One reconstructed shading point: what GBuffer_*Mesh would have interpolated.
struct VisibilitySurface {
    VisibilityFloat3 mWorld;
    VisibilityFloat3 mNormal;
    VisibilityFloat2 mUv0;
    VisibilityFloat2 mUv1;
    VisibilityFloat4 mColor;
    float3 mView;
    uint mMaterialIndex;
    uint mFaceFlags;
    bool mFrontFacing;
};

VisibilitySurface ReconstructSurface( VisibilitySample visibilitySample, uint2 pixel, float2 targetSize, CameraInfo camera ) {
    GeometryInstance mesh = LoadGeometryInstance( LoadGeometryScene( parameters.mScene ), visibilitySample.mSlot );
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

    VisibilitySurface surface;
    surface.mWorld = InterpolateVisibility( barycentrics, worlds[0], worlds[1], worlds[2] );
    surface.mNormal = InterpolateVisibility( barycentrics, normals[0], normals[1], normals[2] );
    surface.mUv0 = InterpolateVisibility( barycentrics, uv0s[0], uv0s[1], uv0s[2] );
    surface.mUv1 = InterpolateVisibility( barycentrics, uv1s[0], uv1s[1], uv1s[2] );
    surface.mColor = InterpolateVisibility( barycentrics, colors[0], colors[1], colors[2] );
    surface.mView = mul( camera.mViewMatrix, float4( surface.mWorld.mValue, 1.0 ) ).xyz;
    surface.mMaterialIndex = mesh.mMaterialIndex;
    surface.mFaceFlags = mesh.mFaceFlags;
    surface.mFrontFacing = IsVisibilityFrontFacing( worlds[0], worlds[1], worlds[2], camera.mViewPosition.xyz );
    return surface;
}

// Applies a material UV transform (scale/offset) to a value and its derivatives.
VisibilityFloat2 TransformMaterialUv( VisibilityFloat2 uv, float4 transform ) {
    VisibilityFloat2 result;
    result.mValue = uv.mValue * transform.xy + transform.zw;
    result.mDdx = uv.mDdx * transform.xy;
    result.mDdy = uv.mDdy * transform.xy;
    return result;
}

float4 SampleMaterialTexture( int index, MaterialParameters material, uint map, VisibilityFloat2 uv ) {
    float2 coordinate = GetMaterialTextureUV( material, map, uv.mValue );
    float2 gradientX = GetMaterialTextureGradient( material, map, uv.mDdx );
    float2 gradientY = GetMaterialTextureGradient( material, map, uv.mDdy );
    return textures[NonUniformResourceIndex( index )].SampleGrad( samplers[parameters.mSampler], coordinate, gradientX, gradientY );
}

void WriteBackground( uint2 pixel ) {
    images[parameters.mPosition][pixel] = float4( 0.0 );
    images[parameters.mNormal][pixel] = float4( 0.0 );
    images[parameters.mColor][pixel] = float4( 0.0 );
    images[parameters.mEmissive][pixel] = float4( 0.0 );
    images[parameters.mContour][pixel] = float4( 0.0 );
}

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint width;
    uint height;
    images[parameters.mPosition].GetDimensions( width, height );

    if ( any( thread.xy >= uint2( width, height ) ) ) {
        return;
    }

    const uint2 pixel = thread.xy;
    const float depth = depths[parameters.mDepth].Load( int3( pixel, 0 ) ).r;
    const CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );

    // Debug depth view written by ZPass_Frag on the forward path (far = 1), with the decal layers
    // in alpha ( DecalBuffer_Comp ): the instance's, or the terrain's that its foreign ID carries.
    if ( depth >= 1.0 ) {
        images[parameters.mDepthColor][pixel] = float4( 0.0, 0.0, 0.0, 1.0 );
    }
    else {
        float linearDepth = LinearDepth( depth, camera.mPlanes.xy );
        float normalized = ( linearDepth - camera.mPlanes.x ) / ( camera.mPlanes.y - camera.mPlanes.x );
        float shade = abs( 1.0 - normalized );
        uint2 packed = visibility[parameters.mVisibility].Load( int3( pixel, 0 ) );
        uint layers = IsVisibilityForeign( packed ) ? GetVisibilityForeignDecalLayers( packed ) & kGeometryDecalLayerMask
            : GetGeometryDecalLayers( LoadGeometryInstanceRecord( LoadGeometryScene( parameters.mScene ), UnpackVisibility( packed ).mSlot ).mFlags );
        images[parameters.mDepthColor][pixel] = float4( shade, shade, shade, EncodeDecalReceiverLayers( layers ) );
    }

    // Matches the forward G-buffer pass: cleared targets when nothing covers
    // the pixel or when G-buffer geometry is not requested this frame.
    if ( depth >= 1.0 || parameters.mGeometryEnabled == 0 ) {
        WriteBackground( pixel );
        return;
    }

    const VisibilitySample visibilitySample = UnpackVisibility( visibility[parameters.mVisibility].Load( int3( pixel, 0 ) ) );
    const VisibilitySurface surface = ReconstructSurface( visibilitySample, pixel, float2( width, height ), camera );

    MaterialParameters material = LoadMaterial( parameters.mMaterials, surface.mMaterialIndex );
    const float3 flatNormal = SurfaceFaceNormal( surface.mWorld.mDdx, surface.mWorld.mDdy, surface.mNormal.mValue );

    // Material graph inputs use the UV0 transform, as in GBuffer_Frag.
    const VisibilityFloat2 graphUv = TransformMaterialUv( surface.mUv0, material.mUvTransform );
    MaterialGraphInputs graphInput = GetSurfaceGraphInputsGrad( graphUv.mValue, surface.mWorld.mValue,
        normalize( surface.mNormal.mValue ), surface.mColor.mValue,
        graphUv.mDdx, graphUv.mDdy, surface.mWorld.mDdx, surface.mWorld.mDdy,
        surface.mNormal.mDdx, surface.mNormal.mDdy );
    MaterialGraphBinding graphBinding = LoadMaterialGraph( material );
    SetSurfaceGraphPlacement( graphInput, graphBinding, parameters.mScene, visibilitySample.mSlot );
    MaterialGraphResult graphResult = EvaluateMaterialGraph( graphBinding, graphInput, samplers[parameters.mSampler] );
    ApplySurfaceGraphFactors( material, graphResult );
    graphResult.mMask &= material.mGraphOutputs;

    // Only visible opaque toon/cel pixels participate in crease contours.
    float4 contour = float4( 0.0 );
    if ( SurfaceStylized( uint( material.mSubsurface.z ) ) && material.mAlphaMask == PBR_ALPHA_OPAQUE ) {
        float4 contourColor = LoadMaterialVolume( material ).mSubsurfaceColorOpacity;
        contour = float4( contourColor.rgb, saturate( contourColor.a / 12.0 ) );
    }

    const VisibilityFloat2 uv0 = TransformMaterialUv( surface.mUv0, material.mUvTransform );
    const VisibilityFloat2 uv1 = TransformMaterialUv( surface.mUv1, material.mUvTransform );

    // NORMAL
    float3 N = normalize( surface.mNormal.mValue );
    if ( uint( material.mSubsurface.z ) != SURFACE_FLAT && material.mNormalIndex != INVALID_TEXTURE_INDEX ) {
        const VisibilityFloat2 normalSet = material.mNormalTextureSet == 0 ? uv0 : uv1;
        const float2 normalUv = GetMaterialTextureUV( material, MaterialMapNormal, normalSet.mValue );
        const float2 normalUvDx = GetMaterialTextureGradient( material, MaterialMapNormal, normalSet.mDdx );
        const float2 normalUvDy = GetMaterialTextureGradient( material, MaterialMapNormal, normalSet.mDdy );
        N = GetNormalFromMapGrad( textures[NonUniformResourceIndex( material.mNormalIndex )], samplers[parameters.mSampler],
            normalUv, normalUvDx, normalUvDy, surface.mNormal.mValue, surface.mWorld.mDdx, surface.mWorld.mDdy, material.mNormalScale );
    }

    if ( ( graphResult.mMask & GraphNormal ) != 0 ) {
        N = normalize( graphResult.mNormal.xyz );
    }

    const bool materialFront = MaterialFrontFacing( surface.mFaceFlags, surface.mFrontFacing );
    if ( !materialFront ) {
        N = -N;
    }

    if ( uint( material.mSubsurface.z ) == SURFACE_FLAT ) {
        N = materialFront ? flatNormal : -flatNormal;
    }

    // ALBEDO (linear base color for the G-buffer debug view)
    float4 color = float4( 0.0 );
    const VisibilityFloat2 baseSet = material.mBaseColorTextureSet == 0 ? uv0 : uv1;
    const uint baseMap = GetMaterialBaseMap( material );

    if ( material.mWorkflow == PBR_WORKFLOW_METALLIC_ROUGHNESS ) {
        const float4 albedo = material.mAlbedoIndex != INVALID_TEXTURE_INDEX ?
            SRGBtoLINEAR( SampleMaterialTexture( material.mAlbedoIndex, material, baseMap, baseSet ) ) * material.mBaseColorFactor :
            material.mBaseColorFactor;
        color = float4( albedo.xyz * surface.mColor.mValue.rgb, 1.0 );
    }

    if ( material.mWorkflow == PBR_WORKFLOW_SPECULAR_GLOSSINESS ) {
        const float4 diffuse = material.mDiffuseIndex != INVALID_TEXTURE_INDEX ?
            SRGBtoLINEAR( SampleMaterialTexture( material.mDiffuseIndex, material, baseMap, baseSet ) ) * material.mDiffuseFactor :
            material.mDiffuseFactor;
        color = float4( diffuse.xyz * surface.mColor.mValue.rgb, 1.0 );
    }

    color.rgb *= GetSurfaceGradientTint( material, uv0.mValue, surface.mWorld.mValue );
    color = ApplyMaterialGraphColor( color, graphResult );

    // EMISSIVE
    float4 emissive = float4( 0.0 );
    if ( material.mIsBloomy == MKT_SHADER_TRUE ) {
        float3 emissiveContribution = material.mEmissiveFactor.xyz * material.mEmissiveStrength;

        if ( material.mEmissiveIndex != INVALID_TEXTURE_INDEX ) {
            const VisibilityFloat2 emissiveSet = material.mEmissiveTextureSet == 0 ? uv0 : uv1;
            emissiveContribution *= SRGBtoLINEAR( SampleMaterialTexture( material.mEmissiveIndex, material, MaterialMapEmissive, emissiveSet ) ).rgb;
        }

        if ( uint( material.mSubsurface.z ) == SURFACE_CLEAR_COAT ) {
            const float3 toEye = normalize( camera.mViewPosition.xyz - surface.mWorld.mValue );
            emissiveContribution *= 1.0 - material.mSurfaceShading.x * SurfaceCoatFresnel( dot( N, toEye ) );
        }

        emissive = float4( emissiveContribution, 1.0 );
    }

    // POSITION (view space + depth): SSAO needs distances in view-space units.
    images[parameters.mPosition][pixel] = float4( surface.mView, -surface.mView.z );
    images[parameters.mNormal][pixel] = float4( normalize( N ) * 0.5 + 0.5, 1.0 );
    images[parameters.mColor][pixel] = color;
    images[parameters.mEmissive][pixel] = emissive;
    images[parameters.mContour][pixel] = contour;
}
