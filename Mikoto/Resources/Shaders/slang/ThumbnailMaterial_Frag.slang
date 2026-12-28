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

#pragma once

#include "base/Thumbnail_Helpers.slang"
#include "base/AnimeShading.slang"
#include "base/SurfaceShading_Helpers.slang"
#include "base/Lighting_Helpers.slang"
#include "base/Luminance.slang"
#include "openpbr/OpenPbr_Raster.slang"
#include "base/Bloom_Helpers.slang"

struct PreviewOutput {
    float4 mColor : SV_Target0;
    float4 mBloom : SV_Target1;
};

PreviewOutput PreviewResult( float4 color, float3 emission ) {
    PreviewOutput output;
    output.mColor = float4( BloomClampColor( color.rgb ), color.a );
    output.mBloom = float4( BloomClampColor( emission ), color.a );
    return output;
}

float PreviewVisibility( PreviewScene scene, float3 position, float3 normal ) {
    if ( scene.mLightDirection.w == 0 ) {
        return 1.0;
    }
    float4 projected = mul( scene.mLightViewProjection, float4( position, 1 ) );
    float3 coordinate = projected.xyz / projected.w;
    // Shadow depth is a top-left texture, while the light projection uses +Y up.
    float2 uv = coordinate.xy * float2( 0.5, -0.5 ) + 0.5;
    if ( any( uv < 0 ) || any( uv > 1 ) || coordinate.z <= 0 || coordinate.z >= 1 ) {
        return 1.0;
    }
    float bias = 0.0008 + 0.0015 * ( 1.0 - saturate( dot( normal, scene.mLightDirection.xyz ) ) );
    float visible = 0;
    // Compare each tap before averaging. Filtering raw depth would produce
    // false intermediate blockers at silhouette edges.
    int2 pixel = int2( uv * 1024.0 );
    for ( int y = -1; y <= 1; ++y ) {
        for ( int x = -1; x <= 1; ++x ) {
            float depth = previewTextures[preview.mShadow]
                                  .Load( int3( clamp( pixel + int2( x, y ), int2( 0 ), int2( 1023 ) ), 0 ) )
                                  .r;
            visible += coordinate.z - bias <= depth ? 1.0 : 0.0;
        }
    }
    return visible / 9.0;
}

[shader( "fragment" )]
PreviewOutput main( PreviewVertex input, bool front : SV_IsFrontFace ) {
    PreviewScene scene = ( ( BufferReference<PreviewScene> )preview.mScene )[0];
    PreviewDraw draw = ( ( BufferReference<PreviewDraw> )preview.mDraws )[preview.mDrawIndex];
    MaterialParameters material = LoadPreviewMaterial( preview.mDrawIndex );
    float3 worldDx = ddx( input.mWorld );
    float3 worldDy = ddy( input.mWorld );
    float3 flatNormal = SurfaceFaceNormal( worldDx, worldDy, input.mNormal );
    bool doubleSided = ( material.mFlags.y & MaterialDoubleSidedBit ) != 0;
    bool facing = front != ( draw.mMirrored != 0 );
    if ( !facing && !doubleSided && draw.mPreview != kPreviewGround ) {
        discard;
    }

    // The stage under the model is a matte OpenPBR surface ( ThumbnailPasses::Upload ), shaded
    // below like the model, so it is lit and receives the model's shadow.
    float3 normal = normalize( input.mNormal );

    MaterialGraphInputs graphInput = GetSurfaceGraphInputs( input.mUv0, input.mWorld, normal,
        input.mColor, ddx( input.mUv0 ), ddy( input.mUv0 ), worldDx, worldDy );
    MaterialGraphBinding graphBinding = LoadMaterialGraph( material );

    graphInput.mCameraVector = normalize( scene.mCamera.xyz - input.mWorld );

    // A skybox: its faces seen along the normal, through its graph.
    if ( draw.mPreview == kPreviewEquirectangular || draw.mPreview == kPreviewCubeFaces ) {
        float4 sky = float4( PreviewSkyColor( draw, normal ), 1 );
        graphInput.mInputColor = sky;
        graphInput.mWorldNormal = normal;
        graphInput.mWorldPosition = normal;
        return PreviewResult( ApplyMaterialGraphColor( sky, EvaluateMaterialGraph( graphBinding, graphInput,
            previewSamplers[preview.mSampler] ) ), float3( 0 ) );
    }

    // OpenPBR's parameters, as the scene renderers resolve them; coverage first.
    MaterialGraphResult graph = EvaluateMaterialGraph( graphBinding, graphInput, previewSamplers[preview.mSampler] );
    graph.mMask &= material.mGraphOutputs;
    RasterMaterialTextures maps = MakePreviewMaterialTextures( material, input );
    OpenPbrPoint surface = ResolveRasterOpenPbr( material, maps, input.mColor, input.mWorld, abs( worldDx ) + abs( worldDy ), flatNormal, graph );
    if ( material.mAlphaMode == AlphaModeMask && surface.mOpacity < material.mAlphaCutoff ) {
        discard;
    }

    uint model = GetSurfaceModel( material );
    float3 view = normalize( scene.mCamera.xyz - input.mWorld );
    if ( doubleSided && dot( normal, view ) < 0 ) {
        normal = -normal;
    }
    int normalTexture = GetMaterialTexture( material, MaterialMapNormal );
    if ( model != SurfaceModelFlat && normalTexture >= 0 ) {
        normal = GetNormalFromMapGrad( materialTextures[NonUniformResourceIndex( normalTexture )], previewSamplers[preview.mSampler],
            maps.GetUv( MaterialMapNormal ), maps.GetUvDx( MaterialMapNormal ), maps.GetUvDy( MaterialMapNormal ),
            normal, worldDx, worldDy, material.mNormalScale );
    }
    if ( model == SurfaceModelFlat ) {
        normal = dot( flatNormal, view ) < 0 && doubleSided ? -flatNormal : flatNormal;
    }
    if ( ( graph.mMask & GraphNormal ) != 0 ) {
        normal = normalize( graph.mNormal.xyz );
    }

    float3 emission = draw.mPreview == kPreviewPostProcess ? float3( 0 ) : surface.mEmission;
    float3 color;
    if ( model == SurfaceModelUnlit ) {
        color = surface.mBaseColor + emission;
    }
    else if ( model == SurfaceModelAnime ) {
        // Without a skeleton there is no head: a face is lit by its own shape here.
        int lightMap = GetMaterialTexture( material, MaterialMapLightMap );
        AnimePoint anime = MakeAnimePoint( LoadMaterialAnime( material ), surface.mBaseColor, lightMap >= 0 ? maps.Sample( MaterialMapLightMap, lightMap ) : kAnimeNoLightMap );
        anime.mBall = normal;

        float3 light = scene.mLightDirection.xyz;
        float3 albedo = surface.mBaseColor * surface.mBaseWeight;
        float lit = GetAnimeSunlit( anime, normal, light, PreviewVisibility( scene, input.mWorld, normal ) );
        float3 body = GetAnimeColor( anime, albedo, lit ) + GetAnimeHighlight( anime, albedo, normal, view, light ) * lit;
        float3 ambient = albedo * PreviewBlurredEnvironment( float3( 0.0, 1.0, 0.0 ), 1.0 ) * scene.mSettings.z;
        color = lerp( body * scene.mLightColor.rgb * scene.mLightColor.w / 3.14159265 + ambient, albedo, anime.mOwnLight ) * anime.mBrightness + emission;
    }
    else {
        // The preview's one light, through the same OpenPBR BxDF the scene renderers shade with.
        OpenPbrTableBindings tables = preview.mOpenPbrTables;
        float3 tangent = float3( 1.0, 0.0, 0.0 );
        if ( surface.mSpecularAnisotropy > 0.0 || surface.mCoatAnisotropy > 0.0 ) {
            float3 bitangent;
            GetAnisotropicFrame( normal, worldDx, worldDy, maps.mUv0Dx, maps.mUv0Dy, surface.mSpecularRotation, tangent, bitangent );
        }
        OpenPbrRasterSurface shading = MakeOpenPbrRasterSurface( tables, surface, normal, tangent, view );
        bool stylized = SurfaceStylized( model );
        float3 light = scene.mLightDirection.xyz;
        float3 lightColor = scene.mLightColor.rgb * scene.mLightColor.w;
        float visibility = PreviewVisibility( scene, input.mWorld, normal );
        float3 stylizedDiffuse = surface.mBaseColor * surface.mBaseWeight * ( 1.0 - surface.mMetalness );
        float iorRatio = ( surface.mSpecularIor - 1.0 ) / ( surface.mSpecularIor + 1.0 );
        float3 stylizedF0 = lerp( float3( iorRatio * iorRatio ), surface.mBaseColor, surface.mMetalness ) * surface.mSpecularColor;
        float3 direct = stylized
            ? StylizedDirect( stylizedDiffuse, stylizedF0, surface.mSpecularRoughness, normal, view, light, model, LoadMaterialRaster( material ).mStylized, visibility )
            : shading.EvaluateLight( tables, light ) * visibility;

        // The studio environment, prefiltered by roughness, weighted by the lobes' albedos.
        int occlusionTexture = GetMaterialTexture( material, MaterialMapOcclusion );
        float ao = occlusionTexture >= 0 ? lerp( 1.0, maps.Sample( MaterialMapOcclusion, occlusionTexture ).r, material.mOcclusionStrength ) : 1.0;
        float NdotV = max( dot( normal, view ), 0.001 );
        emission *= GetOpenPbrEmissionCover( tables, NdotV, surface.mCoatWeight, surface.mCoatColor, surface.mCoatRoughness, surface.mCoatIor,
                                             surface.mFuzzWeight, surface.mFuzzRoughness );
        OpenPbrEnvironmentWeights environment = GetOpenPbrEnvironmentWeights( shading, tables,
            GetEnvironmentBrdfApproximation( surface.mSpecularRoughness, NdotV ), view );
        float3 reflection = reflect( -view, normal );
        float3 ambient = PreviewBlurredEnvironment( normal, 1.0 ) * environment.mDiffuse +
                         PreviewBlurredEnvironment( reflection, surface.mSpecularRoughness ) * environment.mSpecular +
                         PreviewBlurredEnvironment( reflection, surface.mCoatRoughness ) * environment.mCoat +
                         PreviewBlurredEnvironment( environment.mRefraction, surface.mSpecularRoughness ) * environment.mTransmission;
        if ( stylized ) {
            ambient = stylizedDiffuse * PreviewBlurredEnvironment( normal, 1.0 );
        }
        color = max( direct * lightColor + ambient * scene.mSettings.z * ao + emission, 0.0 );
    }

    if ( draw.mPreview == kPreviewPostProcess ) {
        // Match PostProcessMaterial::Evaluate, using a lit sphere as its input.
        float luminance = GetLuminance( color );
        float3 saturated = lerp( float3( luminance ), color, draw.mPreviewFactors.w );
        float3 graded = max( ( saturated - 0.5 ) * draw.mPreviewFactors.z + 0.5, 0.0 ) * draw.mPreviewTint.rgb;
        color = lerp( color, graded, draw.mPreviewTint.a );
    }
    // The environment pass draws the grid on Y=0. The raised preview ground
    // occludes it; never paint grid lines onto the material's receiving surface.
    bool bloom = ( material.mFlags.y & MaterialBloomBit ) != 0;
    return PreviewResult( float4( color, material.mAlphaMode == AlphaModeBlend ? surface.mOpacity : 1.0 ), bloom ? emission : float3( 0 ) );
}
