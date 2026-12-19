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

// Further ref: https://github.com/KhronosGroup/glTF-Sample-Viewer/blob/glTF-WebGL-PBR/shaders/pbr-frag.glsl
// https://github.com/KhronosGroup/glTF-Sample-Viewer.git (branch glTF-WebGL-PBR)

// Forward surface lighting: evaluate material maps, direct lights, shadow visibility and image-
// based lighting. The final radiance also accounts for the selected surface model, transmission
// and participating-media composition.

#pragma once

#include "base/PunctualLighting_Helpers.slang"
#include "base/AreaLighting_Helpers.slang"
#include "base/Atmosphere_Helpers.slang"
#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/WaterRefractionFrame_Helpers.slang"
#include "base/Clouds_Shadow.slang"
#include "base/ClusteringLights_Helpers.slang"
#include "base/Decal_Helpers.slang"
#include "base/DecalBuffer_Helpers.slang"
#include "base/Fog_Helpers.slang"
#include "base/HeightMapping_Helpers.slang"
#include "base/Hair_Types.slang"
#include "base/Lighting_Helpers.slang"
#include "base/Material_Helpers.slang"
#include "base/Math_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "base/MetallicRoughnessBRDF.slang"
#include "base/ReflectionProbe_Helpers.slang"
#include "base/ShadowMap_Helpers.slang"
#include "base/Video_Helpers.slang"
#include "base/SurfaceShading_Helpers.slang"
#include "base/Tonemap_Helpers.slang"
#include "base/Volume_Helpers.slang"
#include "base/Iridescence_Helpers.slang"
#include "base/Specular_Helpers.slang"
#include "base/EonDiffuse_Helpers.slang"

// Bit on mSsaoTextureID: the AO texture also holds a world-space bent normal in yzw
// ( CORTAO ). Matches kAoBentNormalBit in PostProcessModule.hh.
static const uint kAoBentNormalBit = 1u << 30;
static const uint kInvalidAoTexture = 0xFFFFFFFFu;

struct DrawParams {
    Pointer mScene;
    Pointer mInstances;

    Pointer mCameraPtr;

    Pointer mMaterialsPtr;

    Pointer mClusterPtr;
    Pointer mLightsPtr;

    float2 mGridSize1;
    float mGridSizeZ;
    uint mRayIndirect;

    uint mClusterBufferSize;
    float mSsaoIntensity;

    uint mSsaoTextureID;

    uint mBrdfColorTargetID;
    uint mPrefilterCubeRtID;
    uint mIrradianceCubeRtID;

    uint mSamplerCubeID;
    uint mSamplerBasicID;

    uint mActiveLightCount;

    uint mPrefilterMipLevelsAndSkybox;
    float mScaleIblAmbient;

    uint mRayDirect;

    uint mShadowInfoBufferID;
    uint mShadowRecordCount;
};

MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_STRUCTURED_SRV buffers;
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures2D;
MKT_DECLARE_TEXTURE_SRV( TextureCube ) texturesCube;

// Reflection probe cubes come from the same bindless cube array as the sky's.
struct PbrProbeCubes : IReflectionProbeCubes {
    SamplerState mSampler;

    float3 SampleCube( uint cube, float3 direction, float lod ) {
        return texturesCube[NonUniformResourceIndex( cube )].SampleLevel( mSampler, direction, lod ).rgb;
    }
};

// The specular environment along @p ray at @p position: the reflection probes' share, the sky the rest.
float3 SampleSpecularEnvironment( TextureCube sky, SamplerState sampler, uint64_t probes, float3 position, float3 ray, float roughness, float skyLod ) {
    PbrProbeCubes cubes = { sampler };
    float remaining;
    float3 local = EvaluateReflectionProbes( cubes, probes, position, ray, roughness, remaining );

    return remaining > kReflectionProbeMinWeight ? local + remaining * sky.SampleLevel( sampler, ray, skyLod ).rgb : local;
}

// Decal textures come from the same bindless arrays as the material's.
struct PbrDecalTextures : IDecalTextures {
    float4 SampleGrad( uint texture, uint sampler, float2 uv, float2 dx, float2 dy ) {
        return textures2D[NonUniformResourceIndex( texture )].SampleGrad( samplers[NonUniformResourceIndex( sampler )], uv, dx, dy );
    }
};

#if defined( MKT_PBR_VISIBILITY )
// The visibility-buffer compute entry assembles these per thread from its own
// push constants and a per-frame buffer (128 bytes of draw state do not fit
// beside the visibility-buffer bindings).
static DrawParams parameters;
#else
MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );
#endif

struct BaseInputs {
    float3 mIridescence;
    float3 mBaseColor;
    float3 mBaseDiffuseColor;
    bool mCustomSpecular;
    float3 mDielectricF0;
    float mSpecularStrength;
    float4 mSheen;
    bool mUseSimplerVisibilityTerm;
    float mSheenAlbedo;
    float3 mCoatNormal;
    uint mModel;
    float4 mSettings;
    float mBands;
    float mPerceptualRoughness;
    float mMetallic;
    float3 mSpecularEnvironmentR0;
    float3 mSpecularEnvironmentR90;
    float mAlphaRoughness;
    float3 mDiffuseColor;
    float3 mSpecularColor;

    // OpenPBR lobes: EON diffuse roughness; anisotropy along mTangent ( mBitangent
    // completes the frame ); the coat's tint and darkening over the base, and its F0.
    float mDiffuseRoughness;
    float mAnisotropy;
    float3 mTangent;
    float3 mBitangent;
    float3 mCoatSubstrate;
    float mCoatF0;
};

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

// Calculation of the lighting contribution from an optional Image Based Light source.
// Use the split-sum environment approximation: diffuse irradiance plus roughness-prefiltered
// specular radiance. Ray-lit lobes are omitted here so hybrid lighting does not add them twice.
float3 GetIBLContribution( float NdotV, float3 diffuseColor, float3 specularColor, float specularF90, float perceptualRoughness, float3 n,
    float3 reflection, Texture2D brdfLut, TextureCube irradianceMap, TextureCube prefilterMap,
    SamplerState sampler, bool useRayLighting, out float3 environmentSpecular,
    float3 film, float3 dielectricF0, float3 metalF0, float metallic, float3 baseDiffuseColor, float3 position, uint64_t probes ) {
    // Avoid rough reflections sample invalid mip levels
    float lod = perceptualRoughness * ( ( parameters.mPrefilterMipLevelsAndSkybox & 0x07ffffffu ) - 1 );

    // retrieve a scale and bias to F0. See [1], Figure 3
    float3 brdf = brdfLut.SampleLevel( sampler, float2( NdotV, 1.0 - perceptualRoughness ), 0 ).rgb;

    // Convolved environment maps already contain linear radiance. Add it to
    // direct lighting before the final exposure/tone-map pass; tone-mapping and
    // decoding it here crushes ambient light and applies exposure twice.
    float3 diffuseLight = irradianceMap.SampleLevel( sampler, n, 0 ).rgb;
    float3 specularLight = SampleSpecularEnvironment( prefilterMap, sampler, probes, position, reflection, perceptualRoughness, lod );

    float3 diffuse = diffuseLight * diffuseColor;
    float3 specular = specularLight * ( specularColor * brdf.x + specularF90 * brdf.y );

    if ( film.x > 0.0 ) {
        // The prefilter retains Mikoto's roughness convolution; the Fresnel
        // colour is evaluated at NdotV as an environment-light approximation.
        // Direct/path-traced lights instead evaluate the actual VdotH below.
        float3 filmFresnel = GetIridescenceLayerFresnel( dielectricF0, metalF0, metallic, NdotV, film );
        specular = lerp( specular, specularLight * filmFresnel * ( brdf.x + brdf.y ), film.x );
        float transmission = GetIridescenceDiffuseTransmission( dielectricF0, NdotV, film );
        diffuse = lerp( diffuse, diffuseLight * baseDiffuseColor * transmission, film.x );
    }

    diffuse *= parameters.mScaleIblAmbient;
    specular *= parameters.mScaleIblAmbient;

    // Ray-traced diffuse already includes visibility and sky illumination.
    // Replace only the enabled lobe to avoid counting environment light twice.
    bool rayDiffuse = useRayLighting && ( parameters.mPrefilterMipLevelsAndSkybox & 0x40000000u ) != 0;
    bool raySpecular = useRayLighting && ( parameters.mPrefilterMipLevelsAndSkybox & 0x20000000u ) != 0;
    environmentSpecular = raySpecular ? float3( 0.0 ) : specular;
    return ( rayDiffuse ? float3( 0.0 ) : diffuse ) + environmentSpecular;
}

// The base BRDF times n.l for one punctual light, shared by directional, point and spot lights:
//
//   diffuse  = ( 1 - F ) f_d,      f_d Burley, or EON with a diffuse roughness ( EonDiffuse_Helpers.slang )
//   specular = F D G / ( 4 n.l n.v ), or F D V with the anisotropic GGX lobe along the tangent
//
// with the iridescent film over both when present. The layers above ( sheen, coat ) follow in SurfaceDirect.
float3 EvaluatePunctualBrdf( float3 n, float3 v, float3 l, BaseInputs inputs ) {
    float3 h = normalize( l + v );

    float NdotL = clamp( dot( n, l ), 0.001, 1.0 );
    float NdotV = clamp( abs( dot( n, v ) ), 0.001, 1.0 );
    float NdotH = clamp( dot( n, h ), 0.0, 1.0 );
    float LdotH = clamp( dot( l, h ), 0.0, 1.0 );
    float VdotH = clamp( dot( v, h ), 0.0, 1.0 );

    PBRInfo pbrInputs = PBRInfo( NdotL, NdotV, NdotH, LdotH, VdotH, inputs.mPerceptualRoughness, inputs.mMetallic,
        inputs.mSpecularEnvironmentR0, inputs.mSpecularEnvironmentR90, inputs.mAlphaRoughness,
        inputs.mDiffuseColor, inputs.mSpecularColor );

    float3 F = SpecularReflection( pbrInputs );
    if ( inputs.mIridescence.x > 0.0 ) {
        F = lerp( F, GetIridescenceLayerFresnel( inputs.mDielectricF0 * inputs.mSpecularStrength,
            inputs.mBaseColor, inputs.mMetallic, VdotH, inputs.mIridescence ), inputs.mIridescence.x );
    }

    // Specular: isotropic G / ( 4 n.l n.v ), or the anisotropic visibility, which already holds that division.
    float3 specular;
    if ( inputs.mAnisotropy > 0.0 ) {
        float2 alphas = GetAnisotropicAlphas( inputs.mAlphaRoughness, inputs.mAnisotropy );
        float D = AnisotropicDistribution( alphas, NdotH, dot( inputs.mTangent, h ), dot( inputs.mBitangent, h ) );
        float V = AnisotropicVisibility( alphas, NdotV, dot( inputs.mTangent, v ), dot( inputs.mBitangent, v ),
            NdotL, dot( inputs.mTangent, l ), dot( inputs.mBitangent, l ) );
        specular = F * D * V;
    }
    else {
        specular = F * GeometricOcclusion( pbrInputs ) * MicrofacetDistribution( pbrInputs ) / ( 4.0 * NdotL * NdotV );
    }

    // Diffuse: what the dielectric interface lets through ( ks + kd = 1 ), Burley or EON.
    float LdotV = dot( l, v );
    float3 ordinaryFresnel = SpecularReflection( pbrInputs );
    float3 diffuseLobe = inputs.mDiffuseRoughness > 0.0 ?
        EvaluateEon( inputs.mDiffuseColor, inputs.mDiffuseRoughness, NdotL, NdotV, LdotV ) : DiffuseBurley( pbrInputs );
    float3 diffuse = ( inputs.mCustomSpecular ? float3( GetSpecularDiffuseScale(
        inputs.mDielectricF0, inputs.mSpecularStrength, VdotH ) ) : 1.0 - ordinaryFresnel ) * diffuseLobe;
    if ( inputs.mIridescence.x > 0.0 ) {
        PBRInfo filmInputs = pbrInputs;
        filmInputs.mDiffuseColor = inputs.mBaseDiffuseColor;
        float3 filmLobe = inputs.mDiffuseRoughness > 0.0 ?
            EvaluateEon( inputs.mBaseDiffuseColor, inputs.mDiffuseRoughness, NdotL, NdotV, LdotV ) : DiffuseBurley( filmInputs );
        float transmission = GetIridescenceDiffuseTransmission( inputs.mDielectricF0 * inputs.mSpecularStrength,
            VdotH, inputs.mIridescence );
        diffuse = lerp( diffuse, transmission * filmLobe, inputs.mIridescence.x );
    }

    return NdotL * ( diffuse + specular );
}

float3 ComputeDirectionalLightContribution( float3 n, float3 v, LightInfo lightInfo, BaseInputs inputs, float visibility = 1.0 ) {
    float3 l = normalize(
        -lightInfo.mDirection
            .xyz );               // Vector from surface point to light (multiply by -1 because otherwise wrong face is lit)

    // Illuminance ( color × mIntensity ) times the BRDF, which holds the cosine law
    float3 color = lightInfo.mDiffuse.xyz * lightInfo.mIntensity * SurfaceDirect(
                                               EvaluatePunctualBrdf( n, v, l, inputs ),
                                               inputs.mDiffuseColor, inputs.mSpecularColor, inputs.mPerceptualRoughness,
                                               n, v, l, inputs.mModel, inputs.mSettings, inputs.mBands, visibility, inputs.mCoatNormal, 1.0, inputs.mSheen, inputs.mUseSimplerVisibilityTerm, inputs.mSheenAlbedo,
                                              inputs.mCoatSubstrate, inputs.mCoatF0 );

    return color;
}

float3 ComputePointlLightContribution( float3 n, float3 v, LightInfo lightInfo, BaseInputs inputs, float3 worldPos, float visibility = 1.0 ) {
    const float3 lightVector = lightInfo.mPosition.xyz - worldPos;
    const float distance = length( lightVector );

    // Illuminance at the point: luminous intensity × falloff ( PunctualLighting_Helpers.slang ).
    const float3 lightIntensity = lightInfo.mDiffuse.xyz * lightInfo.mIntensity * GetPunctualAttenuation( lightInfo, lightVector );

    const float3 l = lightVector / max( distance, 1e-5 );

    // Obtain final intensity as reflectance (BRDF) scaled by the energy of the light (cosine law)
    const float3 color = lightIntensity * SurfaceDirect(
                                              EvaluatePunctualBrdf( n, v, l, inputs ),
                                              inputs.mDiffuseColor, inputs.mSpecularColor, inputs.mPerceptualRoughness,
                                              n, v, l, inputs.mModel, inputs.mSettings, inputs.mBands, visibility, inputs.mCoatNormal, 1.0, inputs.mSheen, inputs.mUseSimplerVisibilityTerm, inputs.mSheenAlbedo,
                                              inputs.mCoatSubstrate, inputs.mCoatF0 );

    return color;
}

float3 ComputeSpotLightContribution( float3 n, float3 v, LightInfo lightInfo, BaseInputs inputs, float3 worldPos, float visibility = 1.0 ) {
    float3 lightVector = lightInfo.mPosition.xyz - worldPos;

    float distance = length( lightVector );
    float3 l = lightVector / max( distance, 1e-5 );

    // The point light's falloff masked by the cone ( PunctualLighting_Helpers.slang ).
    const float3 lightIntensity = lightInfo.mDiffuse.xyz * lightInfo.mIntensity * GetPunctualAttenuation( lightInfo, lightVector );

    // Obtain final intensity as reflectance (BRDF) scaled by the energy of the light (cosine law)
    float3 color = lightIntensity * SurfaceDirect(
                                        EvaluatePunctualBrdf( n, v, l, inputs ),
                                        inputs.mDiffuseColor, inputs.mSpecularColor, inputs.mPerceptualRoughness,
                                        n, v, l, inputs.mModel, inputs.mSettings, inputs.mBands, visibility, inputs.mCoatNormal, 1.0, inputs.mSheen, inputs.mUseSimplerVisibilityTerm, inputs.mSheenAlbedo,
                                              inputs.mCoatSubstrate, inputs.mCoatF0 );

    return color;
}

struct FSOutput {
    float4 mColor : SV_Target0;
// Export the surface response and existing environment-specular fallback for SSR. The
// reflection compositor can then replace the matching lobe without duplicating its energy.
#if defined( MKT_SSR_CAPTURE )
    float4 mSurfaceResponse : SV_Target1;
    float4 mEnvironmentSpecular : SV_Target2;
#endif
};

// Read the small record tail before selecting a face matrix. Keeping the six matrices out of
// the temporary metadata avoids expensive dynamically indexed local arrays.
ShadowMetadata LoadShadowMetadata( uint recordIndex ) {
    return buffers[parameters.mShadowInfoBufferID].LoadByteOffset<ShadowMetadata>(
        recordIndex * sizeof( ShadowRecord ) + ShadowMetadataOffset );
}

// Address one matrix within the CPU-mirrored ShadowRecord. The face index is a cascade for
// directional lights and a cube face for point lights.
float4x4 LoadShadowMatrix( uint recordIndex, uint face ) {
    return buffers[parameters.mShadowInfoBufferID].LoadByteOffset<float4x4>( recordIndex * sizeof( ShadowRecord ) +
                                                                             face * sizeof( float4x4 ) );
}

// Compare the stored blocker with the receiver plane at this exact texel center. Evaluating the
// geometric receiver plane reduces false self-shadowing on sloped surfaces.
float CompareShadowTexel( ShadowMetadata record, float4x4 viewProjection, Texture2D texture, int2 dimensions,
    int2 pixel, float3 ndc, float3 receiverWorld, float3 receiverNormal, float bias ) {
    if ( any( pixel < 0 ) || any( pixel >= dimensions ) ) {
        return 1;
    }
    float2 texelUV = ( float2( pixel ) + 0.5 ) / float2( dimensions );
    float storedDepth = texture.Load( int3( pixel, 0 ) ).r;
    float receiverDepth;
    if ( record.mLightType == LIGHT_TYPE_DIRECTIONAL ) {
        receiverDepth = DirectionalShadowReceiverDepth( viewProjection, texelUV, ndc, receiverNormal );
    }
    else {
        receiverDepth = LocalShadowReceiverDepth( viewProjection, texelUV, receiverWorld, receiverNormal,
            record.mPositionRange );
    }
    if ( receiverDepth < 0.0 || receiverDepth >= 1.0 ) {
        return 1.0;
    }
    return receiverDepth - bias <= storedDepth ? 1.0 : 0.0;
}

// Project a world-space sample into one light face and perform a receiver-aware depth
// comparison. Samples outside the map contribute unoccluded visibility.
float ShadowTexel( uint recordIndex, ShadowMetadata record, uint face, float3 sampleWorld, float3 receiverWorld,
    float3 receiverNormal, float bias ) {
    float4x4 viewProjection = LoadShadowMatrix( recordIndex, face );
    float4 clip = mul( viewProjection, float4( sampleWorld, 1 ) );
    if ( clip.w <= 0 ) {
        return 1;
    }
    float3 ndc = clip.xyz / clip.w;
    if ( ndc.z < 0 || ndc.z > 1 || any( abs( ndc.xy ) > 1 ) ) {
        return 1;
    }
    float2 uv = float2( ndc.x * .5 + .5, .5 - ndc.y * .5 );
    Texture2D texture = textures2D[NonUniformResourceIndex( record.TextureID( face ) )];
    uint width;
    uint height;
    texture.GetDimensions( width, height );
    int2 pixel = int2( uv * float2( width, height ) );
    return CompareShadowTexel( record, viewProjection, texture, int2( width, height ), pixel, ndc, receiverWorld,
        receiverNormal, bias );
}

// Percentage-closer soft shadows: blocker search, geometric penumbra, filtering.
// Fernando, "Percentage-Closer Soft Shadows", SIGGRAPH 2005:
// https://download.nvidia.com/developer/presentations/2005/SIGGRAPH/PCSS.pdf
// Myers, Fernando and Bavoil's 2008 integration guide supplies the three-stage
// implementation below: blocker search, penumbra estimate
//   w_penumbra = ( d_receiver - d_blocker ) * w_light / d_blocker
// (directional lights, with parallel rays, drop the division by d_blocker)
// and filtering over that width.
// https://developer.download.nvidia.com/assets/gamedev/docs/PCSS_Integration.pdf
//
// Taps lie on a golden-angle (Vogel) disk, r_i = sqrt( ( i + 0.5 ) / N ), phi_i = i * 2.39996,
// which spreads them evenly over the disk area. Blocker search and filtering share the
// disk; the fallback PCF uses a 3x3 neighbourhood.
static const uint kShadowDiskSampleCount = 24;
static const uint kShadowPcfTapCount = 9;
static const float kShadowGoldenAngle = 2.39996323;

float2 ShadowDisk( uint index ) {
    float angle = float( index ) * kShadowGoldenAngle;
    return float2( cos( angle ), sin( angle ) ) * sqrt( ( float( index ) + 0.5 ) / float( kShadowDiskSampleCount ) );
}

// Search for blockers and estimate filter radius from blocker/receiver separation and light
// size. A negative result means the search found no blocking samples.
float ShadowPenumbra( ShadowMetadata record, float4x4 matrix, Texture2D texture,
    uint2 dimensions, float2 uv, float3 ndc, float3 world, float3 normal, float bias ) {
    if ( record.mBias.w == 0 || record.mBias.z <= 0 ) {
        return 0;
    }
    bool distant = record.mLightType == LIGHT_TYPE_DIRECTIONAL;
    float receiver = distant ? ndc.z : LocalShadowDepth( world, record.mPositionRange );
    // Directional world units -> UV and normalized depth; point source angular size.
    float uvScale = distant ? 0.5 * length( matrix[0].xyz ) : 0.5;
    float search = distant ? record.mBias.z / max( length( matrix[2].xyz ), 1e-6 ) * uvScale : record.mBias.z / max( length( world - record.mPositionRange.xyz ), 0.001 ) * uvScale;
    search = min( search, 0.1 );
    float blockers = 0;
    float sum = 0;
    for ( uint i = 0; i < kShadowDiskSampleCount; ++i ) {
        int2 pixel = int2( ( uv + ShadowDisk( i ) * search ) * float2( dimensions ) );
        if ( any( pixel < 0 ) || any( pixel >= int2( dimensions ) ) ) {
            continue;
        }
        float stored = texture.Load( int3( pixel, 0 ) ).r;
        float2 tapUV = ( float2( pixel ) + 0.5 ) / float2( dimensions );
        float plane = distant ? DirectionalShadowReceiverDepth( matrix, tapUV, ndc, normal ) : LocalShadowReceiverDepth( matrix, tapUV, world, normal, record.mPositionRange );
        if ( plane > 0 && stored < plane - bias ) {
            sum += stored;
            blockers += 1;
        }
    }
    if ( blockers == 0 ) {
        return -1;
    }
    float blocker = sum / blockers;
    float radius = distant ? max( receiver - blocker, 0 ) / max( length( matrix[2].xyz ), 1e-6 ) * record.mBias.z * uvScale : record.mBias.z * max( receiver - blocker, 0 ) / max( blocker, 0.0001 ) / max( length( world - record.mPositionRange.xyz ), 0.001 ) * uvScale;
    return min( radius, 0.1 );
}

// Average nearby depth comparisons instead of filtering raw depth. The filter stays tied to
// receiver geometry so map bias and sloping surfaces use compatible depths.
float ShadowPCF( uint recordIndex, ShadowMetadata record, uint face, float3 world, float3 normal, float bias ) {
    // All nine taps use one face and receiver projection. Keep matrix loads,
    // descriptor lookup, dimensions and the clip test outside the filter loop.
    float4x4 viewProjection = LoadShadowMatrix( recordIndex, face );
    // Orthographic row 2 maps world-space distances along the light's
    // depth axis to normalized depth. Keep contact bias constant across
    // cascades even when their caster padding/depth spans differ.
    if ( record.mLightType == LIGHT_TYPE_DIRECTIONAL ) {
        bias *= length( viewProjection[2].xyz );
    }
    float4 clip = mul( viewProjection, float4( world, 1 ) );
    if ( clip.w <= 0 ) {
        return 1;
    }
    float3 ndc = clip.xyz / clip.w;
    if ( ndc.z < 0 || ndc.z > 1 || any( abs( ndc.xy ) > 1 ) ) {
        return 1;
    }
    Texture2D texture = textures2D[NonUniformResourceIndex( record.TextureID( face ) )];
    uint width;
    uint height;
    texture.GetDimensions( width, height );
    float2 uv = float2( ndc.x * .5 + .5, .5 - ndc.y * .5 );
    int2 pixel = int2( uv * float2( width, height ) );
    float penumbra = ShadowPenumbra( record, viewProjection, texture, uint2( width, height ), uv, ndc, world, normal, bias );
    if ( penumbra < 0 ) {
        return 1;
    }
    if ( penumbra > 0 ) {
        float visibility = 0;
        for ( uint i = 0; i < kShadowDiskSampleCount; ++i ) {
            int2 tap = int2( ( uv + ShadowDisk( i ) * penumbra ) * float2( width, height ) );
            visibility += CompareShadowTexel( record, viewProjection, texture, int2( width, height ), tap, ndc, world, normal, bias );
        }
        return visibility / float( kShadowDiskSampleCount );
    }
    float sum = 0;
    for ( int y = -kShadowPcfRadius; y <= kShadowPcfRadius; ++y ) {
        for ( int x = -kShadowPcfRadius; x <= kShadowPcfRadius; ++x ) {
            sum += CompareShadowTexel( record, viewProjection, texture, int2( width, height ), pixel + int2( x, y ),
                ndc, world, normal, bias );
        }
    }
    return sum / float( kShadowPcfTapCount );
}

// Why a directional light does or does not read the screen-space visibility image at a
// fragment. Every path but the first falls back to per-pixel PCF ( with PCSS, 24 blocker
// and 24 filter taps per cascade ), so the "Shadow path" output colours them apart.
static const uint kShadowPathVisibilityImage = 0;  // the filtered visibility image is read
static const uint kShadowPathNotCameraReceiver = 1;// a pass that is not the camera's ( water refraction )
static const uint kShadowPathNoVisibilityImage = 2;// soft shadows are off: no image this frame
static const uint kShadowPathOutsideReceiver = 3;  // the pixel lies outside the receiver image
static const uint kShadowPathDepthMismatch = 4;    // the receiver image holds another depth

// Largest device-depth difference at which the receiver image still counts as this fragment.
static const float kReceiverDepthTolerance = 2e-6;

// Cached directional visibility is valid only when its camera-depth receiver matches the
// shaded fragment. receiverDepth is the stored depth, or 0 when the image was not read.
uint DirectionalShadowPath( ShadowMetadata record, float3 screenPosition, out float receiverDepth ) {
    receiverDepth = 0;
    if ( ( parameters.mPrefilterMipLevelsAndSkybox & kPbrWaterRefractionPass ) != 0 ) {
        return kShadowPathNotCameraReceiver;
    }
    uint receiverImage = record.TextureID( kDirectionalReceiverSlot );
    if ( record.TextureID( kDirectionalVisibilitySlot ) == kMissingShadowTexture || receiverImage == kMissingShadowTexture ) {
        return kShadowPathNoVisibilityImage;
    }
    Texture2D receivers = textures2D[NonUniformResourceIndex( receiverImage )];
    uint width;
    uint height;
    receivers.GetDimensions( width, height );
    int2 pixel = int2( screenPosition.xy );
    if ( any( pixel >= int2( width, height ) ) ) {
        return kShadowPathOutsideReceiver;
    }
    receiverDepth = receivers.Load( int3( pixel, 0 ) ).r;
    return abs( receiverDepth - screenPosition.z ) <= kReceiverDepthTolerance ? kShadowPathVisibilityImage : kShadowPathDepthMismatch;
}

// Select the directional cascade or local-light face and evaluate visibility.
float LightShadow( LightInfo light, float3 world, float3 normal, float viewDepth, float3 screenPosition ) {
    if ( light.mShadowIndex < 0 || uint( light.mShadowIndex ) >= parameters.mShadowRecordCount ) {
        return 1;
    }
    uint recordIndex = uint( light.mShadowIndex );
    ShadowMetadata record = LoadShadowMetadata( recordIndex );
    if ( record.mFaceCount == 0 || record.mLightType != light.mActiveLightType ) {
        return 1;
    }
    float3 toLight = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ? normalize( -light.mDirection.xyz )
                                                                     : normalize( light.mPosition.xyz - world );
    float bias = record.mBias.x + record.mBias.y * ( 1 - saturate( abs( dot( normal, toLight ) ) ) );
    if ( light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ) {
        bool cameraReceiver = ( parameters.mPrefilterMipLevelsAndSkybox & kPbrWaterRefractionPass ) == 0;
        float contact = !cameraReceiver || record.TextureID( kDirectionalReceiverSlot ) == kMissingShadowTexture ? 1 :
            GrassContactVisibility( textures2D[NonUniformResourceIndex( record.TextureID( kDirectionalReceiverSlot ) )], screenPosition, false );
        // Tardif's filtered visibility applies only to the camera-depth receiver.
        // Transparent layers and uncovered MSAA samples retain per-surface shadow comparisons.
        // https://alextardif.com/shadowmapping.html
        float receiverDepth;
        if ( DirectionalShadowPath( record, screenPosition, receiverDepth ) == kShadowPathVisibilityImage ) {
            Texture2D visibilityImage = textures2D[NonUniformResourceIndex( record.TextureID( kDirectionalVisibilitySlot ) )];
            return min( contact, visibilityImage.Load( int3( int2( screenPosition.xy ), 0 ) ).r );
        }
        if ( viewDepth <= 0 || viewDepth > record.mCascadeSplits.w ) {
            return 1;
        }
        uint cascade = 0;
        while ( cascade + 1 < record.mFaceCount && viewDepth > record.mCascadeSplits[cascade] ) {
            ++cascade;
        }
        float visibility = ShadowPCF( recordIndex, record, cascade, world, normal, bias );
        float start = cascade == 0 ? record.mPositionRange.w : record.mCascadeSplits[cascade - 1];
        float blend = saturate( ( viewDepth - lerp( start, record.mCascadeSplits[cascade], .9 ) ) /
                                max( ( record.mCascadeSplits[cascade] - start ) * .1, .0001 ) );
        if ( blend > 0 ) {
            float next = cascade + 1 < record.mFaceCount
                             ? ShadowPCF( recordIndex, record, cascade + 1, world, normal, bias )
                             : 1;
            visibility = lerp( visibility, next, blend );
        }
        // Use the stronger occlusion instead of counting the same canopy twice.
        return min( visibility, contact );
    }
    if ( light.mActiveLightType == LIGHT_TYPE_POINT ) {
        float3 delta = world - record.mPositionRange.xyz;
        float distance = length( delta );
        if ( distance < 1e-5 || distance >= record.mPositionRange.w ) {
            return 1;
        }
        float3 direction = delta / distance;
        float3 up = abs( direction.y ) < .99 ? float3( 0, 1, 0 ) : float3( 0, 0, 1 );
        float3 tangent = normalize( cross( direction, up ) );
        float3 bitangent = cross( direction, tangent );
        uint width;
        uint height;
        textures2D[NonUniformResourceIndex( record.TextureID( 0 ) )].GetDimensions( width, height );
        float filterRadius = 2.0 / width;
        if ( record.mBias.w != 0 && record.mBias.z > 0 ) {
            float blockers = 0;
            float blockerSum = 0;
            float search = min( record.mBias.z / distance, 0.2 );
            for ( uint i = 0; i < kShadowDiskSampleCount; ++i ) {
                float2 offset = ShadowDisk( i ) * search;
                float3 ray = normalize( direction + tangent * offset.x + bitangent * offset.y );
                uint face = PointShadowFace( ray );
                float4x4 matrix = LoadShadowMatrix( recordIndex, face );
                float4 clip = mul( matrix, float4( record.mPositionRange.xyz + ray * distance, 1 ) );
                float2 uv = float2( clip.x / clip.w * .5 + .5, .5 - clip.y / clip.w * .5 );
                int2 pixel = clamp( int2( uv * float2( width, height ) ), 0, int2( width, height ) - 1 );
                float stored = textures2D[NonUniformResourceIndex( record.TextureID( face ) )].Load( int3( pixel, 0 ) ).r;
                float receiver = LocalShadowReceiverDepth( matrix, ( float2( pixel ) + 0.5 ) / float2( width, height ), world, normal, record.mPositionRange );
                if ( receiver > 0 && stored < receiver - bias ) {
                    blockerSum += stored * record.mPositionRange.w;
                    blockers += 1;
                }
            }
            if ( blockers == 0 ) {
                return 1;
            }
            float blocker = blockerSum / blockers;
            filterRadius = min( record.mBias.z * max( distance - blocker, 0 ) / max( blocker * distance, 0.0001 ), 0.2 );
            float visibility = 0;
            for ( uint i = 0; i < kShadowDiskSampleCount; ++i ) {
                float2 offset = ShadowDisk( i ) * filterRadius;
                float3 ray = normalize( direction + tangent * offset.x + bitangent * offset.y );
                visibility += ShadowTexel( recordIndex, record, PointShadowFace( ray ), record.mPositionRange.xyz + ray * distance, world, normal, bias );
            }
            return visibility / float( kShadowDiskSampleCount );
        }
        float sum = 0;
        // Re-select the face for every filter ray, including across cube seams.
        for ( int y = -kShadowPcfRadius; y <= kShadowPcfRadius; ++y ) {
            for ( int x = -kShadowPcfRadius; x <= kShadowPcfRadius; ++x ) {
                float3 ray = normalize( direction + ( tangent * x + bitangent * y ) * ( 2.0 / width ) );
                sum += ShadowTexel( recordIndex, record, PointShadowFace( ray ),
                    record.mPositionRange.xyz + ray * distance, world, normal, bias );
            }
        }
        return sum / float( kShadowPcfTapCount );
    }
    return ShadowPCF( recordIndex, record, 0, world, normal, bias );
}


// Shadow debug views tint the first shadowed directional light's diagnosis over the shaded
// image; pixels without one stay dark grey.
static const float kShadowDebugTintWeight = 0.75;
static const float3 kShadowDebugUnshadowed = float3( 0.15 );
static const float3 kCascadePalette[4] = { float3( 0.9, 0.15, 0.12 ), float3( 0.15, 0.8, 0.25 ), float3( 0.15, 0.35, 1.0 ),
    float3( 0.9, 0.7, 0.15 ) };

// Shadow-path colours. A depth mismatch within kShadowPathNearMissScale tolerances is a
// precision miss ( the prepass and this pass disagree by a few bits ); larger ones say which
// surface the receiver image holds instead.
static const float kShadowPathNearMissScale = 100.0;
static const float3 kShadowPathImageColor = float3( 0.15, 0.85, 0.25 );         // green: image read
static const float3 kShadowPathNearMissColor = float3( 0.95, 0.85, 0.1 );       // yellow: precision miss
static const float3 kShadowPathNearerReceiverColor = float3( 0.95, 0.15, 0.1 ); // red: a nearer surface covers the pixel
static const float3 kShadowPathMissingReceiverColor = float3( 0.85, 0.2, 0.9 ); // magenta: this fragment is absent ( farther or empty )
static const float3 kShadowPathOutsideReceiverColor = float3( 0.1, 0.9, 0.95 ); // cyan: pixel outside the receiver image
static const float3 kShadowPathNoImageColor = float3( 0.2, 0.35, 1.0 );         // blue: soft shadows off
static const float3 kShadowPathNotCameraColor = float3( 1.0 );                  // white: not the camera's pass

// The cascade that shades viewDepth, blended over the same interval as LightShadow.
float3 CascadeTint( ShadowMetadata record, float viewDepth ) {
    if ( viewDepth <= 0.0 || viewDepth > record.mCascadeSplits.w ) {
        return kShadowDebugUnshadowed;
    }
    uint cascade = 0;
    while ( cascade + 1 < record.mFaceCount && viewDepth > record.mCascadeSplits[cascade] ) {
        ++cascade;
    }
    float start = cascade == 0 ? record.mPositionRange.w : record.mCascadeSplits[cascade - 1];
    float blend = saturate( ( viewDepth - lerp( start, record.mCascadeSplits[cascade], 0.9 ) ) /
                            max( ( record.mCascadeSplits[cascade] - start ) * 0.1, 0.0001 ) );
    float3 next = cascade + 1 < record.mFaceCount ? kCascadePalette[min( cascade + 1, 3u )] : kShadowDebugUnshadowed;
    return lerp( kCascadePalette[min( cascade, 3u )], next, blend );
}

// Why this fragment did or did not read the visibility image, from the same test LightShadow runs.
float3 ShadowPathTint( CameraInfo camera, ShadowMetadata record, float viewDepth, float3 screenPosition ) {
    float receiverDepth;
    switch ( DirectionalShadowPath( record, screenPosition, receiverDepth ) ) {
        case kShadowPathVisibilityImage:
            return kShadowPathImageColor;
        case kShadowPathNotCameraReceiver:
            return kShadowPathNotCameraColor;
        case kShadowPathNoVisibilityImage:
            return kShadowPathNoImageColor;
        case kShadowPathOutsideReceiver:
            return kShadowPathOutsideReceiverColor;
        default:
            break;
    }
    if ( abs( receiverDepth - screenPosition.z ) <= kReceiverDepthTolerance * kShadowPathNearMissScale ) {
        return kShadowPathNearMissColor;
    }
    // View depth follows from device depth alone, so the projection's centre ray converts it.
    // An empty receiver ( the far plane ) converts to an infinite or far depth.
    float receiverViewDepth = -CameraViewFromDepth( camera, float2( 0.0 ), receiverDepth ).z;
    return receiverViewDepth < viewDepth ? kShadowPathNearerReceiverColor : kShadowPathMissingReceiverColor;
}

// Debug tint for the first shadowed directional light, the one the views describe.
float3 ShadowDebugTint( CameraInfo camera, float viewDepth, float3 screenPosition ) {
    for ( uint index = 0; index < parameters.mShadowRecordCount; ++index ) {
        ShadowMetadata record = LoadShadowMetadata( index );
        if ( record.mLightType != LIGHT_TYPE_DIRECTIONAL || record.mFaceCount == 0 ) {
            continue;
        }
        return camera.mShadowDebugView == kShadowDebugViewCascades ? CascadeTint( record, viewDepth )
                                                                   : ShadowPathTint( camera, record, viewDepth, screenPosition );
    }
    return kShadowDebugUnshadowed;
}

// Screen-space derivatives of the interpolated surface attributes. The fragment
// entry takes them from the hardware; the visibility-buffer compute entry
// reconstructs them analytically from the triangle (there are no helper lanes).
struct PbrSurfaceDerivatives {
    float2 mUv0Dx;
    float2 mUv0Dy;
    float2 mUv1Dx;
    float2 mUv1Dy;
    float3 mWorldDx;
    float3 mWorldDy;
    float3 mNormalDx;
    float3 mNormalDy;
};

// Samples a material map with the footprint of its own UV set and transform.
float4 SamplePbrMaterialMap( Texture2D map, SamplerState mapSampler, MaterialParameters material, uint mapKind, uint uvSet,
    float2 uv0, float2 uv1, PbrSurfaceDerivatives derivatives ) {
    float2 uv = GetMaterialTextureUV( material, mapKind, uvSet == 0 ? uv0 : uv1 );
    float2 uvDx = GetMaterialTextureGradient( material, mapKind, uvSet == 0 ? derivatives.mUv0Dx : derivatives.mUv1Dx );
    float2 uvDy = GetMaterialTextureGradient( material, mapKind, uvSet == 0 ? derivatives.mUv0Dy : derivatives.mUv1Dy );
    return map.SampleGrad( mapSampler, uv, uvDx, uvDy );
}

// Whole forward surface shading, shared by the raster pass and the visibility-buffer
// compute pass. Derivatives are explicit (SampleGrad throughout). Returns false where
// the fragment shader discards: coverage, sidedness and the water clip plane.
bool ShadePbrSurface( FSInput input, PbrSurfaceDerivatives derivatives, out FSOutput output ) {
    output = ( FSOutput )0;

    // The hot block only; the sections below are loaded where their features shade.
    MaterialParameters material = LoadMaterial( parameters.mMaterialsPtr, input.mMaterialIndex );
    input.mTexCoord0 = input.mTexCoord0 * material.mUvTransform.xy + material.mUvTransform.zw;
    input.mTexCoord1 = input.mTexCoord1 * material.mUvTransform.xy + material.mUvTransform.zw;

    // ddx measures how UVs change horizontally across screen pixels; ddy measures
    // the vertical change. These gradients guide mip selection and texture filtering.
    // Sample normally computes them implicitly. Save them before discard and branches,
    // then pass them to SampleGrad later so those samples do not need to calculate
    // derivatives inside control flow where neighboring pixels may take different paths.
    // This lets metallic/roughness and AO reads happen after alpha rejection, skipping
    // those texture reads for discarded fragments.
    // Capture texture derivatives before material-dependent branches and alpha rejection.
    // Explicit gradients preserve mip selection when neighboring fragments take different
    // control-flow paths.
    // The UV transform is affine, so it scales the raw interpolant derivatives.
    float2 uv0Dx = derivatives.mUv0Dx * material.mUvTransform.xy;
    float2 uv0Dy = derivatives.mUv0Dy * material.mUvTransform.xy;
    float2 uv1Dx = derivatives.mUv1Dx * material.mUvTransform.xy;
    float2 uv1Dy = derivatives.mUv1Dy * material.mUvTransform.xy;
    derivatives.mUv0Dx = uv0Dx;
    derivatives.mUv0Dy = uv0Dy;
    derivatives.mUv1Dx = uv1Dx;
    derivatives.mUv1Dy = uv1Dy;

    // Evaluate derivatives before discard and divergent light loops. Normal
    // maps and interpolated vertex normals do not describe the rasterized plane.
    float3 receiverNormal = cross( derivatives.mWorldDx, derivatives.mWorldDy );
    float receiverNormalLength = length( receiverNormal );
    receiverNormal = receiverNormalLength > 1e-12 ? receiverNormal / receiverNormalLength : normalize( input.mNormal );

    float3 flatNormal = SurfaceFaceNormal( derivatives.mWorldDx, derivatives.mWorldDy, input.mNormal );
    bool waterRefraction = ( parameters.mPrefilterMipLevelsAndSkybox & kPbrWaterRefractionPass ) != 0;
    if ( waterRefraction ) {
        float4 plane = buffers[parameters.mRayIndirect].LoadByteOffset<float4>( 0 );
        // ClipWaterRefraction: keep geometry below the mean water plane.
        if ( dot( float4( input.mFragmentWorldPos, 1 ), plane ) > 0 ) {
            return false;
        }
    }
    if ( MaterialBackfaceDiscard( input.mFaceFlags, input.mIsFrontFace ) ) {
        return false;
    }

    uint shadingModel = uint( material.mSubsurface.z );
    // Ray lighting currently evaluates only the base PBR BRDF. These models
    // retain raster lights/shadows and IBL instead of silently losing their lobes.
    bool useRayLighting = !waterRefraction && !SurfaceRasterModel( shadingModel ) && shadingModel != 5;
    CameraInfo camera = ( ( BufferReference<CameraInfo> )parameters.mCameraPtr )[0];

    // Fetch textures and samplers as needed, based on the material properties
    SamplerState samplerCube = samplers[parameters.mSamplerCubeID];// Linear, clamped environment/LUT sampling.
    TextureCube prefilteredMap = texturesCube[parameters.mPrefilterCubeRtID];
    TextureCube irradianceMap = texturesCube[parameters.mIrradianceCubeRtID];

    Texture2D brdfLUT = textures2D[parameters.mBrdfColorTargetID];

    SamplerState samplerBasic = samplers[parameters.mSamplerBasicID];// Normal 2D samplers

    MaterialGraphInputs graphInput = GetSurfaceGraphInputsGrad( input.mTexCoord0, input.mFragmentWorldPos,
        normalize( input.mNormal ), float4( input.mVertexColor ), uv0Dx, uv0Dy,
        derivatives.mWorldDx, derivatives.mWorldDy, derivatives.mNormalDx, derivatives.mNormalDy );
    MaterialGraphBinding graphBinding = LoadMaterialGraph( material );
    if ( input.mDrawIdentity != 0 ) {
        SetSurfaceGraphPlacement( graphInput, graphBinding, parameters.mScene, input.mDrawIdentity - 1 );
    }
    MaterialGraphResult graphResult = EvaluateMaterialGraph( graphBinding, graphInput, samplerBasic );
    ApplySurfaceGraphFactors( material, graphResult );
    graphResult.mMask &= material.mGraphOutputs;

    // Scale, midlevel, mode, maximum POM steps; read by parallax here and bump mapping below.
    float4 heightMapping = material.mHeightIndex >= 0 ? LoadMaterialSurfaceDetail( material ).mHeightMapping : float4( 0.0 );
    float3 heightDu = 0;
    float3 heightDv = 0;
    float2 heightUV = material.mHeightUVSet == 0 ? input.mTexCoord0 : input.mTexCoord1;
    bool heightFrame = HeightTangents( derivatives.mWorldDx, derivatives.mWorldDy,
        material.mHeightUVSet == 0 ? uv0Dx : uv1Dx, material.mHeightUVSet == 0 ? uv0Dy : uv1Dy, heightDu, heightDv );
    if ( material.mHeightIndex >= 0 && uint( heightMapping.z ) == 2 && heightFrame ) {
        heightUV = HeightParallax( textures2D[NonUniformResourceIndex( material.mHeightIndex )], samplerBasic, heightUV,
            normalize( camera.mViewPosition.xyz - input.mFragmentWorldPos ), normalize( input.mNormal ), heightDu, heightDv,
            heightMapping.x, heightMapping.y, uint( heightMapping.w ) );
        if ( material.mHeightUVSet == 0 ) {
            input.mTexCoord0 = heightUV;
        }
        else {
            input.mTexCoord1 = heightUV;
        }
    }

    // Resolve the selected material workflow into base color, metalness and perceptual
    // roughness. Texture factors, procedural checker coverage and vertex tint are applied
    // before coverage rejection.
    float4 baseColor = float4( 0.0, 0.0, 0.0, 0.0 );

    float metallic = 0.0f;
    float perceptualRoughness = 0.0;

    if ( material.mWorkflow == PBR_WORKFLOW_METALLIC_ROUGHNESS ) {
        // Metallic and Roughness material properties are packed together
        // In glTF, these factors can be specified by fixed scalar values
        // or from a metallic-roughness map
        perceptualRoughness = material.mRoughnessFactor;
        metallic = material.mMetallicFactor;

        // The albedo may be defined from a base texture or a flat color
        if ( material.mAlbedoIndex != INVALID_TEXTURE_INDEX ) {
            Texture2D colorMap = textures2D[NonUniformResourceIndex( material.mAlbedoIndex )];
            baseColor = SRGBtoLINEAR( SamplePbrMaterialMap( colorMap, samplerBasic, material, GetMaterialBaseMap( material ),
                material.mBaseColorTextureSet, input.mTexCoord0, input.mTexCoord1, derivatives ) ) * material.mBaseColorFactor;
        }
        else {
            baseColor = material.mBaseColorFactor;
        }
    }

    if ( material.mWorkflow == PBR_WORKFLOW_SPECULAR_GLOSSINESS ) {
        // RGB and alpha belong to one texel; retain the raw alpha while
        // decoding only colour channels for the specular/glossiness workflow.
        float4 specGloss = float4( 1.0 );
        if ( material.mSpecularGlossinessIndex != INVALID_TEXTURE_INDEX ) {
            specGloss = SamplePbrMaterialMap( textures2D[NonUniformResourceIndex( material.mSpecularGlossinessIndex )], samplerBasic,
                material, MaterialMapSpecularGlossiness, material.mSpecularGlossinessSet, input.mTexCoord0, input.mTexCoord1, derivatives );
        }
        // Factors multiply linear texture values before the metallic/roughness
        // conversion. Glossiness uses raw alpha, including the no-texture value 1.
        // https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Archived/KHR_materials_pbrSpecularGlossiness
        perceptualRoughness = 1.0 - specGloss.a * material.mSpecularFactor.w;
        const float epsilon = 1e-6;
        float4 diffuse = material.mDiffuseIndex != INVALID_TEXTURE_INDEX
                             ? SRGBtoLINEAR( SamplePbrMaterialMap( textures2D[NonUniformResourceIndex( material.mDiffuseIndex )], samplerBasic,
                                   material, GetMaterialBaseMap( material ), material.mBaseColorTextureSet, input.mTexCoord0, input.mTexCoord1, derivatives ) )
                             : float4( 1.0 );
        diffuse *= material.mDiffuseFactor;
        float3 specular = SRGBtoLINEAR( specGloss ).rgb * material.mSpecularFactor.rgb;

        float maxSpecular = max( max( specular.r, specular.g ), specular.b );

        // Convert metallic value from specular glossiness inputs
        metallic = ConvertMetallic( diffuse.rgb, specular, maxSpecular );

        float3 baseColorDiffusePart = diffuse.rgb *
                                      ( ( 1.0 - maxSpecular ) / ( 1 - MIN_ROUGHNESS ) / max( 1 - metallic, epsilon ) );
        float3 baseColorSpecularPart =
            ( specular - float3( MIN_ROUGHNESS ) * ( 1 - metallic ) ) / max( metallic, epsilon );
        baseColor = float4( lerp( baseColorDiffusePart, baseColorSpecularPart, metallic * metallic ), diffuse.a );
    }

    if ( HasMaterialFeature( material, MaterialFeatureCheckerboard ) ) {
        MaterialSurfaceDetail detail = LoadMaterialSurfaceDetail( material );
        baseColor.rgb *= CheckerboardColor( input.mFragmentWorldPos, ( abs( derivatives.mWorldDx ) + abs( derivatives.mWorldDy ) ), flatNormal,
            detail.mCheckerboardColorA.rgb, detail.mCheckerboardColorB, detail.mCheckerboardOffset.xyz );
    }

    baseColor.rgb *= GetSurfaceGradientTint( material, input.mTexCoord0, input.mFragmentWorldPos );
    baseColor *= float4( input.mVertexColor );
    // Explicit graph outputs already include any requested vertex-color node.
    baseColor = ApplyMaterialGraphColor( baseColor, graphResult );
    if ( ( graphResult.mMask & GraphOpacity ) != 0 ) {
        baseColor.a = saturate( graphResult.mColorOpacity.a );
    }
    baseColor.a = saturate( baseColor.a );
    // Opaque BLEND pixels were depth-tested with the opaque scene. Shade them
    // there once; only fractional coverage belongs in the sorted blend pass.
    bool transparentPass = ( parameters.mPrefilterMipLevelsAndSkybox & PBR_TRANSPARENT_SURFACE_PASS ) != 0;
    if ( MaterialSurfaceDiscard( material, baseColor.a, transparentPass ) ) {
        return false;
    }
    // Rejected cutout/blend fragments never need roughness or metallic data.
    // Keep the full texel so a matching packed AO channel can reuse this read.
    float4 mrSample = float4( 1.0 );
    if ( material.mWorkflow == PBR_WORKFLOW_METALLIC_ROUGHNESS ) {
        if ( material.mMetallicRoughnessIndex != INVALID_TEXTURE_INDEX ) {
            // Roughness is stored in the 'g' channel, metallic is stored in the 'b' channel.
            // This layout intentionally reserves the 'r' channel for (optional) occlusion map data
            Texture2D metallicRoughnessMap = textures2D[NonUniformResourceIndex( material.mMetallicRoughnessIndex )];
            mrSample = metallicRoughnessMap.SampleGrad(
                samplerBasic, GetMaterialTextureUV( material, MaterialMapMetallicRoughness, ( material.mMetallicRoughnessTextureSet == 0 ? input.mTexCoord0 : input.mTexCoord1 ) ),
                GetMaterialTextureGradient( material, MaterialMapMetallicRoughness, ( material.mMetallicRoughnessTextureSet == 0 ? uv0Dx : uv1Dx ) ),
                GetMaterialTextureGradient( material, MaterialMapMetallicRoughness, ( material.mMetallicRoughnessTextureSet == 0 ? uv0Dy : uv1Dy ) ) );

            perceptualRoughness = mrSample.g * perceptualRoughness;
            metallic = mrSample.b * metallic;
        }
        else {
            perceptualRoughness = clamp( perceptualRoughness, MIN_ROUGHNESS, 1.0 );
            metallic = clamp( metallic, 0.0, 1.0 );
        }
    }
    if ( ( graphResult.mMask & GraphMetallic ) != 0 && ( material.mGraphOutputs & GraphMetallic ) != 0 ) {
        metallic = saturate( graphResult.mSurface.x );
    }
    if ( ( graphResult.mMask & GraphRoughness ) != 0 && ( material.mGraphOutputs & GraphRoughness ) != 0 ) {
        perceptualRoughness = clamp( graphResult.mSurface.y, MIN_ROUGHNESS, 1.0 );
    }
    // Opaque and surviving cutout fragments fully cover their pixel. Only BLEND
    // materials pass fractional opacity to the transparent pipeline.
    if ( material.mAlphaMask != PBR_ALPHA_BLEND ) {
        baseColor.a = 1.0f;
    }

    // Decals over the material, before lighting ( base/Decal_Helpers ): colour, roughness, metallic,
    // occlusion and emission here, their normals once the shading normal is known. A draw names its
    // instance's slot, whose flags carry the decal layers it receives; water refraction captures
    // have no clusters of their own and take none.
    uint64_t decalFrame = waterRefraction ? 0 : camera.mDecals;
    PbrDecalTextures decalTextures;
    DecalReceiver decalReceiver;
    decalReceiver.mPosition = input.mFragmentWorldPos;
    decalReceiver.mPositionDx = derivatives.mWorldDx;
    decalReceiver.mPositionDy = derivatives.mWorldDy;
    // The face normal from the position derivatives has the screen's winding, not the surface's: turn
    // it toward the viewer, the side a decal's angle fade is measured from ( as the ray hit's is ).
    decalReceiver.mGeometricNormal = dot( receiverNormal, camera.mViewPosition.xyz - input.mFragmentWorldPos ) < 0.0 ? -receiverNormal : receiverNormal;
    decalReceiver.mViewPosition = camera.mViewPosition.xyz;
    decalReceiver.mLayers = decalFrame != 0 && input.mDrawIdentity != 0
        ? GetGeometryDecalLayers( LoadGeometryInstanceRecord( LoadGeometryScene( parameters.mScene ), input.mDrawIdentity - 1 ).mFlags )
        : kGeometryDecalLayerMask;
    decalReceiver.mTransparent = material.mAlphaMask == PBR_ALPHA_BLEND;
    // The channels the material takes ( its Decal Response ).
    uint decalChannels = GetMaterialDecalChannels( material.mOpticalProperties.w );

    DecalSurface decals = MakeDecalSurface( baseColor.rgb, perceptualRoughness, metallic, normalize( input.mNormal ) );
    // Material decals from the DBuffer first ( opaque surfaces of the depth prepass only ), then the texture decals.
    uint dbufferChannels = decalReceiver.mTransparent ? 0u : decalChannels & ~kDecalChannelNormal;
    ApplyDecalBuffer( decalFrame, input.mScreenPos.xy, dbufferChannels, decals );
    ApplyClusteredDecals( decalTextures, decalFrame, input.mFragmentViewPos, input.mScreenPos, camera.mPlanes.xy,
        camera.mScreenDimensions.xy, decalReceiver, decalChannels & ~kDecalChannelNormal, decals );

    baseColor.rgb = decals.mBaseColor;
    perceptualRoughness = clamp( decals.mRoughness, MIN_ROUGHNESS, 1.0 );
    metallic = saturate( decals.mMetallic );

    uint cullingClass = ( input.mFaceFlags >> 2 ) & 3u;
    if ( cullingClass != 0 ) {
        float3 tint = cullingClass == 1   ? float3( 0.3, 0.9, 0.06 )
                      : cullingClass == 2 ? float3( 0.9, 0.04, 0.025 )
                                          : float3( 1.0, 0.55, 0.04 );
        // Preserve material cutouts, sidedness and transparent opacity in debug mode.
        output.mColor = float4( tint, baseColor.a );
        return true;
    }

    if ( shadingModel == SURFACE_UNLIT ) {
        float3 emission = material.mEmissiveFactor.rgb * material.mEmissiveStrength;
        if ( material.mEmissiveIndex != INVALID_TEXTURE_INDEX ) {
            emission *= SRGBtoLINEAR( SamplePbrMaterialMap( textures2D[NonUniformResourceIndex( material.mEmissiveIndex )], samplerBasic,
                material, MaterialMapEmissive, material.mEmissiveTextureSet, input.mTexCoord0, input.mTexCoord1, derivatives ) ).rgb;
        }
        output.mColor = float4( baseColor.rgb + emission, baseColor.a );
        return true;
    }

    // KHR_materials_iridescence is a Fresnel layer over metallic/roughness,
    // not a shading model. Unlit and legacy specular/glossiness are excluded.
    float3 iridescence = float3( 0.0 );
    if ( HasMaterialFeature( material, MaterialFeatureIridescence ) && material.mWorkflow == PBR_WORKFLOW_METALLIC_ROUGHNESS &&
         ( shadingModel == SURFACE_PBR || shadingModel == SURFACE_CLEAR_COAT || shadingModel == SURFACE_DIELECTRIC ) ) {
        MaterialIridescence film = LoadMaterialIridescence( material );
        ApplyIridescenceGraphWeight( film, graphResult );
        if ( film.mIridescence.x > 0.0 ) {
            int4 info = film.mIridescenceTextureInfo;
            float factorSample = 1.0;
            float thicknessSample = 1.0;
            if ( info.x >= 0 ) {
                factorSample = SamplePbrMaterialMap( textures2D[NonUniformResourceIndex( info.x )], samplerBasic,
                    material, MaterialMapIridescence, info.z, input.mTexCoord0, input.mTexCoord1, derivatives ).r;
            }
            if ( info.y >= 0 ) {
                thicknessSample = SamplePbrMaterialMap( textures2D[NonUniformResourceIndex( info.y )], samplerBasic,
                    material, MaterialMapIridescenceThickness, info.w, input.mTexCoord0, input.mTexCoord1, derivatives ).g;
            }
            iridescence = GetIridescenceParameters( film.mIridescence, factorSample, thicknessSample );
        }
    }

    // dielectrics default to 4%
    // Build the material BRDF inputs. Metallic color and dielectric interface reflectance
    // determine how much energy enters diffuse, specular and transmission lobes.
    float3 f0 = float3( 0.04 );
    float transmission = 0;
    if ( shadingModel == SURFACE_DIELECTRIC ) {
        float ior = max( material.mSurfaceShading.x, 1.0 );
        float ratio = ( ior - 1 ) / ( ior + 1 );
        f0 = float3( ratio * ratio );
        metallic = 0;
        transmission = saturate( material.mSurfaceShading.y );
    }

    // KHR_materials_specular is independent from the legacy specular/glossiness
    // workflow. The latter already supplies its own F0 and must not be weighted twice.
    bool customSpecular = HasMaterialFeature( material, MaterialFeatureSpecular ) && material.mWorkflow == PBR_WORKFLOW_METALLIC_ROUGHNESS &&
        ( shadingModel == SURFACE_PBR || shadingModel == SURFACE_CLEAR_COAT || shadingModel == SURFACE_DIELECTRIC );
    float specularStrength = 1.0;
    if ( customSpecular ) {
        MaterialSpecular layer = LoadMaterialSpecular( material );
        specularStrength = layer.mSpecularColorStrength.a;
        float3 specularColorFactor = layer.mSpecularColorStrength.rgb;
        if ( layer.mSpecularTextureInfo.x >= 0 ) {
            specularStrength *= SamplePbrMaterialMap( textures2D[NonUniformResourceIndex( layer.mSpecularTextureInfo.x )], samplerBasic,
                material, MaterialMapSpecularStrength, layer.mSpecularTextureInfo.z, input.mTexCoord0, input.mTexCoord1, derivatives ).a;
        }
        if ( layer.mSpecularTextureInfo.y >= 0 ) {
            specularColorFactor *= GetSpecularLinearColor( SamplePbrMaterialMap( textures2D[NonUniformResourceIndex( layer.mSpecularTextureInfo.y )], samplerBasic,
                material, MaterialMapSpecularColor, layer.mSpecularTextureInfo.w, input.mTexCoord0, input.mTexCoord1, derivatives ).rgb );
        }
        f0 = GetSpecularInterfaceF0( f0, specularColorFactor );
    }

    // diffuse should disappear as the material becomes metallic.
    float diffuseFactor = ( 1.0f - metallic ) * ( 1 - transmission );

    // The reference convolves colored diffuse radiance, preserving specular and
    // ambient in separate buffers. No division by albedo or HDR subtraction.
    float3 diffuseAlbedo = baseColor.rgb;
    float3 diffuseColor = diffuseAlbedo * ( float3( 1.0 ) - f0 ) * diffuseFactor;
    float3 specularColor = lerp( f0 * specularStrength, baseColor.rgb, metallic );
    if ( customSpecular ) {
        // Direct lighting applies the scalar dielectric Fresnel once per light.
        diffuseColor = diffuseAlbedo * diffuseFactor;
    }

    float alphaRoughness = perceptualRoughness * perceptualRoughness;
    float reflectance = max( max( specularColor.r, specularColor.g ), specularColor.b );

    // For typical incident reflectance range (between 4% to 100%) set the grazing reflectance to 100% for typical fresnel effect.
    // For very low reflectance range on highly diffuse objects (below 4%), incrementally reduce grazing reflecance to 0%.
    float reflectance90 = clamp( reflectance * 25.0, 0.0, 1.0 );
    if ( shadingModel == SURFACE_DIELECTRIC ) {
        reflectance90 = 1.0;
    }
    if ( customSpecular ) {
        reflectance90 = lerp( specularStrength, 1.0, metallic );
    }
    float3 specularEnvironmentR0 = specularColor.rgb;
    float3 specularEnvironmentR90 = float3( 1.0, 1.0, 1.0 ) * reflectance90;

    float2 normalUvSet = GetMaterialTextureUV( material, MaterialMapNormal, ( material.mNormalTextureSet == 0 ? input.mTexCoord0 : input.mTexCoord1 ) );
    float3 n = ( shadingModel != SURFACE_FLAT && material.mNormalIndex != INVALID_UV_SET )
                   ? GetNormalFromMapGrad( textures2D[NonUniformResourceIndex( material.mNormalIndex )], samplerBasic, normalUvSet,
                         GetMaterialTextureGradient( material, MaterialMapNormal, material.mNormalTextureSet == 0 ? uv0Dx : uv1Dx ),
                         GetMaterialTextureGradient( material, MaterialMapNormal, material.mNormalTextureSet == 0 ? uv0Dy : uv1Dy ),
                         input.mNormal, derivatives.mWorldDx, derivatives.mWorldDy, material.mNormalScale )
                   : normalize( input.mNormal );

    // EON roughness, anisotropy and the clear coat ( its tint, IOR and normal map ).
    MaterialLobes lobes = GetMaterialLobes( material, shadingModel == SURFACE_CLEAR_COAT );
    float3 coatNormal = normalize( input.mNormal );
    if ( shadingModel == SURFACE_CLEAR_COAT && lobes.mClearCoatNormalIndex >= 0 ) {
        float2 coatUv = GetMaterialTextureUV( material, MaterialMapClearCoatNormal, ( lobes.mClearCoatNormalTextureSet == 0 ? input.mTexCoord0 : input.mTexCoord1 ) );
        coatNormal = GetClearCoatNormalFromMapGrad( textures2D[NonUniformResourceIndex( lobes.mClearCoatNormalIndex )], samplerBasic, coatUv,
            GetMaterialTextureGradient( material, MaterialMapClearCoatNormal, lobes.mClearCoatNormalTextureSet == 0 ? uv0Dx : uv1Dx ),
            GetMaterialTextureGradient( material, MaterialMapClearCoatNormal, lobes.mClearCoatNormalTextureSet == 0 ? uv0Dy : uv1Dy ),
            input.mNormal, derivatives.mWorldDx, derivatives.mWorldDy, lobes.mClearCoatNormalScale );
    }
    if ( shadingModel == SURFACE_FLAT ) {
        n = flatNormal;
    }
    if ( !MaterialFrontFacing( input.mFaceFlags, input.mIsFrontFace ) ) {
        n = -n;
        coatNormal = -coatNormal;
    }

    if ( material.mHeightIndex >= 0 && heightMapping.z != 0 && heightFrame ) {
        n = HeightBumpNormal( textures2D[NonUniformResourceIndex( material.mHeightIndex )], samplerBasic, heightUV,
            n, heightDu, heightDv, heightMapping.x );
    }
    if ( ( graphResult.mMask & GraphNormal ) != 0 ) {
        n = normalize( graphResult.mNormal.xyz );
        if ( !MaterialFrontFacing( input.mFaceFlags, input.mIsFrontFace ) ) {
            n = -n;
        }
    }

    // The decals' normals, over the finished shading normal.
    decals.mNormal = n;
    ApplyDecalBuffer( decalFrame, input.mScreenPos.xy, decalReceiver.mTransparent ? 0u : decalChannels & kDecalChannelNormal, decals );
    ApplyClusteredDecals( decalTextures, decalFrame, input.mFragmentViewPos, input.mScreenPos, camera.mPlanes.xy,
        camera.mScreenDimensions.xy, decalReceiver, decalChannels & kDecalChannelNormal, decals );
    n = decals.mNormal;

    // Finish the world-space shading frame and derive the view/reflection directions. The
    // direct-light and environment terms consume this same normal/roughness convention.
    float3 v = normalize( camera.mViewPosition.xyz - input.mFragmentWorldPos );// Vector from surface point to camera
    float3 reflection = normalize( reflect( -v, n ) );

    // KHR_materials_sheen: multiply linear RGB and raw alpha before evaluating
    // the layer. Each map selects its own UV set and pixel footprint.
    float4 sheen = float4( 0.0 );
    bool useSimplerVisibilityTerm = false;
    float sheenAlbedo = 0.0;
    if ( HasMaterialFeature( material, MaterialFeatureSheen ) ) {
        MaterialSheen layer = LoadMaterialSheen( material );
        ApplySheenGraphWeight( layer, graphResult );
        sheen = layer.mSheenColorRoughness;
        useSimplerVisibilityTerm = layer.mSheenOptions.x != 0;
        if ( any( sheen.rgb > 0.0 ) ) {
            if ( layer.mSheenTextureInfo.x >= 0 ) {
                float3 sample = SamplePbrMaterialMap( textures2D[NonUniformResourceIndex( layer.mSheenTextureInfo.x )], samplerBasic,
                    material, MaterialMapSheenColor, layer.mSheenTextureInfo.z, input.mTexCoord0, input.mTexCoord1, derivatives ).rgb;
                sheen.rgb *= GetSheenLinearColor( sample );
            }
            if ( layer.mSheenTextureInfo.y >= 0 ) {
                sheen.a *= SamplePbrMaterialMap( textures2D[NonUniformResourceIndex( layer.mSheenTextureInfo.y )], samplerBasic,
                    material, MaterialMapSheenRoughness, layer.mSheenTextureInfo.w, input.mTexCoord0, input.mTexCoord1, derivatives ).a;
            }
            sheenAlbedo = GetSheenDirectionalAlbedo( textures2D[layer.mSheenOptions.w],
                saturate( dot( n, v ) ), sheen.a, useSimplerVisibilityTerm );
        }
    }

    BaseInputs inputs;
    inputs.mCustomSpecular = customSpecular;
    inputs.mDielectricF0 = f0;
    inputs.mSpecularStrength = specularStrength;
    inputs.mIridescence = iridescence;
    inputs.mBaseColor = baseColor.rgb;
    inputs.mBaseDiffuseColor = diffuseAlbedo * diffuseFactor;
    inputs.mSheen = sheen;
    inputs.mUseSimplerVisibilityTerm = useSimplerVisibilityTerm;
    inputs.mSheenAlbedo = sheenAlbedo;
    inputs.mCoatNormal = coatNormal;
    inputs.mModel = shadingModel;
    inputs.mSettings = material.mSurfaceShading;
    inputs.mBands = material.mSubsurface.w;
    inputs.mPerceptualRoughness = perceptualRoughness;
    inputs.mMetallic = metallic;
    inputs.mSpecularEnvironmentR0 = specularEnvironmentR0;
    inputs.mSpecularEnvironmentR90 = specularEnvironmentR90;
    inputs.mAlphaRoughness = alphaRoughness;
    inputs.mDiffuseColor = diffuseColor;
    inputs.mSpecularColor = specularColor;

    // OpenPBR lobes. EON roughens the opaque models' diffuse lobe.
    inputs.mDiffuseRoughness = shadingModel == SURFACE_PBR || shadingModel == SURFACE_CLEAR_COAT ? lobes.mLobeShading.x : 0.0;
    inputs.mAnisotropy = lobes.mLobeShading.y;
    inputs.mTangent = float3( 1.0, 0.0, 0.0 );
    inputs.mBitangent = float3( 0.0, 0.0, 1.0 );

    if ( inputs.mAnisotropy > 0.0 ) {
        GetAnisotropicFrame( n, derivatives.mWorldDx, derivatives.mWorldDy, uv0Dx, uv0Dy, lobes.mLobeShading.z, inputs.mTangent, inputs.mBitangent );

        // Image lighting has one prefiltered lobe: bend its normal across the stretch, as Filament does.
        // https://google.github.io/filament/Filament.html#lighting/imagebasedlights/anisotropy
        float3 across = cross( inputs.mBitangent, v );
        float3 anisotropicNormal = cross( across, inputs.mBitangent );
        float bend = inputs.mAnisotropy * saturate( 5.0 * perceptualRoughness );
        reflection = normalize( reflect( -v, normalize( lerp( n, anisotropicNormal, bend ) ) ) );
    }

    // The coat's own Fresnel, and its tint and darkening over the base ( Coat_Helpers.slang ). The
    // base albedo averages the base colour; a dielectric base counts as rough ( see there ).
    inputs.mCoatSubstrate = float3( 1.0 );
    inputs.mCoatF0 = kSurfaceCoatF0;

    if ( shadingModel == SURFACE_CLEAR_COAT ) {
        float coatWeight = saturate( material.mSurfaceShading.x );
        float baseAlbedo = dot( baseColor.rgb, float3( 1.0 / 3.0 ) );
        float baseRoughness = lerp( 1.0, perceptualRoughness, metallic );
        inputs.mCoatF0 = GetCoatF0( lobes.mCoatTint.w );
        inputs.mCoatSubstrate = lerp( float3( 1.0 ), lobes.mCoatTint.rgb, coatWeight ) *
            GetCoatDarkening( lobes.mCoatTint.w, lobes.mLobeShading.w, coatWeight, baseAlbedo, baseRoughness, saturate( dot( coatNormal, v ) ) );
    }

    // Accumulate direct illumination only from the pixel cluster light list. Each light
    // contribution is weighted by its geometry and participating-medium visibility.
    float3 lightContribution = float3( 0.0 );

    // Cluster resolve
    // TODO: Check first if there are active lights
    BufferReference<Cluster> clusterBuffer = ( BufferReference<Cluster> )parameters.mClusterPtr;
    BufferReference<LightInfo> lightCullingBuffer = ( BufferReference<LightInfo> )parameters.mLightsPtr;

    float3 gridSize = float3( parameters.mGridSize1.xy, parameters.mGridSizeZ );

    uint clusterIndex = ComputeTileIndex( input.mFragmentViewPos, gridSize, camera.mPlanes.xy, input.mScreenPos,
        camera.mScreenDimensions.xy );

    if ( waterRefraction || clusterIndex < parameters.mClusterBufferSize ) {
        ClusterLightIterator lights = ( ClusterLightIterator )0;
        if ( !waterRefraction ) {
            ClusterHeader cluster = LoadClusterHeader( clusterBuffer.address, clusterIndex );
            lights = GetClusterLightIterator( clusterBuffer.address, clusterIndex, cluster, parameters.mActiveLightCount );
        }
        // Main-view depth clusters cannot cover hidden geometry or the expanded
        // capture frustum. The optional refraction capture tests active lights
        // directly, retaining each light's existing influence/radius rejection.
        for ( uint step = 0; step < parameters.mActiveLightCount; ++step ) {
            uint lightIndex = step;
            if ( !waterRefraction && !GetNextClusterLight( lights, lightIndex ) ) {
                break;
            }
            if ( lightIndex >= parameters.mActiveLightCount ) {
                continue;
            }

            LightInfo light = lightCullingBuffer[lightIndex];
            if ( !IsPunctualLightContributing( light, input.mFragmentWorldPos ) ) {
                continue;
            }
            if ( light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL && light.mDirection.w > 0.5 && camera.mAtmosphere != 0 ) {
                AtmosphereData atmosphere = ( ( BufferReference<AtmosphereData> )camera.mAtmosphere )[0];
                // The atmosphere's sunlight reaching this point already holds the illuminance.
                light.mDiffuse.xyz = AtmosSurfaceSun( atmosphere, input.mFragmentWorldPos,
                    textures2D[camera.mAtmosphereTransmittance], samplers[camera.mAtmosphereSampler] );
                light.mIntensity = 1.0;
            }

            if ( light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ) {
                light.mDiffuse.rgb *= CloudSurfaceShadow( camera.mClouds, input.mFragmentWorldPos, normalize( -light.mDirection.xyz ) );
            }

            // Hybrid direct lighting replaces punctual lights only; analytic raster area lights remain additive.
            if ( useRayLighting && parameters.mRayDirect != 0xffffffffu && light.mActiveLightType != LIGHT_TYPE_AREA ) {
                continue;
            }

            float3 contribution = float3( 0 );

            bool stylized = SurfaceStylized( shadingModel );

            float visibility = stylized ? LightShadow( light, input.mFragmentWorldPos, receiverNormal, -input.mFragmentViewPos.z, input.mScreenPos.xyz ) : 1.0;
            if ( light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ) {
                contribution = ComputeDirectionalLightContribution( n, v, light, inputs, visibility );
            }
            else if ( light.mActiveLightType == LIGHT_TYPE_POINT ) {
                contribution = ComputePointlLightContribution( n, v, light, inputs, input.mFragmentWorldPos, visibility );
            }
            else if ( light.mActiveLightType == LIGHT_TYPE_SPOT ) {
                contribution = ComputeSpotLightContribution( n, v, light, inputs, input.mFragmentWorldPos, visibility );
            }

            if ( light.mActiveLightType == LIGHT_TYPE_AREA ) {
                AreaSurfaceLighting area = EvaluateAreaLight( light, input.mFragmentWorldPos, n, v,
                    inputs.mDiffuseColor, inputs.mSpecularEnvironmentR0, inputs.mSpecularEnvironmentR90, inputs.mPerceptualRoughness,
                    inputs.mCustomSpecular, inputs.mDielectricF0, inputs.mSpecularStrength,
                    inputs.mIridescence, inputs.mBaseColor, inputs.mMetallic, inputs.mBaseDiffuseColor );
                if ( light.mAreaEmission.x != 0xffffffffu ) {
                    Texture2D source = textures2D[NonUniformResourceIndex( light.mAreaEmission.x )];
                    SamplerState sourceSampler = samplers[NonUniformResourceIndex( light.mAreaEmission.y )];
                    area.mDiffuse *= AreaDiffuseTexture( light, input.mFragmentWorldPos, n, source, sourceSampler );
                    area.mSpecular *= AreaSpecularTexture( light, area, inputs.mPerceptualRoughness, source, sourceSampler );
                }
                float3 radiance = light.mDiffuse.xyz * light.mIntensity;
                contribution = radiance * SurfaceDirect(
                                              area.mDiffuse + area.mSpecular, inputs.mDiffuseColor, inputs.mSpecularColor, inputs.mPerceptualRoughness,
                                              n, v, area.mDirection, inputs.mModel, inputs.mSettings, inputs.mBands, visibility, inputs.mCoatNormal, area.mWeight, inputs.mSheen, inputs.mUseSimplerVisibilityTerm, inputs.mSheenAlbedo,
                                              inputs.mCoatSubstrate, inputs.mCoatF0 );
            }

            // Range, cone and surface-facing tests can eliminate the light.
            // Do not fetch its PCF taps when visibility cannot affect the result.
            if ( any( contribution != float3( 0.0 ) ) ) {
                float shadow = stylized ? 1.0 : LightShadow( light, input.mFragmentWorldPos, receiverNormal, -input.mFragmentViewPos.z, input.mScreenPos.xyz );
                float3 mediumTransmittance = 1.0;
                bool directional = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL;
                float3 delta = directional ? -light.mDirection.xyz : light.mPosition.xyz - input.mFragmentWorldPos;
                float reach = directional ? kHairUnbounded : length( delta );
                if ( VolumeCount( camera.mVolumes ) != 0 ) {
                    mediumTransmittance = VolumeTransmittance( camera.mVolumes, input.mFragmentWorldPos, normalize( delta ), reach );
                }
                // Hair over this surface ( a scalp, a furred body ) shadows it like a medium.
                if ( camera.mHairGroomCount != 0 ) {
                    mediumTransmittance *= HairSurfaceTransmittance( camera.mHairGrooms, camera.mHairDensity, camera.mHairGroomCount,
                        input.mFragmentWorldPos, normalize( delta ), reach );
                }
                lightContribution += contribution * shadow * mediumTransmittance;
            }
        }
    }

    if ( useRayLighting && parameters.mRayDirect != 0xffffffffu ) {
        lightContribution += textures2D[parameters.mRayDirect].Load( int3( int2( input.mScreenPos.xy ), 0 ) ).rgb;
    }

    // IBL Contribution
    float coatNdotV = clamp( dot( coatNormal, v ), 0.001, 1.0 );
    float NdotV = clamp( dot( n, v ), 0.001, 1.0 );
    // Add the environment contribution after direct lights. SSAO and material occlusion
    // modulate the indirect term rather than darkening direct illumination indiscriminately.
    float3 iblLighting = float3( 0.0 );
    float3 environmentSpecular = float3( 0.0 );

    // Screen-space occlusion and, with CORTAO, the bent normal: the mean unoccluded direction.
    // Diffuse environment light is gathered around the bent normal instead of the surface
    // normal, so light arrives from where the surroundings leave the sky open.
    float screenOcclusion = 1.0;
    float3 diffuseNormal = n;
    bool environmentLighting = ( parameters.mPrefilterMipLevelsAndSkybox & 0x80000000u ) != 0u;

    if ( environmentLighting && parameters.mSsaoTextureID != kInvalidAoTexture ) {
        uint aoTexture = parameters.mSsaoTextureID & ~kAoBentNormalBit;
        uint width;
        uint height;
        textures2D[aoTexture].GetDimensions( width, height );
        int2 pixel = clamp( int2( input.mScreenPos.xy ), int2( 0 ), int2( width, height ) - 1 );
        float4 ao = textures2D[aoTexture].Load( int3( pixel, 0 ) );
        screenOcclusion = pow( saturate( ao.r ), max( parameters.mSsaoIntensity, 0.0 ) );

        if ( ( parameters.mSsaoTextureID & kAoBentNormalBit ) != 0 && dot( ao.yzw, ao.yzw ) > 0.25 ) {
            diffuseNormal = normalize( ao.yzw );
        }
    }

    if ( environmentLighting ) {
        iblLighting = GetIBLContribution( NdotV, customSpecular ? diffuseColor * GetSpecularDiffuseScale( f0, specularStrength, NdotV ) : diffuseColor,
            specularColor, customSpecular ? reflectance90 : 1.0, perceptualRoughness, diffuseNormal, reflection,
            brdfLUT, irradianceMap, prefilteredMap, samplerCube, useRayLighting, environmentSpecular,
            iridescence, f0 * specularStrength, baseColor.rgb, metallic, diffuseAlbedo * diffuseFactor, input.mFragmentWorldPos, camera.mReflectionProbes );
        if ( any( sheen.rgb > 0.0 ) ) {
            float scale = GetSheenBaseScale( sheen.rgb, sheenAlbedo, useSimplerVisibilityTerm );
            iblLighting *= scale;
            environmentSpecular *= scale;
            bool tracedSpecular = useRayLighting && ( parameters.mPrefilterMipLevelsAndSkybox & 0x20000000u ) != 0;
            if ( !tracedSpecular ) {
                // Reuse the existing roughness-prefiltered environment as a
                // split-sum approximation. The directional-albedo weight is
                // integrated from the selected sheen BRDF, not the GGX BRDF.
                float lod = sheen.a * max( float( parameters.mPrefilterMipLevelsAndSkybox & 0x07ffffffu ) - 1, 0 );
                float3 environmentSheen = SampleSpecularEnvironment( prefilteredMap, samplerCube, camera.mReflectionProbes, input.mFragmentWorldPos, reflection, sheen.a, lod ) *
                    sheen.rgb * sheenAlbedo * GetSheenLobeScale( sheenAlbedo, useSimplerVisibilityTerm ) * parameters.mScaleIblAmbient;
                iblLighting += environmentSheen;
                environmentSpecular += environmentSheen;
            }
        }
        if ( SurfaceStylized( shadingModel ) ) {
            iblLighting = irradianceMap.SampleLevel( samplerCube, n, 0 ).rgb * diffuseColor * parameters.mScaleIblAmbient;
        }
        else if ( shadingModel == SURFACE_CLEAR_COAT && material.mSurfaceShading.x > 0 ) {
            float weight = material.mSurfaceShading.x;
            float f = SurfaceCoatFresnel( coatNdotV, inputs.mCoatF0 );
            float roughness = material.mSurfaceShading.y;
            float lod = roughness * max( float( parameters.mPrefilterMipLevelsAndSkybox & 0x07ffffffu ) - 1, 0 );
            float2 brdf = brdfLUT.SampleLevel( samplerCube, float2( coatNdotV, 1 - roughness ), 0 ).rg;
            float3 coat = SampleSpecularEnvironment( prefilteredMap, samplerCube, camera.mReflectionProbes, input.mFragmentWorldPos, reflect( -v, coatNormal ), roughness, lod ) *
                ( inputs.mCoatF0 * brdf.x + brdf.y );
            iblLighting = iblLighting * ( 1 - weight * f ) * inputs.mCoatSubstrate + weight * coat * parameters.mScaleIblAmbient;
        }
    }

    float ambientOcclusion = 1.0;

    // AO only modulates IBL here. Direct light and ray-traced indirect light
    // do not consume it, so disabled IBL needs neither AO texture read.
    if ( ( parameters.mPrefilterMipLevelsAndSkybox & 0x80000000u ) != 0u ) {
        // Screen-space and material occlusion affect ambient illumination only.
        // Multiplying by color a second time used to square and darken the result.
        ambientOcclusion = screenOcclusion;

        if ( material.mAoIndex != INVALID_TEXTURE_INDEX ) {
            float2 aoUV = GetMaterialTextureUV( material, MaterialMapOcclusion, ( material.mOcclusionTextureSet == 0 ? input.mTexCoord0 : input.mTexCoord1 ) );
            bool sharedOrm = material.mWorkflow == PBR_WORKFLOW_METALLIC_ROUGHNESS &&
                             material.mAoIndex == material.mMetallicRoughnessIndex &&
                             material.mOcclusionTextureSet == material.mMetallicRoughnessTextureSet &&
                             GetMaterialTextureTransformsEqual( material, MaterialMapOcclusion, MaterialMapMetallicRoughness );
            if ( sharedOrm ) {
                ambientOcclusion *= mrSample.r;
            }
            else {
                ambientOcclusion *= textures2D[NonUniformResourceIndex( material.mAoIndex )].SampleGrad(
                                                                                               samplerBasic, aoUV, GetMaterialTextureGradient( material, MaterialMapOcclusion, ( material.mOcclusionTextureSet == 0 ? uv0Dx : uv1Dx ) ),
                                                                                               GetMaterialTextureGradient( material, MaterialMapOcclusion, ( material.mOcclusionTextureSet == 0 ? uv0Dy : uv1Dy ) ) ).r;
            }
        }
    }

    ambientOcclusion *= decals.mOcclusion;

    // Hair over this surface hides most of the sky above it.
    float3 hairOcclusion = 1.0;
    if ( camera.mHairGroomCount != 0 && ( parameters.mPrefilterMipLevelsAndSkybox & 0x80000000u ) != 0u ) {
        hairOcclusion = HairSurfaceTransmittance( camera.mHairGrooms, camera.mHairDensity, camera.mHairGroomCount,
            input.mFragmentWorldPos, n, kHairUnbounded );
    }

    float3 color = lightContribution + iblLighting * ambientOcclusion * hairOcclusion;
    if ( shadingModel == SURFACE_DIELECTRIC && transmission > 0 ) {
        // Environment transmission is a thin-volume approximation for ordinary
        // glass meshes. Water's separate shader additionally samples scene color.
        float ior = max( material.mSurfaceShading.x, 1.0 );
        bool entering = MaterialFrontFacing( input.mFaceFlags, input.mIsFrontFace );
        float3 ray = refract( -v, n, entering ? 1 / ior : ior );
        if ( dot( ray, ray ) > 1e-8 ) {
            float distance = material.mSurfaceShading.z / max( abs( dot( ray, n ) ), 0.1 );
            float3 absorption = pow( max( LoadMaterialVolume( material ).mSubsurfaceColorOpacity.rgb, 0.0001 ),
                distance / max( material.mSurfaceShading.w, 0.001 ) );
            float fresnel = customSpecular ? 1.0 - GetSpecularDiffuseScale( f0, specularStrength, dot( n, v ) ) :
                f0.x + ( 1 - f0.x ) * pow( 1 - saturate( dot( n, v ) ), 5.0 );
            if ( iridescence.x > 0.0 ) {
                // The same film that reflects light reduces the energy entering
                // the transmitted lobe; Snell's direction remains unchanged.
                fresnel = lerp( fresnel, 1.0 - GetIridescenceDiffuseTransmission(
                    f0 * specularStrength, saturate( dot( n, v ) ), iridescence ), iridescence.x );
            }
            if ( ( parameters.mPrefilterMipLevelsAndSkybox & 0x80000000u ) != 0 ) {
                float maxLod = max( float( parameters.mPrefilterMipLevelsAndSkybox & 0x07ffffffu ) - 1, 0 );
                color += prefilteredMap.SampleLevel( samplerCube, ray, perceptualRoughness * maxLod ).rgb *
                         absorption * baseColor.rgb * transmission * ( 1 - fresnel ) * parameters.mScaleIblAmbient;
            }
        }
    }
    if ( useRayLighting && parameters.mRayIndirect != 0xffffffffu ) {
        color += textures2D[parameters.mRayIndirect].Load( int3( int2( input.mScreenPos.xy ), 0 ) ).rgb;
    }

    // Emission
    // Emission adds radiance independently of incoming lights. Material emission maps and
    // strength remain in scene-linear HDR until later tone mapping.
    float3 emissiveContrib = material.mEmissiveFactor.xyz * material.mEmissiveStrength;
    if ( material.mEmissiveIndex != INVALID_TEXTURE_INDEX ) {
        Texture2D emissiveMap = textures2D[NonUniformResourceIndex( material.mEmissiveIndex )];
        // Emissive textures are sRGB, just as in the bloom/G-buffer pass.
        float3 emissive = SRGBtoLINEAR( SamplePbrMaterialMap( emissiveMap, samplerBasic, material, MaterialMapEmissive,
            material.mEmissiveTextureSet, input.mTexCoord0, input.mTexCoord1, derivatives ) ).rgb;

        emissiveContrib *= emissive;
    }

    // A video screen's pixel grid and viewing angle ( Video_Helpers ).
    const bool emissiveUv0 = material.mEmissiveTextureSet == 0;
    emissiveContrib = ApplyVideoDisplay( material, emissiveUv0 ? input.mTexCoord0 : input.mTexCoord1,
        emissiveUv0 ? derivatives.mUv0Dx : derivatives.mUv1Dx, emissiveUv0 ? derivatives.mUv0Dy : derivatives.mUv1Dy, NdotV, emissiveContrib );

    if ( shadingModel == SURFACE_CLEAR_COAT ) {
        emissiveContrib *= 1 - material.mSurfaceShading.x * SurfaceCoatFresnel( coatNdotV );
    }

    color += emissiveContrib + decals.mEmission;
    if ( camera.mShadowDebugView != kShadowDebugViewOff ) {
        // Tint the fully shaded scene so textures and shadows remain visible.
        // Multiplication preserves dark shadows without adding debug emission.
        float3 tint = ShadowDebugTint( camera, -input.mFragmentViewPos.z, input.mScreenPos.xyz );
        color *= lerp( float3( 1.0 ), tint, kShadowDebugTintWeight );
    }

    // Alpha-one pixels of BLEND materials use the opaque pass and FogComposite.
    // Only translucent fragments apply fog here, so each surface receives it once.
    // Transparent surfaces need fog evaluated at their own distance because their depth may
    // differ from the opaque prepass receiver used by the fullscreen fog pass.
    if ( transparentPass && camera.mFogFrame != 0 ) {
        FogFrameData fog = LoadBufferValue<FogFrameData>( camera.mFogFrame, 0 );
        if ( fog.mTextures.w != 0 ) {
            float4 clip = CameraClipPosition( float4( input.mFragmentWorldPos, 1.0 ), camera );
            float2 uv = float2( clip.x / clip.w * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5 );
            float3 origin;
            float3 direction;
            FogCameraRay( camera.mInverseViewProjection, camera.mViewPosition.xyz, camera.mProjection[3][3] != 0.0,
                uv, origin, direction );
            float3 radiance;
            float3 transmittance;
            ReadIntegratedFog( textures2D[fog.mTextures.x], textures2D[fog.mTextures.y], samplers[fog.mTextures.z],
                uv, length( input.mFragmentWorldPos - origin ), fog, radiance, transmittance );
            color = color * transmittance + radiance;
        }
    }
#if defined( MKT_SSR_CAPTURE )
    // Reuse the material's actual split-sum response. Keep multi-lobe clear coat
    // and stylized shading on their existing environment path until traced per lobe.
    if ( !SurfaceStylized( shadingModel ) && shadingModel != SURFACE_CLEAR_COAT ) {
        float2 integratedBrdf = brdfLUT.SampleLevel( samplerCube, float2( NdotV, 1 - perceptualRoughness ), 0 ).rg;
        output.mSurfaceResponse = float4( specularColor * integratedBrdf.x + ( customSpecular ? reflectance90 : 1.0 ) * integratedBrdf.y, perceptualRoughness );
        output.mEnvironmentSpecular = float4( environmentSpecular * ambientOcclusion, 1 );
    }
#endif
    output.mColor = float4( color, baseColor.a );

    return true;
}

// The visibility-buffer compute pass and the order-independent transparent pass bring their own
// entry points around ShadePbrSurface.
#if !defined( MKT_PBR_VISIBILITY ) && !defined( MKT_PBR_ORDER_INDEPENDENT )
[shader( "fragment" )]
FSOutput main( FSInput input ) {
    // Hardware derivatives of the raw interpolants, taken before any branch.
    // ShadePbrSurface applies the material UV transform to them.
    PbrSurfaceDerivatives derivatives;
    derivatives.mUv0Dx = ddx( input.mTexCoord0 );
    derivatives.mUv0Dy = ddy( input.mTexCoord0 );
    derivatives.mUv1Dx = ddx( input.mTexCoord1 );
    derivatives.mUv1Dy = ddy( input.mTexCoord1 );
    derivatives.mWorldDx = ddx( input.mFragmentWorldPos );
    derivatives.mWorldDy = ddy( input.mFragmentWorldPos );
    derivatives.mNormalDx = ddx( normalize( input.mNormal ) );
    derivatives.mNormalDy = ddy( normalize( input.mNormal ) );

    FSOutput output;

    if ( !ShadePbrSurface( input, derivatives, output ) ) {
        discard;
    }

    return output;
}
#endif
