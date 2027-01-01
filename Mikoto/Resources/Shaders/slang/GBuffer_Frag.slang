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

// Evaluate material coverage and surface guides for screen-space effects. Outputs encode
// material color, normals, positions and related guide channels rather than final scene
// lighting.

#pragma once

#include "base/AnimeShading.slang"
#include "base/Base.slang"
#include "base/SurfaceShading_Helpers.slang"
#include "base/Camera_Helpers.slang"
#include "base/Lighting_Helpers.slang"
#include "base/Material_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "base/SurfaceGuides.slang"

struct FSInput {
    float3 mViewPos : TEXCOORD0;
    float3 mWorldPos : TEXCOORD1;
    float3 mNormal : TEXCOORD2;
    float2 mUv0 : TEXCOORD3;
    float2 mUv1 : TEXCOORD4;
    float4 mColor : TEXCOORD5;

    nointerpolation uint mMaterialIndex : TEXCOORD6;
    nointerpolation uint mFaceFlags : TEXCOORD7;
    nointerpolation uint mDrawIdentity : TEXCOORD8;

    float4 mScreenPos : SV_Position;
};

struct FSOutput {
    float mDistance : SV_Target0;
    float4 mNormal : SV_Target1;
    float4 mColor : SV_Target2;
    float4 mEmissive : SV_Target3;
    float4 mContour : SV_Target4;
};

struct DrawParams {
    Pointer mScene;
    Pointer mInstances;

    Pointer mMaterialsBufferID;
    Pointer mCameraDataID;

    uint mBasicSamplerID;
};

MKT_DECLARE_STRUCTURED_SRV buffers;

MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;

MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );

[shader( "fragment" )]
FSOutput main( FSInput input, bool frontFacing : SV_IsFrontFace ) {
    FSOutput o;
    float3 flatNormal = SurfaceFaceNormal( ddx( input.mWorldPos ), ddy( input.mWorldPos ), input.mNormal );
    if ( MaterialBackfaceDiscard( input.mFaceFlags, frontFacing ) || IsFadedAway( input.mFaceFlags, input.mScreenPos.xy ) ) {
        discard;
    }

    MaterialParameters materialInfo = LoadMaterial( parameters.mMaterialsBufferID, input.mMaterialIndex );
    float2 graphUV = input.mUv0 * materialInfo.mUvTransform.xy + materialInfo.mUvTransform.zw;
    
    MaterialGraphInputs graphInput = GetSurfaceGraphInputs( graphUV, input.mWorldPos, normalize( input.mNormal ), input.mColor, ddx( graphUV ), ddy( graphUV ), ddx( input.mWorldPos ), ddy( input.mWorldPos ) );
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCameraDataID, 0 );
    SetMaterialGraphView( graphInput, camera );
    MaterialGraphBinding graphBinding = LoadMaterialGraph( materialInfo );
    SetSurfaceGraphPlacement( graphInput, graphBinding, parameters.mScene, input.mDrawIdentity - 1 );
    MaterialGraphResult graphResult = EvaluateMaterialGraph( graphBinding, graphInput, samplers[parameters.mBasicSamplerID] );
    
    ApplySurfaceGraphFactors( materialInfo, graphResult );

    // Only visible opaque toon/cel pixels participate in crease contours: their colour, and the width
    // in pixels over the contour pass's range.
    o.mContour = float4( 0 );
    uint model = GetSurfaceModel( materialInfo );

    if ( SurfaceStylized( model ) && materialInfo.mAlphaMode == AlphaModeOpaque ) {
        MaterialRaster raster = LoadMaterialRaster( materialInfo );
        o.mContour = float4( raster.mContourColor.rgb, saturate( raster.mStylized.w / kContourWidthRange ) );
    }

    // SSAO and other depth consumers need the same nearest opaque surface as
    // the depth prepass, including opaque pixels authored in BLEND materials.
    if ( materialInfo.mAlphaMode == AlphaModeMask || materialInfo.mAlphaMode == AlphaModeBlend ) {
        int textureIndex = MaterialAlphaTexture( materialInfo );
        float alpha = textureIndex == INVALID_TEXTURE_INDEX
            ? 1.0f
            : textures[NonUniformResourceIndex( textureIndex )].Sample( samplers[parameters.mBasicSamplerID], MaterialAlphaUV( materialInfo, input.mUv0, input.mUv1 ) ).a;

        if ( MaterialSurfaceDiscard( materialInfo, MaterialAlpha( materialInfo, alpha, input.mColor.a ), false ) ) {
            discard;
        }
    }

    input.mUv0 = input.mUv0 * materialInfo.mUvTransform.xy + materialInfo.mUvTransform.zw;
    input.mUv1 = input.mUv1 * materialInfo.mUvTransform.xy + materialInfo.mUvTransform.zw;
    RasterMaterialTextures maps = MakeRasterMaterialTextures( materialInfo, samplers[parameters.mBasicSamplerID], input.mUv0, input.mUv1,
        ddx( input.mUv0 ), ddy( input.mUv0 ), ddx( input.mUv1 ), ddy( input.mUv1 ) );

    // NORMAL
    int normalMap = GetMaterialTexture( materialInfo, MaterialMapNormal );
    float3 N = ( model != SurfaceModelFlat && normalMap != INVALID_TEXTURE_INDEX )
                       ? GetNormalFromMapGrad( textures[NonUniformResourceIndex( normalMap )], samplers[parameters.mBasicSamplerID], maps.GetUv( MaterialMapNormal ),
                             maps.GetUvDx( MaterialMapNormal ), maps.GetUvDy( MaterialMapNormal ), input.mNormal, ddx( input.mWorldPos ), ddy( input.mWorldPos ),
                             materialInfo.mNormalScale )
                       : normalize( input.mNormal );

    if ( ( graphResult.mMask & materialInfo.mGraphOutputs & GraphNormal ) != 0 ) {
        N = normalize( graphResult.mNormal.xyz );
    }
    if ( !MaterialFrontFacing( input.mFaceFlags, frontFacing ) ) {
        N = -N;
    }

    if ( model == SurfaceModelFlat ) {
        N = MaterialFrontFacing( input.mFaceFlags, frontFacing ) ? flatNormal : -flatNormal;
    }
    o.mNormal = EncodeGuideNormal( normalize( N ) );

    // Metres along the view axis ( base/SurfaceGuides.slang ).
    o.mDistance = -input.mViewPos.z;

    // The linear base colour ( the G-buffer debug view ) and the emission for bloom, as shading has them.
    OpenPbrPoint surface = ResolveRasterOpenPbr( materialInfo, maps, input.mColor, input.mWorldPos,
        abs( ddx( input.mWorldPos ) ) + abs( ddy( input.mWorldPos ) ), flatNormal, graphResult );
    surface.mEmission *= GetEmissionScale( camera, materialInfo );
    o.mColor = EncodeGuideColor( surface.mBaseColor, FollowsExposure( camera, model, materialInfo.mFlags.y, surface.mEmission ) );

    if ( model == SurfaceModelAnime ) {
        MaterialAnime anime = LoadMaterialAnime( materialInfo );
        o.mContour = GetAnimeOutline( anime, surface.mBaseColor );
        o.mColor.a = EncodeGuideAnime( uint( anime.mLight.w ), anime.mLight.z );
    }
    bool bloom = ( materialInfo.mFlags.y & MaterialBloomBit ) != 0;
    o.mEmissive = bloom ? float4( surface.mEmission, 1.0f ) : float4( 0.0 );

    return o;
}
