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

// A mesh's surface and its light, for every raster path. EvaluatePbrSurface turns an interpolated
// point into what lighting needs to know ( PbrSurfacePoint ): maps, graph, decals, normals, emission.
// LightPbrSurface lights such a point: direct lights with shadows and media, image lighting,
// occlusion and ray-traced light. The forward passes run one after the other ( ShadePbrSurface );
// the deferred path stores the point in between ( base/DeferredSurface.slang ).
//
// Layout: includes, constants, structs, resource bindings, then functions.

#pragma once

#include "AmbientLight.slang"
#include "PunctualLighting_Helpers.slang"
#include "AreaLighting_Helpers.slang"
#include "Atmosphere_Helpers.slang"
#include "Base.slang"
#include "Camera_Helpers.slang"
#include "Weather.slang"
#include "WaterRefractionFrame_Helpers.slang"
#include "Clouds_Shadow.slang"
#include "SceneLights.slang"
#include "Decal_Helpers.slang"
#include "DecalBuffer_Helpers.slang"
#include "AirLight.slang"
#include "HeightMapping_Helpers.slang"
#include "Hair_Types.slang"
#include "Lighting_Helpers.slang"
#include "Material_Helpers.slang"
#include "Math_Helpers.slang"
#include "PbrSurfacePoint.slang"
#include "Memory_Helpers.slang"
#include "ReflectionProbe_Helpers.slang"
#include "HairOpacityShadow_Helpers.slang"
#include "ShadowLookup.slang"
#include "Video_Helpers.slang"
#include "SurfaceShading_Helpers.slang"
#include "Tonemap_Helpers.slang"
#include "FogShadow.slang"
#include "../openpbr/OpenPbr_Raster.slang"
#include "SpecularAntiAliasing.slang"
#include "SpecularOcclusion.slang"

// ---------------------------------------------------------------------------------------------
// Constants
// ---------------------------------------------------------------------------------------------

// A bindless index that names no texture: ray-traced inputs, area-light emission and the AO image.
static const uint kInvalidTextureIndex = 0xFFFFFFFFu;

// Bit on mSsaoTextureID: the AO texture also holds a world-space bent normal in yzw
// ( CORTAO ). Matches kAoBentNormalBit in PostProcessModule.hh.
static const uint kAoBentNormalBit = 1u << 30;
// In the index of ray-traced direct light: it holds the lamps alone, and the suns take their shadows from their layers.
static const uint kRayDirectWithoutSunsBit = 1u << 30;

// The bent normal is used only where it is long enough to be trusted ( squared length ).
static const float kMinBentNormalLengthSquared = 0.25;

// DrawParams::mPrefilterMipLevelsAndSkybox ( GeometryShadingModule ): the prefiltered sky's mip
// count in the low bits, then the pass flags. Bit 24 is kPbrSoftGlintsBit, bit 25 kPbrAlphaToCoverageBit,
// bit 26 PBR_AFTER_DEPTH_OF_FIELD_PASS, bit 27
// kPbrWaterRefractionPass and bit 28 PBR_TRANSPARENT_SURFACE_PASS ( their own headers ).
static const uint kPbrPrefilterMipMask = 0x00FFFFFFu;
static const uint kPbrSoftGlintsBit = 1u << 24;         // bumps smaller than a pixel count as roughness
static const uint kPbrAlphaToCoverageBit = 1u << 25;    // multisampled: a cut-out edge covers part of the samples
static const uint kPbrRaySpecularBit = 1u << 29;        // ray-traced reflections replace the environment's specular
static const uint kPbrRayDiffuseBit = 1u << 30;         // ray-traced GI replaces the environment's diffuse
static const uint kPbrEnvironmentLightingBit = 1u << 31;// the sky or atmosphere lights the surface

// Image lighting bends the anisotropic lobe's normal by anisotropy times this much roughness, up to one.
static const float kAnisotropicBendRoughnessScale = 5.0;

// Below this length the position derivatives describe no plane; the vertex normal stands in.
static const float kReceiverNormalEpsilon = 1e-12;

// N·V is kept off zero so grazing views still look up the split-sum table and the emission cover.
static const float kMinNdotV = 0.001;

// Culling-camera diagnostics ( kGeometryDebugMask on the face flags ) tint the whole surface.
static const float3 kCullingDebugTintClass1 = float3( 0.3, 0.9, 0.06 );  // green
static const float3 kCullingDebugTintClass2 = float3( 0.9, 0.04, 0.025 );// red
static const float3 kCullingDebugTintClass3 = float3( 1.0, 0.55, 0.04 ); // orange

// Shadow debug views tint the first shadowed directional light's diagnosis over the shaded
// image; pixels without one stay dark grey.
static const float kShadowDebugTintWeight = 0.75;
static const float3 kShadowDebugUnshadowed = float3( 0.15 );
static const float3 kCascadePalette[4] = { float3( 0.9, 0.15, 0.12 ), float3( 0.15, 0.8, 0.25 ), float3( 0.15, 0.35, 1.0 ),
    float3( 0.9, 0.7, 0.15 ) };

// ---------------------------------------------------------------------------------------------
// Structs
// ---------------------------------------------------------------------------------------------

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
    uint mDrawSlot;// the instance of a draw of its own ( AnimeBehindHair_Vert )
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

struct FSOutput {
    float4 mColor : SV_Target0;
// Export the surface response and existing environment-specular fallback for SSR. The
// reflection compositor can then replace the matching lobe without duplicating its energy.
#if defined( MKT_SSR_CAPTURE )
    float4 mSurfaceResponse : SV_Target1;
    float4 mEnvironmentSpecular : SV_Target2;
#endif
};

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

// Reflection probe cubes come from the same bindless cube array as the sky's.
struct PbrProbeCubes : IReflectionProbeCubes {
    SamplerState mSampler;

    float3 SampleCube( uint cube, float3 direction, float lod ) {
        return texturesCube[NonUniformResourceIndex( cube )].SampleLevel( mSampler, direction, lod ).rgb;
    }
};

// Decal textures come from the same bindless arrays as the material's.
struct PbrDecalTextures : IDecalTextures {
    float4 SampleGrad( uint texture, uint sampler, float2 uv, float2 dx, float2 dy ) {
        return textures2D[NonUniformResourceIndex( texture )].SampleGrad( samplers[NonUniformResourceIndex( sampler )], uv, dx, dy );
    }
};

// The height role: parallax shifts the UVs used for shading through the role's own set; the
// geometric intersection stays fixed. Bump mapping reads the same frame after the normal map.
struct PbrHeightMapping {
    int mTexture;
    float4 mMapping;// scale, midlevel, mode, maximum steps
    float3 mDu;     // the surface tangents along the role's UVs
    float3 mDv;
    float2 mUv;     // the role's UVs, after parallax
    bool mHasFrame; // the tangents exist: the role is bound and its UVs are not degenerate
};

// The decals a surface receives and what they have written so far ( base/Decal_Helpers ).
struct PbrDecals {
    uint64_t mFrame;// zero where the pass takes no decals
    DecalReceiver mReceiver;
    uint mChannels; // the material's Decal Response
    DecalSurface mSurface;
};

// Where a shaded point lies.
struct PbrPixel {
    float3 mWorldPosition;
    float3 mViewPosition;
    float4 mScreenPosition;// pixel centre and depth
};

// The view and its reflection.
struct PbrViewFrame {
    float3 mView;
    float3 mReflection;
};

// The colours the raster looks and the area lights shade with: the body's diffuse, and the
// interface's or the metal's F0.
struct PbrLobeColors {
    float3 mDiffuse;
    float3 mF0;
};

// Screen-space occlusion and, with CORTAO, the bent normal the diffuse environment is gathered around.
struct PbrScreenOcclusion {
    float mOcclusion;
    float3 mDiffuseNormal;
    bool mHasBentNormal;
};

// The environment's light on the surface, and its specular part on its own for SSR.
struct PbrImageLighting {
    float3 mLighting;
    float3 mEnvironmentSpecular;
};

// ---------------------------------------------------------------------------------------------
// Resource bindings
// ---------------------------------------------------------------------------------------------

MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_STRUCTURED_SRV buffers;
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures2D;
MKT_DECLARE_TEXTURE_SRV( Texture3D<float4> ) fogVolumes;
MKT_DECLARE_TEXTURE_SRV( TextureCube ) texturesCube;

#if defined( MKT_PBR_COMPUTE )
// The deferred passes fill in what they use, from push constants of their own.
static DrawParams parameters;
#else
MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );
#endif

// ---------------------------------------------------------------------------------------------
// Environment and material sampling
// ---------------------------------------------------------------------------------------------

// The specular environment along @p ray at @p position: the reflection probes' share, the sky the rest
// ( @p skyScale: GetAmbientReflectionScale ).
float3 SampleSpecularEnvironment( TextureCube sky, SamplerState sampler, ReflectionProbeSet probes, float3 position, float3 ray, float roughness, float skyLod, float skyScale ) {
    PbrProbeCubes cubes = { sampler };
    float remaining;
    float3 local = EvaluateReflectionProbes( cubes, probes, position, ray, roughness, remaining );

    return remaining > kReflectionProbeMinWeight ? local + remaining * skyScale * sky.SampleLevel( sampler, ray, skyLod ).rgb : local;
}

// Samples a material map with the footprint of its own UV set and transform.
float4 SamplePbrMaterialMap( Texture2D map, SamplerState mapSampler, MaterialParameters material, uint mapKind, uint uvSet,
    float2 uv0, float2 uv1, PbrSurfaceDerivatives derivatives ) {
    float2 uv = GetMaterialTextureUV( material, mapKind, uvSet == 0 ? uv0 : uv1 );
    float2 uvDx = GetMaterialTextureGradient( material, mapKind, uvSet == 0 ? derivatives.mUv0Dx : derivatives.mUv1Dx );
    float2 uvDy = GetMaterialTextureGradient( material, mapKind, uvSet == 0 ? derivatives.mUv0Dy : derivatives.mUv1Dy );
    return map.SampleGrad( mapSampler, uv, uvDx, uvDy );
}

// ---------------------------------------------------------------------------------------------
// Shadow maps
// ---------------------------------------------------------------------------------------------

struct PbrShadowMaps : IShadowMaps {
    // Reads the small record tail before a face's matrix. Keeping the six matrices out of the
    // temporary avoids expensive dynamically indexed local arrays.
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
    PbrShadowMaps maps;
    ShadowMetadata record;
    if ( !FindShadowRecord( maps, light, parameters.mShadowRecordCount, record ) ) {
        return 1.0;
    }

    // Only the camera's own passes have the layer and hair's shadow.
    if ( light.mActiveLightType != LIGHT_TYPE_DIRECTIONAL || ( parameters.mPrefilterMipLevelsAndSkybox & kPbrWaterRefractionPass ) != 0 ) {
        return SampleShadow( maps, light, record, world, normal, viewDepth );
    }

    float visibility;
    uint layer = record.TextureID( kSunLayerSlot );
    if ( layer == kMissingShadowTexture || !LoadSunLayer( maps.GetMap( layer ), screenPosition, visibility ) ) {
        visibility = SampleShadow( maps, light, record, world, normal, viewDepth );
    }

    return visibility * SampleHairShadow( maps, hairShadow, light, world, viewDepth );
}

// ---------------------------------------------------------------------------------------------
// Shadow debug views
// ---------------------------------------------------------------------------------------------

// The cascade that shades viewDepth, blended over the same interval as LightShadow.
float3 CascadeTint( ShadowMetadata record, float viewDepth ) {
    if ( viewDepth <= 0.0 || viewDepth > record.mCascadeSplits.w ) {
        return kShadowDebugUnshadowed;
    }
    float blend;
    uint cascade = SelectShadowCascade( record, viewDepth, blend );
    float3 next = cascade + 1 < record.mFaceCount ? kCascadePalette[min( cascade + 1, 3u )] : kShadowDebugUnshadowed;
    return lerp( kCascadePalette[min( cascade, 3u )], next, blend );
}

// Debug tint for the first shadowed directional light, the one the views describe.
float3 ShadowDebugTint( float viewDepth ) {
    PbrShadowMaps maps;

    for ( uint index = 0; index < parameters.mShadowRecordCount; ++index ) {
        ShadowMetadata record = maps.LoadRecord( index );
        if ( record.mLightType != LIGHT_TYPE_DIRECTIONAL || record.mFaceCount == 0 ) {
            continue;
        }

        return CascadeTint( record, viewDepth );
    }

    return kShadowDebugUnshadowed;
}

// The culling camera's diagnostic tint for @p debugClass ( 1 to 3 ).
float3 CullingDebugTint( uint debugClass ) {
    return debugClass == 1 ? kCullingDebugTintClass1 : debugClass == 2 ? kCullingDebugTintClass2 : kCullingDebugTintClass3;
}

// ---------------------------------------------------------------------------------------------
// Surface: UVs, coverage, graph, height, decals and normals
// ---------------------------------------------------------------------------------------------

// The material's UV transform on both sets and their derivatives. Texture derivatives are
// captured before discard and material-dependent branches, then handed to SampleGrad, so mip
// selection holds where neighbouring fragments take other paths. The UV transform is affine, so
// it scales the raw interpolant derivatives.
void ApplyMaterialUvTransform( MaterialParameters material, inout FSInput input, inout PbrSurfaceDerivatives derivatives ) {
    input.mTexCoord0 = input.mTexCoord0 * material.mUvTransform.xy + material.mUvTransform.zw;
    input.mTexCoord1 = input.mTexCoord1 * material.mUvTransform.xy + material.mUvTransform.zw;

    derivatives.mUv0Dx = derivatives.mUv0Dx * material.mUvTransform.xy;
    derivatives.mUv0Dy = derivatives.mUv0Dy * material.mUvTransform.xy;
    derivatives.mUv1Dx = derivatives.mUv1Dx * material.mUvTransform.xy;
    derivatives.mUv1Dy = derivatives.mUv1Dy * material.mUvTransform.xy;
}

// The rasterized plane's normal, from the position derivatives, for shadow receivers and decal
// fades. Evaluate derivatives before discard and divergent light loops: normal maps and
// interpolated vertex normals do not describe the rasterized plane.
float3 EvaluateReceiverNormal( FSInput input, PbrSurfaceDerivatives derivatives ) {
    float3 receiverNormal = cross( derivatives.mWorldDx, derivatives.mWorldDy );
    float receiverNormalLength = length( receiverNormal );
    return receiverNormalLength > kReceiverNormalEpsilon ? receiverNormal / receiverNormalLength : normalize( input.mNormal );
}

// ClipWaterRefraction: the refraction capture keeps geometry below the mean water plane, which
// the pass's auxiliary buffer holds in place of ray-traced indirect light.
bool IsAboveWaterPlane( FSInput input ) {
    float4 plane = buffers[parameters.mRayIndirect].LoadByteOffset<float4>( 0 );
    return dot( float4( input.mFragmentWorldPos, 1 ), plane ) > 0;
}

// The material graph's outputs at this point, limited to the ones the material lets it drive.
MaterialGraphResult EvaluateSurfaceGraph( FSInput input, PbrSurfaceDerivatives derivatives, MaterialParameters material,
    SamplerState samplerBasic ) {
#if defined( MKT_PBR_WITHOUT_GRAPH )
    return ( MaterialGraphResult )0;
#else
    MaterialGraphInputs graphInput = GetSurfaceGraphInputsGrad( input.mTexCoord0, input.mFragmentWorldPos,
        normalize( input.mNormal ), float4( input.mVertexColor ), derivatives.mUv0Dx, derivatives.mUv0Dy,
        derivatives.mWorldDx, derivatives.mWorldDy, derivatives.mNormalDx, derivatives.mNormalDy );

    SetMaterialGraphView( graphInput, LoadBufferValue<CameraInfo>( parameters.mCameraPtr, 0 ) );
    MaterialGraphBinding graphBinding = LoadMaterialGraph( material );
    if ( input.mDrawIdentity != 0 ) {
        SetSurfaceGraphPlacement( graphInput, graphBinding, parameters.mScene, input.mDrawIdentity - 1 );
    }

    MaterialGraphResult graphResult = EvaluateMaterialGraph( graphBinding, graphInput, samplerBasic );
    graphResult.mMask &= material.mGraphOutputs;
    return graphResult;
#endif
}

// The height role's frame, and parallax: the shifted UVs replace the role's set in @p input for
// every map that shades. Scale, midlevel, mode, maximum steps; bump mapping reads them later.
PbrHeightMapping EvaluateHeightMapping( inout FSInput input, PbrSurfaceDerivatives derivatives, MaterialParameters material,
    CameraInfo camera, SamplerState samplerBasic ) {
    PbrHeightMapping height;
    height.mTexture = GetMaterialTexture( material, MaterialMapHeight );
    uint heightSet = GetMaterialUvSet( material, MaterialMapHeight );
    height.mMapping = height.mTexture >= 0 ? LoadMaterialSurfaceDetail( material ).mHeightMapping : float4( 0.0 );
    height.mDu = 0;
    height.mDv = 0;
    height.mUv = heightSet == 0 ? input.mTexCoord0 : input.mTexCoord1;
    height.mHasFrame = height.mTexture >= 0 && HeightTangents( derivatives.mWorldDx, derivatives.mWorldDy,
        heightSet == 0 ? derivatives.mUv0Dx : derivatives.mUv1Dx, heightSet == 0 ? derivatives.mUv0Dy : derivatives.mUv1Dy,
        height.mDu, height.mDv );

    if ( height.mHasFrame && uint( height.mMapping.z ) == kHeightModeParallax ) {
        float2 uvDx = heightSet == 0 ? derivatives.mUv0Dx : derivatives.mUv1Dx;
        float2 uvDy = heightSet == 0 ? derivatives.mUv0Dy : derivatives.mUv1Dy;
        height.mUv = HeightParallax( textures2D[NonUniformResourceIndex( height.mTexture )], samplerBasic, height.mUv,
            normalize( camera.mViewPosition.xyz - input.mFragmentWorldPos ), normalize( input.mNormal ), height.mDu, height.mDv,
            height.mMapping.x, height.mMapping.y, uint( height.mMapping.w ), min( length( uvDx ), length( uvDy ) ) );

        if ( heightSet == 0 ) {
            input.mTexCoord0 = height.mUv;
        }
        else {
            input.mTexCoord1 = height.mUv;
        }
    }

    return height;
}

static const float kSmallestAlphaStep = 1.0e-4;

// Coverage: false where the fragment is discarded. Opaque BLEND pixels were depth-tested with the
// opaque scene and are shaded there once; only fractional coverage belongs in the sorted blend
// pass. Opaque and surviving cutout fragments fully cover their pixel: only BLEND materials pass
// fractional opacity to the transparent pipeline.
bool EvaluateCoverage( MaterialParameters material, float opacity, bool transparentPass, out float alpha ) {
#if defined( MKT_PBR_COMPUTE )
    // The depth passes already decided it.
    alpha = 1.0;
    return true;
#else
    alpha = opacity;

    // The edge is one pixel wide whatever the size of the texture on screen, with its middle at the
    // cutoff, where the single-sampled depth pass puts it.
    // https://bgolus.medium.com/anti-aliased-alpha-test-the-esoteric-alpha-to-coverage-8b177335ae4f
    if ( material.mAlphaMode == AlphaModeMask && ( parameters.mPrefilterMipLevelsAndSkybox & kPbrAlphaToCoverageBit ) != 0 ) {
        alpha = saturate( ( opacity - material.mAlphaCutoff ) / max( fwidth( opacity ), kSmallestAlphaStep ) + 0.5 );
        return alpha > 0.0;
    }

    if ( MaterialSurfaceDiscard( material, alpha, transparentPass ) ) {
        return false;
    }

    if ( material.mAlphaMode != AlphaModeBlend ) {
        alpha = 1.0f;
    }
    return true;
#endif
}

// The decals this surface receives ( base/Decal_Helpers ). A draw names its instance's slot, whose
// flags carry the decal layers it receives; water refraction captures have no clusters of their
// own and take none.
PbrDecals MakePbrDecals( FSInput input, PbrSurfaceDerivatives derivatives, MaterialParameters material, CameraInfo camera,
    OpenPbrPoint surface, float3 receiverNormal, bool waterRefraction ) {
    PbrDecals decals;
    decals.mFrame = waterRefraction ? 0 : camera.mDecals;
    decals.mReceiver.mPosition = input.mFragmentWorldPos;
    decals.mReceiver.mPositionDx = derivatives.mWorldDx;
    decals.mReceiver.mPositionDy = derivatives.mWorldDy;

    // The face normal from the position derivatives has the screen's winding, not the surface's: turn
    // it toward the viewer, the side a decal's angle fade is measured from ( as the ray hit's is ).
    decals.mReceiver.mGeometricNormal = dot( receiverNormal, camera.mViewPosition.xyz - input.mFragmentWorldPos ) < 0.0 ? -receiverNormal : receiverNormal;
    decals.mReceiver.mViewPosition = camera.mViewPosition.xyz;
    decals.mReceiver.mLayers = decals.mFrame != 0 && input.mDrawIdentity != 0
        ? GetGeometryDecalLayers( LoadGeometryInstanceRecord( LoadGeometryScene( parameters.mScene ), input.mDrawIdentity - 1 ).mFlags )
        : kGeometryDecalLayerMask;
    decals.mReceiver.mTransparent = material.mAlphaMode == AlphaModeBlend;

    // The channels the material takes ( its Decal Response ).
    decals.mChannels = GetMaterialDecalChannels( material.mFlags.y );
    decals.mSurface = MakeDecalSurface( surface.mBaseColor, surface.mSpecularRoughness, surface.mMetalness, normalize( input.mNormal ) );
    return decals;
}

// Decals over the material, before lighting: colour, roughness, metalness, occlusion and emission.
// Material decals from the DBuffer first ( opaque surfaces of the depth prepass only ), then the
// texture decals. Their normals wait for the shading normal ( EvaluateDecalNormals ).
void EvaluateSurfaceDecals( FSInput input, CameraInfo camera, inout PbrDecals decals, inout OpenPbrPoint surface ) {
    PbrDecalTextures decalTextures;
    uint dbufferChannels = decals.mReceiver.mTransparent ? 0u : decals.mChannels & ~kDecalChannelNormal;
    ApplyDecalBuffer( decals.mFrame, input.mScreenPos.xy, dbufferChannels, decals.mSurface );
    ApplyClusteredDecals( decalTextures, decals.mFrame, input.mFragmentViewPos, input.mScreenPos, camera.mPlanes.xy,
        camera.mScreenDimensions.xy, decals.mReceiver, decals.mChannels & ~kDecalChannelNormal, decals.mSurface );

    surface.mBaseColor = decals.mSurface.mBaseColor;
    surface.mSpecularRoughness = saturate( decals.mSurface.mRoughness );
    surface.mMetalness = saturate( decals.mSurface.mMetallic );
}

// The decals' normals, over the finished shading normal.
float3 EvaluateDecalNormals( FSInput input, CameraInfo camera, inout PbrDecals decals, float3 normal ) {
    PbrDecalTextures decalTextures;
    decals.mSurface.mNormal = normal;

    ApplyDecalBuffer( decals.mFrame, input.mScreenPos.xy, decals.mReceiver.mTransparent ? 0u : decals.mChannels & kDecalChannelNormal, decals.mSurface );
    ApplyClusteredDecals( decalTextures, decals.mFrame, input.mFragmentViewPos, input.mScreenPos, camera.mPlanes.xy,
        camera.mScreenDimensions.xy, decals.mReceiver, decals.mChannels & kDecalChannelNormal, decals.mSurface );

    return decals.mSurface.mNormal;
}

// The shading normal: the normal role ( none for the flat look ), the side facing the viewer,
// the height role's bump, then the graph. The decals' normals come after ( EvaluateDecalNormals ).
float3 EvaluateShadingNormal( FSInput input, PbrSurfaceDerivatives derivatives, MaterialParameters material,
    RasterMaterialTextures maps, PbrHeightMapping height, MaterialGraphResult graphResult, uint shadingModel,
    float3 flatNormal, bool frontFacing, SamplerState samplerBasic ) {
    int normalTexture = GetMaterialTexture( material, MaterialMapNormal );
    float3 n = ( shadingModel != SurfaceModelFlat && normalTexture >= 0 )
                   ? GetNormalFromMapGrad( textures2D[NonUniformResourceIndex( normalTexture )], samplerBasic, maps.GetUv( MaterialMapNormal ),
                         maps.GetUvDx( MaterialMapNormal ), maps.GetUvDy( MaterialMapNormal ),
                         input.mNormal, derivatives.mWorldDx, derivatives.mWorldDy, material.mNormalScale )
                   : normalize( input.mNormal );
    if ( shadingModel == SurfaceModelFlat ) {
        n = flatNormal;
    }

    if ( !frontFacing ) {
        n = -n;
    }

    if ( height.mHasFrame && height.mMapping.z != 0 ) {
        n = HeightBumpNormal( textures2D[NonUniformResourceIndex( height.mTexture )], samplerBasic, height.mUv, n, height.mDu, height.mDv, height.mMapping.x );
    }

    if ( ( graphResult.mMask & GraphNormal ) != 0 ) {
        n = normalize( graphResult.mNormal.xyz );

        if ( !frontFacing ) {
            n = -n;
        }
    }

    return n;
}

// The picture behind a lens: where the line of sight, going on through the glass, meets it. With V the direction to
// the viewer and T, B the surface's directions along u and v:
//
//   uv' = uv - depth ( V.T, V.B ) / V.N
float3 EvaluateLensPicture( FSInput input, PbrSurfaceDerivatives derivatives, MaterialParameters material, RasterMaterialTextures maps, float depth, CameraInfo camera ) {
    int texture = GetMaterialTexture( material, MaterialMapEmission );
    float3 tangent;
    float3 bitangent;

    if ( texture < 0 ) {
        return float3( 0.0 );
    }

    if ( HeightTangents( derivatives.mWorldDx, derivatives.mWorldDy, derivatives.mUv0Dx, derivatives.mUv0Dy, tangent, bitangent ) ) {
        float3 view = normalize( camera.mViewPosition.xyz - input.mFragmentWorldPos );
        float facing = max( abs( dot( view, normalize( input.mNormal ) ) ), kAnimeLeastLensFacing );
        float2 shift = float2( dot( view, normalize( tangent ) ), dot( view, normalize( bitangent ) ) ) * depth / facing;
        maps.mUv0 -= shift;
        maps.mUv1 -= shift;
    }

    return GetMaterialMapColor( material, MaterialMapEmission, maps.Sample( MaterialMapEmission, texture ).rgb );
}

// What the anime look adds to a point ( base/AnimeShading.slang ).
AnimePoint EvaluateAnimePoint( FSInput input, MaterialParameters material, RasterMaterialTextures maps, float3 color ) {
    int lightMap = GetMaterialTexture( material, MaterialMapLightMap );
    MaterialAnime settings = LoadMaterialAnime( material );
    AnimePoint anime = MakeAnimePoint( settings, color, lightMap >= 0 ? maps.Sample( MaterialMapLightMap, lightMap ) : kAnimeNoLightMap );

    if ( anime.mPart != AnimePartFace || input.mDrawIdentity == 0 ) {
        return anime;
    }

    AnimeHead head = LoadAnimeHead( LoadGeometryScene( parameters.mScene ), input.mDrawIdentity - 1 );
    anime.mBall = GetAnimeBall( head, input.mFragmentWorldPos );
    anime.mForward = head.mForward;
    anime.mUp = head.mUp;

    int faceShadow = GetMaterialTexture( material, MaterialMapFaceShadow );
    if ( faceShadow >= 0 ) {
        Texture2D map = textures2D[NonUniformResourceIndex( faceShadow )];
        float2 uv = maps.GetUv( MaterialMapFaceShadow );
        float2 dx = maps.GetUvDx( MaterialMapFaceShadow );
        float2 dy = maps.GetUvDy( MaterialMapFaceShadow );
        anime.mFaceMap = GetAnimeFaceMap( settings, map.SampleGrad( maps.mSampler, uv, dx, dy ), map.SampleGrad( maps.mSampler, float2( 1.0 - uv.x, uv.y ), dx, dy ) );
    }

    return anime;
}

// The coat's own normal ( geometry_coat_normal ): its lobe and its image lighting. Without a coat
// normal map the coat follows the shading normal, but over an iris the mesh's: that's the cornea.
float3 EvaluateCoatNormal( FSInput input, PbrSurfaceDerivatives derivatives, MaterialParameters material,
    RasterMaterialTextures maps, OpenPbrPoint surface, float3 n, bool frontFacing, SamplerState samplerBasic ) {
    int coatNormalTexture = GetMaterialTexture( material, MaterialMapCoatNormal );
    if ( surface.mIrisWeight > 0.0 && coatNormalTexture < 0 ) {
        float3 cornea = normalize( input.mNormal );
        return frontFacing ? cornea : -cornea;
    }

    if ( surface.mCoatWeight <= 0.0 || coatNormalTexture < 0 ) {
        return n;
    }

    float3 coatNormal = GetClearCoatNormalFromMapGrad(
        textures2D[NonUniformResourceIndex( coatNormalTexture )], samplerBasic,
        maps.GetUv( MaterialMapCoatNormal ), maps.GetUvDx( MaterialMapCoatNormal ), maps.GetUvDy( MaterialMapCoatNormal ),
        input.mNormal, derivatives.mWorldDx, derivatives.mWorldDy, LoadMaterialLayers( material ).mCoat.w
    );

    return frontFacing ? coatNormal : -coatNormal;
}

// The anisotropic lobes' direction: dP/du of the first UV set turned by the specular rotation ( the
// coat turns from it by its own ).
float3 EvaluateTangent( PbrSurfaceDerivatives derivatives, OpenPbrPoint surface, float3 n ) {
    float3 tangent = float3( 1.0, 0.0, 0.0 );

    if ( surface.mSpecularAnisotropy > 0.0 || surface.mCoatAnisotropy > 0.0 ) {
        float3 bitangent;
        GetAnisotropicFrame( n, derivatives.mWorldDx, derivatives.mWorldDy, derivatives.mUv0Dx, derivatives.mUv0Dy,
            surface.mSpecularRotation, tangent, bitangent );
    }

    return tangent;
}

PbrViewFrame EvaluateViewFrame( float3 world, CameraInfo camera, OpenPbrPoint surface, float3 n, float3 tangent ) {
    PbrViewFrame frame;
    frame.mView = normalize( camera.mViewPosition.xyz - world );
    frame.mReflection = normalize( reflect( -frame.mView, n ) );

    if ( surface.mSpecularAnisotropy > 0.0 || surface.mCoatAnisotropy > 0.0 ) {
        // Image lighting has one prefiltered lobe: bend its normal across the stretch, as Filament does.
        // https://google.github.io/filament/Filament.html#lighting/imagebasedlights/anisotropy
        float3 bitangent = cross( n, tangent );
        float3 across = cross( bitangent, frame.mView );
        float3 anisotropicNormal = cross( across, bitangent );
        float bend = surface.mSpecularAnisotropy * saturate( kAnisotropicBendRoughnessScale * surface.mSpecularRoughness );
        frame.mReflection = normalize( reflect( -frame.mView, normalize( lerp( n, anisotropicNormal, bend ) ) ) );
    }

    return frame;
}

// The raster looks' colours: the body's diffuse, and the interface's or the metal's F0
// ( F0 = ( ( ior - 1 ) / ( ior + 1 ) )^2 times specular_weight for the dielectric ).
PbrLobeColors EvaluateLobeColors( OpenPbrPoint surface ) {
    float3 baseAlbedo = surface.mBaseColor * surface.mBaseWeight;
    float iorRatio = ( surface.mSpecularIor - 1.0 ) / ( surface.mSpecularIor + 1.0 );

    PbrLobeColors colors;
    colors.mDiffuse = baseAlbedo * ( 1.0 - surface.mMetalness ) * ( 1.0 - surface.mTransmissionWeight );
    colors.mF0 = lerp( float3( iorRatio * iorRatio ) * surface.mSpecularWeight, baseAlbedo, surface.mMetalness ) * surface.mSpecularColor;
    return colors;
}

// ---------------------------------------------------------------------------------------------
// Direct lighting
// ---------------------------------------------------------------------------------------------

// The light as it reaches this point: the atmosphere's sunlight already holds the illuminance of
// a sun, and clouds shadow every directional light.
LightInfo PrepareSurfaceLight( LightInfo light, float3 world, CameraInfo camera ) {
    if ( light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL && light.mDirection.w > 0.5 && camera.mAtmosphere != 0 ) {
        AtmosphereData atmosphere = ( ( BufferReference<AtmosphereData> )camera.mAtmosphere )[0];

        light.mDiffuse.xyz = AtmosSurfaceSun( atmosphere, world, textures2D[camera.mAtmosphereTransmittance], samplers[camera.mAtmosphereSampler] );
        light.mIntensity = 1.0;
    }

    if ( light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ) {
        light.mDiffuse.rgb *= CloudSurfaceShadow( camera.mClouds, world, normalize( -light.mDirection.xyz ) );
    }

    return light;
}

// An area light: a representative point per lobe ( AreaLighting_Helpers ), for the body's diffuse
// and the interface's or the metal's reflection, under the coat and fuzz's cover. Textured
// emitters scale each lobe by the texture they show.
float3 EvaluateAreaLightContribution( LightInfo light, float3 world, float3 n, float3 v, OpenPbrPoint surface,
    PbrLobeColors colors, OpenPbrRasterSurface shading, uint shadingModel, float4 look, bool stylized, float visibility ) {
    AreaSurfaceLighting area = EvaluateAreaLight( light, world, n, v, colors.mDiffuse, colors.mF0, surface.mSpecularColor, surface.mSpecularRoughness );

    if ( light.mAreaEmission.x != kInvalidTextureIndex ) {
        Texture2D source = textures2D[NonUniformResourceIndex( light.mAreaEmission.x )];
        SamplerState sourceSampler = samplers[NonUniformResourceIndex( light.mAreaEmission.y )];

        area.mDiffuse *= AreaDiffuseTexture( light, world, n, source, sourceSampler );
        area.mSpecular *= AreaSpecularTexture( light, area, surface.mSpecularRoughness, source, sourceSampler );
    }

    float3 radiance = light.mDiffuse.xyz * light.mIntensity;
    return stylized
        ? radiance * StylizedDirect( colors.mDiffuse, colors.mF0, surface.mSpecularRoughness, n, v, area.mDirection, shadingModel, look, visibility, area.mWeight )
        : radiance * ( area.mDiffuse + area.mSpecular ) * shading.mBxDF.mViewScale.rgb * ( 1.0 - shading.mBxDF.mFuzz.Reflected() );
}

// A directional, point or spot light: illuminance at the point, through the OpenPBR BxDF or the
// stylized look. Directional lights carry illuminance; point and spot lights fall off with
// distance and their cone ( PunctualLighting_Helpers.slang ).
float3 EvaluatePunctualLightContribution( LightInfo light, float3 world, float3 n, float3 v, OpenPbrPoint surface,
    PbrLobeColors colors, OpenPbrRasterSurface shading, OpenPbrTableBindings tables, uint shadingModel, float4 look, bool stylized, float visibility ) {
    bool directional = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL;
    float3 toLight = directional ? -light.mDirection.xyz : light.mPosition.xyz - world;
    float3 l = normalize( toLight );
    float3 illuminance = light.mDiffuse.xyz * light.mIntensity * ( directional ? 1.0 : GetPunctualAttenuation( light, toLight ) );

    return stylized
        ? illuminance * StylizedDirect( colors.mDiffuse, colors.mF0, surface.mSpecularRoughness, n, v, l, shadingModel, look, visibility )
        : illuminance * shading.EvaluateLight( tables, l );
}

// What the media between the point and the light let through: fog volumes, and hair over this
// surface ( a scalp, a furred body ), which shadows it like a medium.
float3 EvaluateLightTransmittance( LightInfo light, float3 world, CameraInfo camera ) {
    float3 mediumTransmittance = 1.0;
    bool directional = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL;
    float3 delta = directional ? -light.mDirection.xyz : light.mPosition.xyz - world;
    float reach = directional ? kHairUnbounded : length( delta );

    mediumTransmittance = GetFogTransmittance( camera, world, normalize( delta ), reach, directional );

    if ( camera.mHairGroomCount != 0 ) {
        mediumTransmittance *= HairSurfaceTransmittance( camera.mHairGrooms, camera.mHairDensity, camera.mHairGroomCount,
            world, normalize( delta ), reach );
    }
    return mediumTransmittance;
}

// Direct illumination from the pixel cluster's light list. Each light contribution is weighted
// by its shadow and participating-medium visibility. Ray-traced direct light, where enabled,
// replaces the punctual lights of OpenPBR surfaces; analytic area lights remain additive.
float3 EvaluateDirectLighting( PbrPixel pixel, CameraInfo camera, PbrSurfacePoint point, PbrLobeColors colors,
    OpenPbrRasterSurface shading, OpenPbrTableBindings tables, float3 v, bool stylized, bool useRayLighting, bool waterRefraction ) {
    float3 lightContribution = float3( 0.0 );
    float3 world = pixel.mWorldPosition;
    float viewDepth = -pixel.mViewPosition.z;

    // The capture under water sees hidden geometry and more than the view, which the grid doesn't cover.
    LightIterator lights = waterRefraction ? GetAllLights( camera ) : GetLights( camera, pixel.mViewPosition, pixel.mScreenPosition );
    LightInfo light;

    while ( GetNextLight( lights, world, light ) ) {
        light = PrepareSurfaceLight( light, world, camera );

        // Hybrid direct lighting replaces punctual lights only; analytic raster area lights remain additive.
        bool isTraced = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ? ( parameters.mRayDirect & kRayDirectWithoutSunsBit ) == 0 : light.mActiveLightType != LIGHT_TYPE_AREA;
        if ( useRayLighting && parameters.mRayDirect != kInvalidTextureIndex && isTraced ) {
            continue;
        }

        // The stylized looks band their light by its visibility, so they read the shadow first.
        float visibility = stylized ? LightShadow( light, camera.mHairShadow, world, point.mReceiverNormal, viewDepth, pixel.mScreenPosition.xyz ) : 1.0;

        float3 contribution = light.mActiveLightType == LIGHT_TYPE_AREA
            ? EvaluateAreaLightContribution( light, world, point.mNormal, v, point.mOpenPbr, colors, shading, point.mModel, point.mStylized, stylized, visibility )
            : EvaluatePunctualLightContribution( light, world, point.mNormal, v, point.mOpenPbr, colors, shading, tables, point.mModel, point.mStylized, stylized, visibility );

        // Range, cone and surface-facing tests can eliminate the light.
        // Do not fetch its PCF taps when visibility cannot affect the result.
        if ( any( contribution != float3( 0.0 ) ) ) {
            float shadow = stylized ? 1.0 : LightShadow( light, camera.mHairShadow, world, point.mReceiverNormal, viewDepth, pixel.mScreenPosition.xyz );
            lightContribution += contribution * shadow * EvaluateLightTransmittance( light, world, camera );
        }
    }

    if ( useRayLighting && parameters.mRayDirect != kInvalidTextureIndex ) {
        lightContribution += textures2D[parameters.mRayDirect & ~kRayDirectWithoutSunsBit].Load( int3( int2( pixel.mScreenPosition.xy ), 0 ) ).rgb;
    }

    return lightContribution;
}

// ---------------------------------------------------------------------------------------------
// Image lighting, occlusion and emission
// ---------------------------------------------------------------------------------------------

// The environment's weights per lobe, from the split-sum table at N·V and the roughness.
OpenPbrEnvironmentWeights EvaluateEnvironmentWeights( OpenPbrRasterSurface shading, OpenPbrTableBindings tables, OpenPbrPoint surface,
    float3 v, float NdotV ) {
    Texture2D brdfLUT = textures2D[parameters.mBrdfColorTargetID];
    SamplerState samplerCube = samplers[parameters.mSamplerCubeID];// Linear, clamped environment/LUT sampling.

    float2 integratedBrdf = brdfLUT.SampleLevel( samplerCube, float2( NdotV, 1 - surface.mSpecularRoughness ), 0 ).rg;
    return GetOpenPbrEnvironmentWeights( shading, tables, integratedBrdf, v );
}

// Screen-space occlusion and, with CORTAO, the bent normal: the mean unoccluded direction.
// Diffuse environment light is gathered around the bent normal instead of the surface
// normal, so light arrives from where the surroundings leave the sky open.
PbrScreenOcclusion EvaluateScreenOcclusion( PbrPixel point, float3 n, bool environmentLighting ) {
    PbrScreenOcclusion occlusion;
    occlusion.mOcclusion = 1.0;
    occlusion.mDiffuseNormal = n;
    occlusion.mHasBentNormal = false;

    if ( !environmentLighting || parameters.mSsaoTextureID == kInvalidTextureIndex ) {
        return occlusion;
    }

    uint aoTexture = parameters.mSsaoTextureID & ~kAoBentNormalBit;
    uint width;
    uint height;
    textures2D[aoTexture].GetDimensions( width, height );

    int2 pixel = clamp( int2( point.mScreenPosition.xy ), int2( 0 ), int2( width, height ) - 1 );
    float4 ao = textures2D[aoTexture].Load( int3( pixel, 0 ) );
    occlusion.mOcclusion = pow( saturate( ao.r ), max( parameters.mSsaoIntensity, 0.0 ) );

    if ( ( parameters.mSsaoTextureID & kAoBentNormalBit ) != 0 && dot( ao.yzw, ao.yzw ) > kMinBentNormalLengthSquared ) {
        occlusion.mDiffuseNormal = normalize( ao.yzw );
        occlusion.mHasBentNormal = true;
    }
    return occlusion;
}

// Image lighting: the irradiance around the diffuse normal and the prefiltered specular, coat and
// transmission lobes, each weighted by its environment albedo. Ray-traced diffuse already includes
// visibility and sky illumination: it replaces only the enabled lobe to avoid counting environment
// light twice. The stylized looks take the irradiance on their diffuse alone.
PbrImageLighting EvaluateImageLighting( PbrPixel pixel, CameraInfo camera, OpenPbrPoint surface, OpenPbrEnvironmentWeights environment,
    PbrLobeColors colors, PbrViewFrame view, float3 n, float3 coatNormal, float3 diffuseNormal, bool stylized, bool useRayLighting ) {
    SamplerState samplerCube = samplers[parameters.mSamplerCubeID];
    TextureCube prefilteredMap = texturesCube[parameters.mPrefilterCubeRtID];
    TextureCube irradianceMap = texturesCube[parameters.mIrradianceCubeRtID];

    float maxLod = max( float( parameters.mPrefilterMipLevelsAndSkybox & kPbrPrefilterMipMask ) - 1, 0 );
    float3 sky = irradianceMap.SampleLevel( samplerCube, diffuseNormal, 0 ).rgb * parameters.mScaleIblAmbient;
    float3 ambient = GetAmbientLight( camera.mAmbientLight, pixel.mWorldPosition, diffuseNormal, sky );
    float skyScale = GetAmbientReflectionScale( camera.mAmbientLight, ambient, sky );
    float3 diffuse = ambient * environment.mDiffuse;
    ReflectionProbeSet probes = GetPixelReflectionProbes( camera, pixel.mViewPosition, pixel.mScreenPosition );
    float3 specular = SampleSpecularEnvironment( prefilteredMap, samplerCube, probes, pixel.mWorldPosition, view.mReflection,
                          surface.mSpecularRoughness, surface.mSpecularRoughness * maxLod, skyScale ) * environment.mSpecular;

    if ( any( environment.mCoat > 0.0 ) ) {
        specular += SampleSpecularEnvironment( prefilteredMap, samplerCube, probes, pixel.mWorldPosition,
                        reflect( -view.mView, coatNormal ), surface.mCoatRoughness, surface.mCoatRoughness * maxLod, skyScale ) * environment.mCoat;
    }

    if ( any( environment.mTransmission > 0.0 ) ) {
        // Environment transmission is a thin-volume approximation for ordinary glass meshes. Water's
        // separate shader additionally samples scene colour.
        specular += prefilteredMap.SampleLevel( samplerCube, environment.mRefraction, surface.mSpecularRoughness * maxLod ).rgb * skyScale * environment.mTransmission;
    }

    specular *= parameters.mScaleIblAmbient;

    bool rayDiffuse = useRayLighting && ( parameters.mPrefilterMipLevelsAndSkybox & kPbrRayDiffuseBit ) != 0;
    bool raySpecular = useRayLighting && ( parameters.mPrefilterMipLevelsAndSkybox & kPbrRaySpecularBit ) != 0;

    PbrImageLighting lighting;
    lighting.mEnvironmentSpecular = raySpecular ? float3( 0.0 ) : specular;
    lighting.mLighting = ( rayDiffuse ? float3( 0.0 ) : diffuse ) + lighting.mEnvironmentSpecular;

    if ( stylized ) {
        lighting.mEnvironmentSpecular = float3( 0.0 );
        lighting.mLighting = GetAmbientLight( camera.mAmbientLight, pixel.mWorldPosition, n,
                                 irradianceMap.SampleLevel( samplerCube, n, 0 ).rgb * parameters.mScaleIblAmbient ) * colors.mDiffuse;
    }
    return lighting;
}

// The occlusion role by its strength, 1 + s ( texel - 1 ), times the decals'. It dims image lighting
// only: direct light and ray-traced indirect light have their own visibility.
float EvaluateMaterialOcclusion( MaterialParameters material, RasterMaterialTextures maps, float decalOcclusion ) {
    int occlusionTexture = GetMaterialTexture( material, MaterialMapOcclusion );
    if ( occlusionTexture < 0 ) {
        return decalOcclusion;
    }

    return lerp( 1.0, maps.Sample( MaterialMapOcclusion, occlusionTexture ).r, material.mOcclusionStrength ) * decalOcclusion;
}

// Hair over this surface hides most of the sky above it.
float3 EvaluateHairOcclusion( CameraInfo camera, float3 world, float3 n, bool environmentLighting ) {
    if ( camera.mHairGroomCount == 0 || !environmentLighting ) {
        return 1.0;
    }
    return HairSurfaceTransmittance( camera.mHairGrooms, camera.mHairDensity, camera.mHairGroomCount, world, n, kHairUnbounded );
}

// Emission adds radiance independently of incoming lights, in scene-linear HDR until tone mapping;
// a video screen's pixel grid and viewing angle shape it ( Video_Helpers ).
float3 EvaluateEmission( FSInput input, PbrSurfaceDerivatives derivatives, MaterialParameters material, OpenPbrTableBindings tables,
    OpenPbrPoint surface, float NdotV ) {
    bool emissionUv0 = GetMaterialUvSet( material, MaterialMapEmission ) == 0;
    return ApplyVideoDisplay( material, emissionUv0 ? input.mTexCoord0 : input.mTexCoord1,
        emissionUv0 ? derivatives.mUv0Dx : derivatives.mUv1Dx, emissionUv0 ? derivatives.mUv0Dy : derivatives.mUv1Dy, NdotV,
        GetOpenPbrViewedEmission( tables, surface, NdotV ) );
}

// ---------------------------------------------------------------------------------------------
// Shading
// ---------------------------------------------------------------------------------------------

#if !defined( MKT_PBR_COMPUTE )
// The hardware's derivatives of the raw interpolants, taken before any branch.
PbrSurfaceDerivatives GetPbrSurfaceDerivatives( FSInput input ) {
    PbrSurfaceDerivatives derivatives;
    derivatives.mUv0Dx = ddx( input.mTexCoord0 );
    derivatives.mUv0Dy = ddy( input.mTexCoord0 );
    derivatives.mUv1Dx = ddx( input.mTexCoord1 );
    derivatives.mUv1Dy = ddy( input.mTexCoord1 );
    derivatives.mWorldDx = ddx( input.mFragmentWorldPos );
    derivatives.mWorldDy = ddy( input.mFragmentWorldPos );
    derivatives.mNormalDx = ddx( normalize( input.mNormal ) );
    derivatives.mNormalDy = ddy( normalize( input.mNormal ) );
    return derivatives;
}
#endif

PbrPixel MakePbrPixel( FSInput input ) {
    PbrPixel pixel;
    pixel.mWorldPosition = input.mFragmentWorldPos;
    pixel.mViewPosition = input.mFragmentViewPos;
    pixel.mScreenPosition = input.mScreenPos;
    return pixel;
}

// What the material is at this point. Derivatives are explicit ( SampleGrad throughout ). False where
// the pass draws nothing: coverage, sidedness and the water clip plane.
bool EvaluatePbrSurface( FSInput input, PbrSurfaceDerivatives derivatives, CameraInfo camera, out PbrSurfacePoint point, out float alpha ) {
    point = ( PbrSurfacePoint )0;
    alpha = 1.0;

    // The hot block only; the sections below are loaded where their features shade.
    MaterialParameters material = LoadMaterial( parameters.mMaterialsPtr, input.mMaterialIndex );
    ApplyMaterialUvTransform( material, input, derivatives );

    bool transparentPass = ( parameters.mPrefilterMipLevelsAndSkybox & PBR_TRANSPARENT_SURFACE_PASS ) != 0;
    bool afterDepthOfField = ( parameters.mPrefilterMipLevelsAndSkybox & PBR_AFTER_DEPTH_OF_FIELD_PASS ) != 0;
    if ( transparentPass && afterDepthOfField != MaterialDrawnAfterDepthOfField( material ) ) {
        return false;
    }

    point.mReceiverNormal = EvaluateReceiverNormal( input, derivatives );
    float3 flatNormal = SurfaceFaceNormal( derivatives.mWorldDx, derivatives.mWorldDy, input.mNormal );

    bool waterRefraction = ( parameters.mPrefilterMipLevelsAndSkybox & kPbrWaterRefractionPass ) != 0;
    if ( waterRefraction && IsAboveWaterPlane( input ) ) {
        return false;
    }

#if !defined( MKT_PBR_COMPUTE )
    if ( MaterialBackfaceDiscard( input.mFaceFlags, input.mIsFrontFace ) || IsFadedAway( input.mFaceFlags, input.mScreenPos.xy ) ) {
        return false;
    }
#endif

    point.mModel = GetSurfaceModel( material );
    SamplerState samplerBasic = samplers[parameters.mSamplerBasicID];// Normal 2D samplers

    // The graph sees the UVs before parallax; every map after it sees the shifted ones.
    MaterialGraphResult graphResult = EvaluateSurfaceGraph( input, derivatives, material, samplerBasic );
    PbrHeightMapping height = EvaluateHeightMapping( input, derivatives, material, camera, samplerBasic );

    // OpenPBR's parameters: factors times texture roles and the vertex colour, the checkerboard and
    // gradient, then the graph. Coverage is decided before any lighting.
    RasterMaterialTextures maps = MakeRasterMaterialTextures( material, samplerBasic, input.mTexCoord0, input.mTexCoord1, derivatives.mUv0Dx, derivatives.mUv0Dy, derivatives.mUv1Dx, derivatives.mUv1Dy );
    point.mOpenPbr = ResolveRasterOpenPbr( material, maps, float4( input.mVertexColor ), input.mFragmentWorldPos, abs( derivatives.mWorldDx ) + abs( derivatives.mWorldDy ), flatNormal, graphResult );

    point.mOpenPbr.mEmission *= GetEmissionScale( camera, material );

    if ( point.mModel == SurfaceModelAnime ) {
        MaterialAnime anime = LoadMaterialAnime( material );

        if ( uint( anime.mLight.w ) == AnimePartLens ) {
            float3 picture = EvaluateLensPicture( input, derivatives, material, maps, anime.mExtra.z, camera ) * anime.mExtra.w;
            point.mOpenPbr.mBaseColor = point.mOpenPbr.mBaseColor * point.mOpenPbr.mOpacity + picture;
            point.mOpenPbr.mOpacity = saturate( max( point.mOpenPbr.mOpacity, max( picture.r, max( picture.g, picture.b ) ) ) );
            point.mOpenPbr.mBaseColor /= max( point.mOpenPbr.mOpacity, 1e-3 );
            point.mOpenPbr.mEmission = float3( 0.0 );
        }
    }

    if ( !EvaluateCoverage( material, point.mOpenPbr.mOpacity, transparentPass, alpha ) ) {
        return false;
    }

    PbrDecals decals = MakePbrDecals( input, derivatives, material, camera, point.mOpenPbr, point.mReceiverNormal, waterRefraction );
    EvaluateSurfaceDecals( input, camera, decals, point.mOpenPbr );

    // The shading normal, the decals' normals over it, and the coat's.
    bool frontFacing = MaterialFrontFacing( input.mFaceFlags, input.mIsFrontFace );
    point.mNormal = EvaluateShadingNormal( input, derivatives, material, maps, height, graphResult, point.mModel, flatNormal, frontFacing, samplerBasic );

    // Culling-camera diagnostics keep material cutouts, sidedness and transparent opacity.
    uint cullingClass = ( input.mFaceFlags & kGeometryDebugMask ) >> kGeometryDebugShift;
    if ( cullingClass != 0 ) {
        point.mModel = SurfaceModelUnlit;
        point.mOpenPbr.mBaseColor = CullingDebugTint( cullingClass );
        return true;
    }

    if ( point.mModel == SurfaceModelUnlit ) {
        point.mEmission = point.mOpenPbr.mEmission + decals.mSurface.mEmission;
        return true;
    }

    point.mNormal = EvaluateDecalNormals( input, camera, decals, point.mNormal );

    if ( !transparentPass && !waterRefraction && material.mFlags.x != SurfaceModelUnlit ) {
        ApplyWeather( camera.mWeather, point.mOpenPbr, point.mNormal, input.mFragmentWorldPos, point.mReceiverNormal, material.mPorosity,
            GetWeatherFootprint( length( camera.mViewPosition.xyz - input.mFragmentWorldPos ) ) );
    }

    point.mCoatNormal = EvaluateCoatNormal( input, derivatives, material, maps, point.mOpenPbr, point.mNormal, frontFacing, samplerBasic );
    point.mTangent = EvaluateTangent( derivatives, point.mOpenPbr, point.mNormal );
    point.mStylized = SurfaceStylized( point.mModel ) ? LoadMaterialRaster( material ).mStylized : float4( 0.0 );
    point.mOcclusion = EvaluateMaterialOcclusion( material, maps, decals.mSurface.mOcclusion );

    if ( point.mModel == SurfaceModelAnime ) {
        point.mAnime = EvaluateAnimePoint( input, material, maps, point.mOpenPbr.mBaseColor );
    }

    float NdotV = clamp( dot( point.mNormal, normalize( camera.mViewPosition.xyz - input.mFragmentWorldPos ) ), kMinNdotV, 1.0 );
    point.mEmission = EvaluateEmission( input, derivatives, material, camera.mOpenPbrTables, point.mOpenPbr, NdotV ) + decals.mSurface.mEmission;
    return true;
}

// What comes after all light: the shadows' debug tint, and the air before glass.
float3 FinishLitColor( PbrPixel pixel, CameraInfo camera, float3 color ) {
    if ( camera.mShadowDebugView != kShadowDebugViewOff ) {
        // Tint the fully shaded scene so textures and shadows remain visible.
        // Multiplication preserves dark shadows without adding debug emission.
        float3 tint = ShadowDebugTint( -pixel.mViewPosition.z );
        color *= lerp( float3( 1.0 ), tint, kShadowDebugTintWeight );
    }

    // Opaque pixels get the air at the end, all at once; glass at its own distance here, before it is blended.
    if ( ( parameters.mPrefilterMipLevelsAndSkybox & PBR_TRANSPARENT_SURFACE_PASS ) != 0 ) {
        color = ApplyAir( GetAirLight( camera, pixel.mScreenPosition.xy / camera.mScreenDimensions.xy, pixel.mWorldPosition ), color );
    }

    return color;
}

#include "AnimeLighting.slang"

// The light a point sends to the camera.
FSOutput LightPbrSurface( PbrPixel pixel, CameraInfo camera, PbrSurfacePoint point, float alpha ) {
    FSOutput output = ( FSOutput )0;

    if ( point.mModel == SurfaceModelUnlit ) {
        output.mColor = float4( point.mOpenPbr.mBaseColor * GetUnlitLight( camera ) + point.mEmission, alpha );
        return output;
    }

    // Ray-traced lighting evaluates OpenPBR; the raster looks keep raster lights, shadows and IBL.
    bool waterRefraction = ( parameters.mPrefilterMipLevelsAndSkybox & kPbrWaterRefractionPass ) != 0;
    bool stylized = SurfaceStylized( point.mModel );
    bool useRayLighting = !waterRefraction && point.mModel == SurfaceModelOpenPbr;
    bool environmentLighting = ( parameters.mPrefilterMipLevelsAndSkybox & kPbrEnvironmentLightingBit ) != 0u;

    OpenPbrTableBindings tables = camera.mOpenPbrTables;
    PbrViewFrame view = EvaluateViewFrame( pixel.mWorldPosition, camera, point.mOpenPbr, point.mNormal, point.mTangent );
    OpenPbrRasterSurface shading = MakeOpenPbrRasterSurface( tables, point.mOpenPbr, point.mNormal, point.mTangent, view.mView, point.mCoatNormal );
    PbrLobeColors colors = EvaluateLobeColors( point.mOpenPbr );

    // Direct lights first, then image lighting. SSAO and material occlusion modulate the indirect
    // term rather than darkening direct illumination indiscriminately.
    float3 lightContribution = EvaluateDirectLighting( pixel, camera, point, colors, shading, tables, view.mView, stylized, useRayLighting, waterRefraction );

    float NdotV = clamp( dot( point.mNormal, view.mView ), kMinNdotV, 1.0 );
    OpenPbrEnvironmentWeights environment = EvaluateEnvironmentWeights( shading, tables, point.mOpenPbr, view.mView, NdotV );
    PbrScreenOcclusion screenOcclusion = EvaluateScreenOcclusion( pixel, point.mNormal, environmentLighting );

    PbrImageLighting image = ( PbrImageLighting )0;
    if ( environmentLighting ) {
        image = EvaluateImageLighting( pixel, camera, point.mOpenPbr, environment, colors, view, point.mNormal, point.mCoatNormal, screenOcclusion.mDiffuseNormal, stylized, useRayLighting );
    }

    float ambientOcclusion = screenOcclusion.mOcclusion * point.mOcclusion;
    float3 hairOcclusion = EvaluateHairOcclusion( camera, pixel.mWorldPosition, point.mNormal, environmentLighting );

    // The coat and the glass behind it take the base's: their lobes point nearly the same way.
    float roughness = point.mOpenPbr.mSpecularRoughness;
    float specularOcclusion = screenOcclusion.mHasBentNormal
        ? GetSpecularOcclusion( screenOcclusion.mDiffuseNormal, ambientOcclusion, view.mReflection, roughness )
        : GetSpecularOcclusion( NdotV, ambientOcclusion, roughness );

    float3 imageDiffuse = image.mLighting - image.mEnvironmentSpecular;
    float3 imageLight = imageDiffuse * ambientOcclusion + image.mEnvironmentSpecular * specularOcclusion;
    float3 color = lightContribution + imageLight * hairOcclusion;
    if ( useRayLighting && parameters.mRayIndirect != kInvalidTextureIndex ) {
        color += textures2D[parameters.mRayIndirect].Load( int3( int2( pixel.mScreenPosition.xy ), 0 ) ).rgb;
    }

    color = FinishLitColor( pixel, camera, color + point.mEmission );

#if defined( MKT_SSR_CAPTURE )
    // The material's environment-specular weight, so the reflection compositor can replace that
    // lobe without duplicating its energy. The coat and the raster looks keep their environment.
    if ( !stylized && point.mOpenPbr.mCoatWeight <= 0.0 ) {
        output.mSurfaceResponse = float4( environment.mSpecular, point.mOpenPbr.mSpecularRoughness );
        output.mEnvironmentSpecular = float4( image.mEnvironmentSpecular * specularOcclusion, 1 );
    }
#endif
    output.mColor = float4( color, alpha );

    return output;
}

// Both at once, for the passes that light what they draw. False where the fragment is discarded.
bool ShadePbrSurface( FSInput input, PbrSurfaceDerivatives derivatives, out FSOutput output ) {
    output = ( FSOutput )0;

    CameraInfo camera = ( ( BufferReference<CameraInfo> )parameters.mCameraPtr )[0];
    PbrSurfacePoint point;
    float alpha;
    if ( !EvaluatePbrSurface( input, derivatives, camera, point, alpha ) ) {
        return false;
    }

#if !defined( MKT_PBR_COMPUTE )
    if ( ( parameters.mPrefilterMipLevelsAndSkybox & kPbrSoftGlintsBit ) != 0 ) {
        point.mOpenPbr.mSpecularRoughness = SoftenGlints( point.mOpenPbr.mSpecularRoughness, ddx( point.mNormal ), ddy( point.mNormal ) );
    }
#endif

    if ( point.mModel == SurfaceModelAnime ) {
        output.mColor = float4( LightAnimeSurface( MakePbrPixel( input ), camera, point, NearShadowMap() ), alpha );
        return true;
    }

    output = LightPbrSurface( MakePbrPixel( input ), camera, point, alpha );
    return true;
}
