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

// Light in parts, for the passes that spread it under the surface and put it back together ( SubsurfaceScatteringModule ).
// Further ref: https://github.com/KhronosGroup/glTF-Sample-Viewer/blob/glTF-WebGL-PBR/shaders/pbr-frag.glsl
// https://github.com/KhronosGroup/glTF-Sample-Viewer.git (branch glTF-WebGL-PBR)

// Evaluate surface illumination while separating the diffuse contribution that will be
// spatially scattered. Shadow visibility and material evaluation agree with the regular forward
// surface path.

#pragma once

#include "base/AmbientLight.slang"
#include "base/PunctualLighting_Helpers.slang"
#include "base/AreaLighting_Helpers.slang"
#include "base/Atmosphere_Helpers.slang"
#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/FogShadow.slang"
#include "base/Lighting_Helpers.slang"
#include "base/Material_Helpers.slang"
#include "base/Math_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "base/HairOpacityShadow_Helpers.slang"
#include "base/SceneLights.slang"
#include "base/ShadowLookup.slang"
#include "base/SubsurfaceProfile.slang"
#include "base/SurfaceShading_Helpers.slang"
#include "base/Tonemap_Helpers.slang"
#include "openpbr/OpenPbr_Raster.slang"

// The AO index may carry the bent-normal bit ( 1 << 30, see PBR_Shading_Frag.slang ).
static const uint kAoTextureIndexMask = ~( 1u << 30 );

// The backlight wraps this far past the terminator: saturate( ( w - n.l ) / ( 1 + w ) ).
static const float kBacklightWrap = 0.3;

// A black surface still divides its light.
static const float kDarkestAlbedo = 0.001;

struct DrawParams {
    Pointer mScene;
    Pointer mInstances;

    Pointer mCameraPtr;

    Pointer mMaterialsPtr;

    uint mRayIndirect;
    float mSsaoIntensity;
    uint mSsaoTextureID;

    uint mBrdfColorTargetID;
    uint mPrefilterCubeRtID;
    uint mIrradianceCubeRtID;

    uint mSamplerCubeID;
    uint mSamplerBasicID;

    uint mPrefilterMipLevelsAndSkybox;
    float mScaleIblAmbient;

    uint mRayDirect;

    uint mShadowInfoBufferID;
    uint mShadowRecordCount;
};

MKT_DECLARE_STRUCTURED_SRV buffers;

MKT_DECLARE_TEXTURE_SRV( Texture2D )
textures2D;
MKT_DECLARE_TEXTURE_SRV( TextureCube )
texturesCube;

MKT_DECLARE_SAMPLERS samplers;

// Reflection probe cubes come from the same bindless cube array as the sky's.
struct SubsurfaceProbeCubes : IReflectionProbeCubes {
    SamplerState mSampler;

    float3 SampleCube( uint cube, float3 direction, float lod ) {
        return texturesCube[NonUniformResourceIndex( cube )].SampleLevel( mSampler, direction, lod ).rgb;
    }
};

// The specular environment along @p ray at @p position: the reflection probes' share, the sky the rest
// ( @p skyScale: GetAmbientReflectionScale ).
float3 SampleSpecularEnvironment( TextureCube sky, SamplerState sampler, ReflectionProbeSet probes, float3 position, float3 ray, float roughness, float skyLod, float skyScale ) {
    SubsurfaceProbeCubes cubes = { sampler };
    float remaining;
    float3 local = EvaluateReflectionProbes( cubes, probes, position, ray, roughness, remaining );

    return remaining > kReflectionProbeMinWeight ? local + remaining * skyScale * sky.SampleLevel( sampler, ray, skyLod ).rgb : local;
}

MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );

#include "base/ReflectionProbe_Helpers.slang"
#include "base/Video_Helpers.slang"
#include "base/SpecularOcclusion.slang"

struct FSInput {
    float3 mFragmentViewPos : TEXCOORD0;
    float3 mFragmentWorldPos : TEXCOORD1;
    float3 mNormal : NORMAL;
    float2 mTexCoord0 : TEXCOORD3;
    float2 mTexCoord1 : TEXCOORD4;
    float4 mVertexColor : TEXCOORD5;

    nointerpolation uint mMaterialIndex : TEXCOORD6;
    nointerpolation uint mFaceFlags : TEXCOORD7;
    nointerpolation uint mDrawIdentity : TEXCOORD8;

    float4 mScreenPos : SV_Position;
    bool mIsFrontFace : SV_IsFrontFace;
};

struct FSOutput {
    float4 mColor : SV_Target0;
    float4 mSpecular : SV_Target1;
    float4 mAmbient : SV_Target2;
    float4 mIdentityDepth : SV_Target3;
};

struct SubsurfaceShadowMaps : IShadowMaps {
    ShadowMetadata LoadRecord( uint index ) {
        return buffers[parameters.mShadowInfoBufferID].LoadByteOffset<ShadowMetadata>( index * sizeof( ShadowRecord ) + ShadowMetadataOffset );
    }

    float4x4 LoadMatrix( uint index, uint face ) {
        return buffers[parameters.mShadowInfoBufferID].LoadByteOffset<float4x4>( index * sizeof( ShadowRecord ) + face * sizeof( float4x4 ) );
    }

    Texture2D<float4> GetMap( uint texture ) {
        return textures2D[NonUniformResourceIndex( texture )];
    }
};

// A light's visibility at a surface: its shadow maps, and for the sun the layer worked out for the whole picture, and hair.
float LightShadow( LightInfo light, uint64_t hairShadow, float3 world, float3 normal, float viewDepth, float3 screenPosition ) {
    SubsurfaceShadowMaps maps;
    ShadowMetadata record;
    if ( !FindShadowRecord( maps, light, parameters.mShadowRecordCount, record ) ) {
        return 1.0;
    }

    float visibility;
    uint layer = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ? record.TextureID( kSunLayerSlot ) : kMissingShadowTexture;
    if ( layer == kMissingShadowTexture || !LoadSunLayer( maps.GetMap( layer ), screenPosition, visibility ) ) {
        visibility = SampleShadow( maps, light, record, world, normal, viewDepth );
    }

    return visibility * SampleHairShadow( maps, hairShadow, light, world, viewDepth );
}

struct SubsurfaceBody : ILightThrough {
    float3 mRate;

    float3 GetTransmittance( float metres ) {
        return GetSubsurfaceTransmittance( mRate, metres );
    }
};

// Light that comes in at the back of a thin part and leaves here ( Christensen and Burley's profile, summed over a
// slab ). How thick it is comes from the light's own shadow map, or from the material.
float3 GetLightThrough( LightInfo light, float4 look, float3 rate, float weight, float3 world, float3 normal, float viewDepth ) {
    if ( look.y <= 0.0 ) {
        return float3( 0.0 );
    }

    bool distant = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL;
    float3 vector = distant ? -light.mDirection.xyz : light.mPosition.xyz - world;
    float3 l = normalize( vector );
    float back = saturate( ( kBacklightWrap - dot( l, normal ) ) / ( 1.0 + kBacklightWrap ) );

    if ( back <= 0.0 ) {
        return float3( 0.0 );
    }

    float3 illuminance = light.mDiffuse.rgb * light.mIntensity;

    if ( light.mActiveLightType == LIGHT_TYPE_AREA ) {
        illuminance *= SampleAreaLight( light, world, -normal, l, 1.0 ).mIrradiance;
        back = 1.0;

        if ( light.mAreaEmission.x != 0xffffffffu ) {
            illuminance *= AreaDiffuseTexture( light, world, -normal,
                textures2D[NonUniformResourceIndex( light.mAreaEmission.x )], samplers[NonUniformResourceIndex( light.mAreaEmission.y )] );
        }
    }
    else if ( !distant ) {
        illuminance *= GetPunctualAttenuation( light, vector );
    }

    SubsurfaceBody body = { rate };
    float3 through = float3( 0.0 );

    if ( look.z > 0.0 ) {
        through = body.GetTransmittance( look.z );
    }
    else {
        // A light without a map says nothing about what lies between.
        SubsurfaceShadowMaps maps;
        ShadowMetadata record;

        if ( FindShadowRecord( maps, light, parameters.mShadowRecordCount, record ) ) {
            through = SampleLightThrough( maps, body, light, record, world, viewDepth );
        }
    }

    return illuminance * through * ( weight * back * look.y / kProfilePi );
}

// Lights an opaque OpenPBR surface with subsurface for the screen-space pass: the body's diffuse
// light to blur ( mColor ), the sharp reflections ( mSpecular ) and the image lighting and emission
// that stay sharp ( mAmbient ).
[shader( "fragment" )]
FSOutput main( FSInput input ) {
    FSOutput output = ( FSOutput )0;

    MaterialParameters material = LoadMaterial( parameters.mMaterialsPtr, input.mMaterialIndex );
    input.mTexCoord0 = input.mTexCoord0 * material.mUvTransform.xy + material.mUvTransform.zw;
    input.mTexCoord1 = input.mTexCoord1 * material.mUvTransform.xy + material.mUvTransform.zw;

    // Derivatives before discard and branches, for SampleGrad in divergent control flow.
    float2 uv0Dx = ddx( input.mTexCoord0 );
    float2 uv0Dy = ddy( input.mTexCoord0 );
    float2 uv1Dx = ddx( input.mTexCoord1 );
    float2 uv1Dy = ddy( input.mTexCoord1 );
    float3 worldDx = ddx( input.mFragmentWorldPos );
    float3 worldDy = ddy( input.mFragmentWorldPos );

    // Evaluate derivatives before discard and divergent light loops. Normal
    // maps and interpolated vertex normals do not describe the rasterized plane.
    float3 receiverNormal = cross( worldDx, worldDy );
    float receiverNormalLength = length( receiverNormal );
    receiverNormal = receiverNormalLength > 1e-12 ? receiverNormal / receiverNormalLength : normalize( input.mNormal );

    float3 flatNormal = SurfaceFaceNormal( worldDx, worldDy, input.mNormal );
    if ( MaterialBackfaceDiscard( input.mFaceFlags, input.mIsFrontFace ) ) {
        discard;
    }

    CameraInfo camera = ( ( BufferReference<CameraInfo> )parameters.mCameraPtr )[0];
    MaterialRaster raster = LoadMaterialRaster( material );
    if ( !UsesScreenSubsurface( material ) || raster.mScreenSubsurface.x <= 0.0 ||
         camera.mShadowDebugView != kShadowDebugViewOff || ( ( input.mFaceFlags >> 2 ) & 3u ) != 0 ) {
        discard;
    }
    OpenPbrTableBindings tables = camera.mOpenPbrTables;
    // Raster lights only: hybrid ray-traced lighting does not split the diffuse light the kernel
    // blurs from the sharp reflections.
    bool useRayLighting = false;

    SamplerState samplerCube = samplers[parameters.mSamplerCubeID];// Linear, clamped environment/LUT sampling.
    TextureCube prefilteredMap = texturesCube[parameters.mPrefilterCubeRtID];
    TextureCube irradianceMap = texturesCube[parameters.mIrradianceCubeRtID];
    Texture2D brdfLUT = textures2D[parameters.mBrdfColorTargetID];
    SamplerState samplerBasic = samplers[parameters.mSamplerBasicID];// Normal 2D samplers

    // OpenPBR's parameters, as the forward pass resolves them ( graph included ).
    MaterialGraphInputs graphInput = GetSurfaceGraphInputs( input.mTexCoord0, input.mFragmentWorldPos, normalize( input.mNormal ),
        float4( input.mVertexColor ), uv0Dx, uv0Dy, worldDx, worldDy );
    SetMaterialGraphView( graphInput, camera );
    MaterialGraphBinding graphBinding = LoadMaterialGraph( material );
    if ( input.mDrawIdentity != 0 ) {
        SetSurfaceGraphPlacement( graphInput, graphBinding, parameters.mScene, input.mDrawIdentity - 1 );
    }
    MaterialGraphResult graphResult = EvaluateMaterialGraph( graphBinding, graphInput, samplerBasic );
    graphResult.mMask &= material.mGraphOutputs;
    RasterMaterialTextures maps = MakeRasterMaterialTextures( material, samplerBasic, input.mTexCoord0, input.mTexCoord1, uv0Dx, uv0Dy, uv1Dx, uv1Dy );
    OpenPbrPoint surface = ResolveRasterOpenPbr( material, maps, float4( input.mVertexColor ), input.mFragmentWorldPos,
        abs( worldDx ) + abs( worldDy ), flatNormal, graphResult );

    bool transparentPass = ( parameters.mPrefilterMipLevelsAndSkybox & PBR_TRANSPARENT_SURFACE_PASS ) != 0;
    if ( MaterialSurfaceDiscard( material, surface.mOpacity, transparentPass ) ) {
        discard;
    }

    int normalTexture = GetMaterialTexture( material, MaterialMapNormal );
    float3 n = normalTexture >= 0
                   ? GetNormalFromMapGrad( textures2D[NonUniformResourceIndex( normalTexture )], samplerBasic, maps.GetUv( MaterialMapNormal ),
                         maps.GetUvDx( MaterialMapNormal ), maps.GetUvDy( MaterialMapNormal ), input.mNormal, worldDx, worldDy, material.mNormalScale )
                   : normalize( input.mNormal );
    if ( ( graphResult.mMask & GraphNormal ) != 0 ) {
        n = normalize( graphResult.mNormal.xyz );
    }
    if ( !MaterialFrontFacing( input.mFaceFlags, input.mIsFrontFace ) ) {
        n = -n;
    }

    float3 v = normalize( camera.mViewPosition.xyz - input.mFragmentWorldPos );
    float3 reflection = normalize( reflect( -v, n ) );
    float3 tangent = float3( 1.0, 0.0, 0.0 );
    if ( surface.mSpecularAnisotropy > 0.0 || surface.mCoatAnisotropy > 0.0 ) {
        float3 bitangent;
        GetAnisotropicFrame( n, worldDx, worldDy, uv0Dx, uv0Dy, surface.mSpecularRotation, tangent, bitangent );
    }
    OpenPbrRasterSurface shading = MakeOpenPbrRasterSurface( tables, surface, n, tangent, v );

    // The body's diffuse ( what the kernel blurs ), and the backlight through it.
    MaterialVolume volume = LoadMaterialVolume( material );
    float3 rate = GetSubsurfaceRate( saturate( volume.mSubsurfaceColorWeight.rgb ), volume.mSubsurfaceRadius.xyz );
    float subsurfaceWeight = GetScreenSubsurfaceWeight( material );
    float3 diffuseAlbedo = lerp( surface.mBaseColor, surface.mSubsurfaceColor, saturate( surface.mSubsurfaceWeight ) ) * surface.mBaseWeight * ( 1.0 - surface.mMetalness );
    float iorRatio = ( surface.mSpecularIor - 1.0 ) / ( surface.mSpecularIor + 1.0 );
    float3 areaF0 = lerp( float3( iorRatio * iorRatio ) * surface.mSpecularWeight, surface.mBaseColor * surface.mBaseWeight, surface.mMetalness ) *
                    surface.mSpecularColor;
    float3 cover = shading.mBxDF.mViewScale.rgb * ( 1.0 - shading.mBxDF.mFuzz.Reflected() );

    // Accumulate direct illumination only from the pixel cluster light list.
    float3 lightContribution = float3( 0.0 );
    float3 lightThrough = float3( 0.0 );
    float3 sharpSpecular = float3( 0.0 );

    LightIterator lights = GetLights( camera, input.mFragmentViewPos, input.mScreenPos );
    LightInfo light;

    while ( GetNextLight( lights, input.mFragmentWorldPos, light ) ) {
        if ( light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL && light.mDirection.w > 0.5 && camera.mAtmosphere != 0 ) {
            AtmosphereData atmosphere = ( ( BufferReference<AtmosphereData> )camera.mAtmosphere )[0];
            // The atmosphere's sunlight reaching this point already holds the illuminance.
            light.mDiffuse.xyz = AtmosSurfaceSun( atmosphere, input.mFragmentWorldPos,
                textures2D[camera.mAtmosphereTransmittance], samplers[camera.mAtmosphereSampler] );
            light.mIntensity = 1.0;
        }

        if ( light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ) {
            light.mDiffuse.rgb *= GetSunTransmittance( camera, input.mFragmentWorldPos, normalize( -light.mDirection.xyz ) );
        }

        // Hybrid direct lighting replaces punctual lights only; analytic raster area lights remain additive.
        if ( useRayLighting && parameters.mRayDirect != 0xffffffffu && light.mActiveLightType != LIGHT_TYPE_AREA ) {
            continue;
        }

        float3 contribution = float3( 0 );
        float3 lightSpecular = float3( 0 );

        if ( light.mActiveLightType == LIGHT_TYPE_AREA ) {
            AreaSurfaceLighting area = EvaluateAreaLight( light, input.mFragmentWorldPos, n, v,
                diffuseAlbedo, areaF0, surface.mSpecularColor, surface.mSpecularRoughness );
            if ( light.mAreaEmission.x != 0xffffffffu ) {
                Texture2D source = textures2D[NonUniformResourceIndex( light.mAreaEmission.x )];
                SamplerState sourceSampler = samplers[NonUniformResourceIndex( light.mAreaEmission.y )];
                area.mDiffuse *= AreaDiffuseTexture( light, input.mFragmentWorldPos, n, source, sourceSampler );
                area.mSpecular *= AreaSpecularTexture( light, area, surface.mSpecularRoughness, source, sourceSampler );
            }
            float3 radiance = light.mDiffuse.xyz * light.mIntensity * cover;
            contribution = radiance * area.mDiffuse;
            lightSpecular = radiance * area.mSpecular;
        }
        else {
            bool directional = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL;
            float3 toLight = directional ? -light.mDirection.xyz : light.mPosition.xyz - input.mFragmentWorldPos;
            float3 l = normalize( toLight );
            float3 illuminance = light.mDiffuse.xyz * light.mIntensity * ( directional ? 1.0 : GetPunctualAttenuation( light, toLight ) );
            contribution = illuminance * shading.EvaluateLight( tables, l, OpenPbrLobeDiffuse );
            lightSpecular = illuminance * shading.EvaluateLight( tables, l, OpenPbrLobeSpecular );
        }

        lightThrough += GetLightThrough( light, raster.mScreenSubsurface, rate, subsurfaceWeight, input.mFragmentWorldPos, n, -input.mFragmentViewPos.z );

        // Range, cone and surface-facing tests can eliminate the light.
        // Do not fetch its PCF taps when visibility cannot affect the result.
        if ( any( contribution != float3( 0.0 ) ) || any( lightSpecular != float3( 0.0 ) ) ) {
            float shadow = LightShadow( light, camera.mHairShadow, input.mFragmentWorldPos, receiverNormal, -input.mFragmentViewPos.z, input.mScreenPos.xyz );
            lightContribution += contribution * shadow;
            sharpSpecular += lightSpecular * shadow;
        }
    }

    if ( useRayLighting && parameters.mRayDirect != 0xffffffffu ) {
        lightContribution += textures2D[parameters.mRayDirect].Load( int3( int2( input.mScreenPos.xy ), 0 ) ).rgb;
    }

    // Image lighting stays sharp, as in the forward pass ( GetOpenPbrEnvironmentWeights ).
    float NdotV = clamp( dot( n, v ), 0.001, 1.0 );
    float3 iblDiffuse = float3( 0.0 );
    float3 iblSpecular = float3( 0.0 );
    bool environmentLighting = ( parameters.mPrefilterMipLevelsAndSkybox & 0x80000000u ) != 0u;

    if ( environmentLighting ) {
        float maxLod = max( float( parameters.mPrefilterMipLevelsAndSkybox & 0x00ffffffu ) - 1, 0 );
        float2 integratedBrdf = brdfLUT.SampleLevel( samplerCube, float2( NdotV, 1 - surface.mSpecularRoughness ), 0 ).rg;
        OpenPbrEnvironmentWeights environment = GetOpenPbrEnvironmentWeights( shading, tables, integratedBrdf, v );
        float3 sky = irradianceMap.SampleLevel( samplerCube, n, 0 ).rgb * parameters.mScaleIblAmbient;
        float3 ambient = GetAmbientLight( camera.mAmbientLight, input.mFragmentWorldPos, n, sky );
        float skyScale = GetAmbientReflectionScale( camera.mAmbientLight, ambient, sky );
        float3 diffuse = ambient * environment.mDiffuse;
        ReflectionProbeSet probes = GetPixelReflectionProbes( camera, input.mFragmentViewPos, input.mScreenPos );
        float3 specular = SampleSpecularEnvironment( prefilteredMap, samplerCube, probes, input.mFragmentWorldPos, reflection,
                              surface.mSpecularRoughness, surface.mSpecularRoughness * maxLod, skyScale ) * environment.mSpecular;
        if ( any( environment.mCoat > 0.0 ) ) {
            specular += SampleSpecularEnvironment( prefilteredMap, samplerCube, probes, input.mFragmentWorldPos, reflection,
                            surface.mCoatRoughness, surface.mCoatRoughness * maxLod, skyScale ) * environment.mCoat;
        }
        bool rayDiffuse = useRayLighting && ( parameters.mPrefilterMipLevelsAndSkybox & 0x40000000u ) != 0;
        bool raySpecular = useRayLighting && ( parameters.mPrefilterMipLevelsAndSkybox & 0x20000000u ) != 0;
        iblDiffuse = rayDiffuse ? float3( 0.0 ) : diffuse;
        iblSpecular = raySpecular ? float3( 0.0 ) : specular * parameters.mScaleIblAmbient;
    }

    // Screen-space and material occlusion affect ambient illumination only.
    float ambientOcclusion = 1.0;
    if ( environmentLighting ) {
        if ( parameters.mSsaoTextureID != 0xFFFFFFFFu ) {
            uint width;
            uint height;
            textures2D[parameters.mSsaoTextureID & kAoTextureIndexMask].GetDimensions( width, height );
            int2 pixel = clamp( int2( input.mScreenPos.xy ), int2( 0 ), int2( width, height ) - 1 );
            ambientOcclusion = pow( saturate( textures2D[parameters.mSsaoTextureID & kAoTextureIndexMask].Load( int3( pixel, 0 ) ).r ),
                max( parameters.mSsaoIntensity, 0.0 ) );
        }
        int occlusionTexture = GetMaterialTexture( material, MaterialMapOcclusion );
        if ( occlusionTexture >= 0 ) {
            ambientOcclusion *= lerp( 1.0, maps.Sample( MaterialMapOcclusion, occlusionTexture ).r, material.mOcclusionStrength );
        }
    }

    float specularOcclusion = GetSpecularOcclusion( NdotV, ambientOcclusion, surface.mSpecularRoughness );
    float3 iblLighting = iblDiffuse * ambientOcclusion + iblSpecular * specularOcclusion;

    // Emission, with a video screen's pixel grid and viewing angle ( Video_Helpers ).
    bool emissionUv0 = GetMaterialUvSet( material, MaterialMapEmission ) == 0;
    float3 emission = ApplyVideoDisplay( material, emissionUv0 ? input.mTexCoord0 : input.mTexCoord1,
        emissionUv0 ? uv0Dx : uv1Dx, emissionUv0 ? uv0Dy : uv1Dy, NdotV, GetOpenPbrViewedEmission( tables, surface, NdotV ) );

    // Explicit identity covers unlit/shadowed pixels too; luminance is not a mask.
    // The light is kept without the surface's color, which the composite puts back.
    float3 color = max( diffuseAlbedo, kDarkestAlbedo );
    output.mColor = float4( lightContribution / color + lightThrough, float( input.mMaterialIndex + 1u ) );
    output.mSpecular = float4( sharpSpecular, color.b );
    output.mAmbient = float4( iblLighting + emission, 0 );
    output.mIdentityDepth = float4( -input.mFragmentViewPos.z, color.rg, float( input.mDrawIdentity ) );
    return output;
}
