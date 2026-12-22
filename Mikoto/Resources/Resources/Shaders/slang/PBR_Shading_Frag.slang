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
//
// Layout: includes, constants, structs, resource bindings, then functions. ShadePbrSurface at the
// end runs the Evaluate* steps in order; each one evaluates one part of the surface.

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
#include "base/ReflectionProbe_Helpers.slang"
#include "base/ShadowMap_Helpers.slang"
#include "base/Video_Helpers.slang"
#include "base/SurfaceShading_Helpers.slang"
#include "base/Tonemap_Helpers.slang"
#include "base/Volume_Helpers.slang"
#include "openpbr/OpenPbr_Raster.slang"

// ---------------------------------------------------------------------------------------------
// Constants
// ---------------------------------------------------------------------------------------------

// A bindless index that names no texture: ray-traced inputs, area-light emission and the AO image.
static const uint kInvalidTextureIndex = 0xFFFFFFFFu;

// Bit on mSsaoTextureID: the AO texture also holds a world-space bent normal in yzw
// ( CORTAO ). Matches kAoBentNormalBit in PostProcessModule.hh.
static const uint kAoBentNormalBit = 1u << 30;

// The bent normal is used only where it is long enough to be trusted ( squared length ).
static const float kMinBentNormalLengthSquared = 0.25;

// DrawParams::mPrefilterMipLevelsAndSkybox ( GeometryShadingModule ): the prefiltered sky's mip
// count in the low bits, then the pass flags. Bit 26 is PBR_AFTER_DEPTH_OF_FIELD_PASS, bit 27
// kPbrWaterRefractionPass and bit 28 PBR_TRANSPARENT_SURFACE_PASS ( their own headers ).
static const uint kPbrPrefilterMipMask = 0x03FFFFFFu;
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

// The widest blocker search and penumbra, in shadow-map UV for directional and spot lights and in
// radians around the ray for point lights.
static const float kShadowMaxSearchUv = 0.1;
static const float kPointShadowMaxSearch = 0.2;

// The point-light PCF fallback spaces its rays this many texels apart.
static const float kPointShadowPcfTexels = 2.0;

// Below this |direction.y| a point light's tangent frame starts from world up, above it from +Z.
static const float kPointShadowUpThreshold = 0.99;

// Guards against division by zero in the shadow projections and penumbra estimates.
static const float kShadowMinAxisScale = 1e-6;    // a light matrix row's length
static const float kShadowMinLightDistance = 0.001;// receiver to point or spot light
static const float kShadowMinBlockerDepth = 0.0001;
static const float kPointShadowMinDistance = 1e-5;

// A cascade hands over to the next across the last tenth of its range: the blend starts at 90% of
// the way from its start to its split.
static const float kCascadeBlendStart = 0.9;
static const float kCascadeBlendWidth = 0.1;
static const float kCascadeMinBlendRange = 0.0001;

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

// ---------------------------------------------------------------------------------------------
// Structs
// ---------------------------------------------------------------------------------------------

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

// The view, its reflection, and the anisotropic frame's tangent.
struct PbrViewFrame {
    float3 mView;
    float3 mReflection;
    float3 mTangent;
};

// The colours the raster looks and the area lights shade with: the body's diffuse, and the
// interface's or the metal's F0.
struct PbrLobeColors {
    float3 mDiffuse;
    float3 mF0;
    float4 mStylized;// the stylized looks' settings, zero for the other models
};

// Screen-space occlusion and, with CORTAO, the bent normal the diffuse environment is gathered around.
struct PbrScreenOcclusion {
    float mOcclusion;
    float3 mDiffuseNormal;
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
MKT_DECLARE_TEXTURE_SRV( TextureCube ) texturesCube;

#if defined( MKT_PBR_VISIBILITY )
// The visibility-buffer compute entry assembles these per thread from its own
// push constants and a per-frame buffer (128 bytes of draw state do not fit
// beside the visibility-buffer bindings).
static DrawParams parameters;
#else
MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );
#endif

// ---------------------------------------------------------------------------------------------
// Environment and material sampling
// ---------------------------------------------------------------------------------------------

// The specular environment along @p ray at @p position: the reflection probes' share, the sky the rest.
float3 SampleSpecularEnvironment( TextureCube sky, SamplerState sampler, ReflectionProbeSet probes, float3 position, float3 ray, float roughness, float skyLod ) {
    PbrProbeCubes cubes = { sampler };
    float remaining;
    float3 local = EvaluateReflectionProbes( cubes, probes, position, ray, roughness, remaining );

    return remaining > kReflectionProbeMinWeight ? local + remaining * sky.SampleLevel( sampler, ray, skyLod ).rgb : local;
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

// Tap @p index of the golden-angle disk ( see kShadowDiskSampleCount ).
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
    float search = distant ? record.mBias.z / max( length( matrix[2].xyz ), kShadowMinAxisScale ) * uvScale
                           : record.mBias.z / max( length( world - record.mPositionRange.xyz ), kShadowMinLightDistance ) * uvScale;
    search = min( search, kShadowMaxSearchUv );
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
    float radius = distant ? max( receiver - blocker, 0 ) / max( length( matrix[2].xyz ), kShadowMinAxisScale ) * record.mBias.z * uvScale
                           : record.mBias.z * max( receiver - blocker, 0 ) / max( blocker, kShadowMinBlockerDepth ) / max( length( world - record.mPositionRange.xyz ), kShadowMinLightDistance ) * uvScale;
    return min( radius, kShadowMaxSearchUv );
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

// The cascade that shades @p viewDepth, and how far it has handed over to the next one: across
// the last kCascadeBlendWidth of its range, from kCascadeBlendStart of the way to its split.
uint SelectShadowCascade( ShadowMetadata record, float viewDepth, out float blend ) {
    uint cascade = 0;
    while ( cascade + 1 < record.mFaceCount && viewDepth > record.mCascadeSplits[cascade] ) {
        ++cascade;
    }

    float start = cascade == 0 ? record.mPositionRange.w : record.mCascadeSplits[cascade - 1];
    blend = saturate( ( viewDepth - lerp( start, record.mCascadeSplits[cascade], kCascadeBlendStart ) ) /
                      max( ( record.mCascadeSplits[cascade] - start ) * kCascadeBlendWidth, kCascadeMinBlendRange ) );
    return cascade;
}

// A directional light's visibility: the screen-space visibility image where it holds this
// fragment, otherwise the cascades' PCF, and the grass contact shadow over either.
float EvaluateDirectionalShadow( uint recordIndex, ShadowMetadata record, float3 world, float3 normal, float viewDepth,
    float3 screenPosition, float bias ) {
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

    float blend;
    uint cascade = SelectShadowCascade( record, viewDepth, blend );
    float visibility = ShadowPCF( recordIndex, record, cascade, world, normal, bias );
    if ( blend > 0 ) {
        float next = cascade + 1 < record.mFaceCount
                         ? ShadowPCF( recordIndex, record, cascade + 1, world, normal, bias )
                         : 1;
        visibility = lerp( visibility, next, blend );
    }

    // Use the stronger occlusion instead of counting the same canopy twice.
    return min( visibility, contact );
}

// A point light's visibility over its cube: PCSS on rays around the light-to-receiver direction,
// or 3x3 PCF rays, each re-selecting its cube face.
float EvaluatePointShadow( uint recordIndex, ShadowMetadata record, float3 world, float3 normal, float bias ) {
    float3 delta = world - record.mPositionRange.xyz;
    float distance = length( delta );
    if ( distance < kPointShadowMinDistance || distance >= record.mPositionRange.w ) {
        return 1;
    }

    float3 direction = delta / distance;
    float3 up = abs( direction.y ) < kPointShadowUpThreshold ? float3( 0, 1, 0 ) : float3( 0, 0, 1 );
    float3 tangent = normalize( cross( direction, up ) );
    float3 bitangent = cross( direction, tangent );
    uint width;
    uint height;
    textures2D[NonUniformResourceIndex( record.TextureID( 0 ) )].GetDimensions( width, height );
    if ( record.mBias.w != 0 && record.mBias.z > 0 ) {
        float blockers = 0;
        float blockerSum = 0;
        float search = min( record.mBias.z / distance, kPointShadowMaxSearch );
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
        float filterRadius = min( record.mBias.z * max( distance - blocker, 0 ) / max( blocker * distance, kShadowMinBlockerDepth ), kPointShadowMaxSearch );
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
            float3 ray = normalize( direction + ( tangent * x + bitangent * y ) * ( kPointShadowPcfTexels / width ) );
            sum += ShadowTexel( recordIndex, record, PointShadowFace( ray ), record.mPositionRange.xyz + ray * distance, world, normal, bias );
        }
    }
    return sum / float( kShadowPcfTapCount );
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

    float3 toLight = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ? normalize( -light.mDirection.xyz ) : normalize( light.mPosition.xyz - world );
    float bias = record.mBias.x + record.mBias.y * ( 1 - saturate( abs( dot( normal, toLight ) ) ) );
    
    if ( light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ) {
        return EvaluateDirectionalShadow( recordIndex, record, world, normal, viewDepth, screenPosition, bias );
    }

    if ( light.mActiveLightType == LIGHT_TYPE_POINT ) {
        return EvaluatePointShadow( recordIndex, record, world, normal, bias );
    }

    return ShadowPCF( recordIndex, record, 0, world, normal, bias );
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

        return camera.mShadowDebugView == kShadowDebugViewCascades ? CascadeTint( record, viewDepth ) : ShadowPathTint( camera, record, viewDepth, screenPosition );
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
    MaterialGraphInputs graphInput = GetSurfaceGraphInputsGrad( input.mTexCoord0, input.mFragmentWorldPos,
        normalize( input.mNormal ), float4( input.mVertexColor ), derivatives.mUv0Dx, derivatives.mUv0Dy,
        derivatives.mWorldDx, derivatives.mWorldDy, derivatives.mNormalDx, derivatives.mNormalDy );

    MaterialGraphBinding graphBinding = LoadMaterialGraph( material );
    if ( input.mDrawIdentity != 0 ) {
        SetSurfaceGraphPlacement( graphInput, graphBinding, parameters.mScene, input.mDrawIdentity - 1 );
    }

    MaterialGraphResult graphResult = EvaluateMaterialGraph( graphBinding, graphInput, samplerBasic );
    graphResult.mMask &= material.mGraphOutputs;
    return graphResult;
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
        height.mUv = HeightParallax( textures2D[NonUniformResourceIndex( height.mTexture )], samplerBasic, height.mUv,
            normalize( camera.mViewPosition.xyz - input.mFragmentWorldPos ), normalize( input.mNormal ), height.mDu, height.mDv,
            height.mMapping.x, height.mMapping.y, uint( height.mMapping.w ) );

        if ( heightSet == 0 ) {
            input.mTexCoord0 = height.mUv;
        }
        else {
            input.mTexCoord1 = height.mUv;
        }
    }

    return height;
}

// Coverage: false where the fragment is discarded. Opaque BLEND pixels were depth-tested with the
// opaque scene and are shaded there once; only fractional coverage belongs in the sorted blend
// pass. Opaque and surviving cutout fragments fully cover their pixel: only BLEND materials pass
// fractional opacity to the transparent pipeline.
bool EvaluateCoverage( MaterialParameters material, float opacity, bool transparentPass, out float alpha ) {
    alpha = opacity;
    if ( MaterialSurfaceDiscard( material, alpha, transparentPass ) ) {
        return false;
    }

    if ( material.mAlphaMode != AlphaModeBlend ) {
        alpha = 1.0f;
    }
    return true;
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

// The coat's own normal ( geometry_coat_normal ): its lobe and its image lighting. Without a coat
// normal map the coat follows the shading normal.
float3 EvaluateCoatNormal( FSInput input, PbrSurfaceDerivatives derivatives, MaterialParameters material,
    RasterMaterialTextures maps, OpenPbrPoint surface, float3 n, bool frontFacing, SamplerState samplerBasic ) {
    int coatNormalTexture = GetMaterialTexture( material, MaterialMapCoatNormal );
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

// The view, the reflection, and the anisotropic frame: dP/du of the first UV set turned by the
// specular rotation ( the coat turns from it by its own ).
PbrViewFrame EvaluateViewFrame( FSInput input, PbrSurfaceDerivatives derivatives, CameraInfo camera, OpenPbrPoint surface, float3 n ) {
    PbrViewFrame frame;
    frame.mView = normalize( camera.mViewPosition.xyz - input.mFragmentWorldPos );
    frame.mReflection = normalize( reflect( -frame.mView, n ) );
    frame.mTangent = float3( 1.0, 0.0, 0.0 );

    if ( surface.mSpecularAnisotropy > 0.0 || surface.mCoatAnisotropy > 0.0 ) {
        float3 bitangent;
        GetAnisotropicFrame( n, derivatives.mWorldDx, derivatives.mWorldDy, derivatives.mUv0Dx, derivatives.mUv0Dy,
            surface.mSpecularRotation, frame.mTangent, bitangent );

        // Image lighting has one prefiltered lobe: bend its normal across the stretch, as Filament does.
        // https://google.github.io/filament/Filament.html#lighting/imagebasedlights/anisotropy
        float3 across = cross( bitangent, frame.mView );
        float3 anisotropicNormal = cross( across, bitangent );
        float bend = surface.mSpecularAnisotropy * saturate( kAnisotropicBendRoughnessScale * surface.mSpecularRoughness );
        frame.mReflection = normalize( reflect( -frame.mView, normalize( lerp( n, anisotropicNormal, bend ) ) ) );
    }

    return frame;
}

// The raster looks' colours: the body's diffuse, and the interface's or the metal's F0
// ( F0 = ( ( ior - 1 ) / ( ior + 1 ) )^2 times specular_weight for the dielectric ).
PbrLobeColors EvaluateLobeColors( OpenPbrPoint surface, MaterialParameters material, bool stylized ) {
    float3 baseAlbedo = surface.mBaseColor * surface.mBaseWeight;
    float iorRatio = ( surface.mSpecularIor - 1.0 ) / ( surface.mSpecularIor + 1.0 );

    PbrLobeColors colors;
    colors.mDiffuse = baseAlbedo * ( 1.0 - surface.mMetalness ) * ( 1.0 - surface.mTransmissionWeight );
    colors.mF0 = lerp( float3( iorRatio * iorRatio ) * surface.mSpecularWeight, baseAlbedo, surface.mMetalness ) * surface.mSpecularColor;
    colors.mStylized = stylized ? LoadMaterialRaster( material ).mStylized : float4( 0.0 );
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
    PbrLobeColors colors, OpenPbrRasterSurface shading, uint shadingModel, bool stylized, float visibility ) {
    AreaSurfaceLighting area = EvaluateAreaLight( light, world, n, v, colors.mDiffuse, colors.mF0, surface.mSpecularColor, surface.mSpecularRoughness );

    if ( light.mAreaEmission.x != kInvalidTextureIndex ) {
        Texture2D source = textures2D[NonUniformResourceIndex( light.mAreaEmission.x )];
        SamplerState sourceSampler = samplers[NonUniformResourceIndex( light.mAreaEmission.y )];

        area.mDiffuse *= AreaDiffuseTexture( light, world, n, source, sourceSampler );
        area.mSpecular *= AreaSpecularTexture( light, area, surface.mSpecularRoughness, source, sourceSampler );
    }

    float3 radiance = light.mDiffuse.xyz * light.mIntensity;
    return stylized
        ? radiance * StylizedDirect( colors.mDiffuse, colors.mF0, surface.mSpecularRoughness, n, v, area.mDirection, shadingModel, colors.mStylized, visibility, area.mWeight )
        : radiance * ( area.mDiffuse + area.mSpecular ) * shading.mBxDF.mViewScale.rgb * ( 1.0 - shading.mBxDF.mFuzz.Reflected() );
}

// A directional, point or spot light: illuminance at the point, through the OpenPBR BxDF or the
// stylized look. Directional lights carry illuminance; point and spot lights fall off with
// distance and their cone ( PunctualLighting_Helpers.slang ).
float3 EvaluatePunctualLightContribution( LightInfo light, float3 world, float3 n, float3 v, OpenPbrPoint surface,
    PbrLobeColors colors, OpenPbrRasterSurface shading, OpenPbrTableBindings tables, uint shadingModel, bool stylized, float visibility ) {
    bool directional = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL;
    float3 toLight = directional ? -light.mDirection.xyz : light.mPosition.xyz - world;
    float3 l = normalize( toLight );
    float3 illuminance = light.mDiffuse.xyz * light.mIntensity * ( directional ? 1.0 : GetPunctualAttenuation( light, toLight ) );

    return stylized
        ? illuminance * StylizedDirect( colors.mDiffuse, colors.mF0, surface.mSpecularRoughness, n, v, l, shadingModel, colors.mStylized, visibility )
        : illuminance * shading.EvaluateLight( tables, l );
}

// What the media between the point and the light let through: fog volumes, and hair over this
// surface ( a scalp, a furred body ), which shadows it like a medium.
float3 EvaluateLightTransmittance( LightInfo light, float3 world, CameraInfo camera ) {
    float3 mediumTransmittance = 1.0;
    bool directional = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL;
    float3 delta = directional ? -light.mDirection.xyz : light.mPosition.xyz - world;
    float reach = directional ? kHairUnbounded : length( delta );

    if ( VolumeCount( camera.mVolumes ) != 0 ) {
        mediumTransmittance = VolumeTransmittance( camera.mVolumes, world, normalize( delta ), reach );
    }

    if ( camera.mHairGroomCount != 0 ) {
        mediumTransmittance *= HairSurfaceTransmittance( camera.mHairGrooms, camera.mHairDensity, camera.mHairGroomCount,
            world, normalize( delta ), reach );
    }
    return mediumTransmittance;
}

// Direct illumination from the pixel cluster's light list. Each light contribution is weighted
// by its shadow and participating-medium visibility. Ray-traced direct light, where enabled,
// replaces the punctual lights of OpenPBR surfaces; analytic area lights remain additive.
float3 EvaluateDirectLighting( FSInput input, CameraInfo camera, OpenPbrPoint surface, PbrLobeColors colors,
    OpenPbrRasterSurface shading, OpenPbrTableBindings tables, float3 n, float3 v, float3 receiverNormal,
    uint shadingModel, bool stylized, bool useRayLighting, bool waterRefraction ) {
    float3 lightContribution = float3( 0.0 );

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

            light = PrepareSurfaceLight( light, input.mFragmentWorldPos, camera );

            // Hybrid direct lighting replaces punctual lights only; analytic raster area lights remain additive.
            if ( useRayLighting && parameters.mRayDirect != kInvalidTextureIndex && light.mActiveLightType != LIGHT_TYPE_AREA ) {
                continue;
            }

            // The stylized looks band their light by its visibility, so they read the shadow first.
            float visibility = stylized ? LightShadow( light, input.mFragmentWorldPos, receiverNormal, -input.mFragmentViewPos.z, input.mScreenPos.xyz ) : 1.0;

            float3 contribution = light.mActiveLightType == LIGHT_TYPE_AREA
                ? EvaluateAreaLightContribution( light, input.mFragmentWorldPos, n, v, surface, colors, shading, shadingModel, stylized, visibility )
                : EvaluatePunctualLightContribution( light, input.mFragmentWorldPos, n, v, surface, colors, shading, tables, shadingModel, stylized, visibility );

            // Range, cone and surface-facing tests can eliminate the light.
            // Do not fetch its PCF taps when visibility cannot affect the result.
            if ( any( contribution != float3( 0.0 ) ) ) {
                float shadow = stylized ? 1.0 : LightShadow( light, input.mFragmentWorldPos, receiverNormal, -input.mFragmentViewPos.z, input.mScreenPos.xyz );
                lightContribution += contribution * shadow * EvaluateLightTransmittance( light, input.mFragmentWorldPos, camera );
            }
        }
    }

    if ( useRayLighting && parameters.mRayDirect != kInvalidTextureIndex ) {
        lightContribution += textures2D[parameters.mRayDirect].Load( int3( int2( input.mScreenPos.xy ), 0 ) ).rgb;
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
PbrScreenOcclusion EvaluateScreenOcclusion( FSInput input, float3 n, bool environmentLighting ) {
    PbrScreenOcclusion occlusion;
    occlusion.mOcclusion = 1.0;
    occlusion.mDiffuseNormal = n;

    if ( !environmentLighting || parameters.mSsaoTextureID == kInvalidTextureIndex ) {
        return occlusion;
    }

    uint aoTexture = parameters.mSsaoTextureID & ~kAoBentNormalBit;
    uint width;
    uint height;
    textures2D[aoTexture].GetDimensions( width, height );

    int2 pixel = clamp( int2( input.mScreenPos.xy ), int2( 0 ), int2( width, height ) - 1 );
    float4 ao = textures2D[aoTexture].Load( int3( pixel, 0 ) );
    occlusion.mOcclusion = pow( saturate( ao.r ), max( parameters.mSsaoIntensity, 0.0 ) );

    if ( ( parameters.mSsaoTextureID & kAoBentNormalBit ) != 0 && dot( ao.yzw, ao.yzw ) > kMinBentNormalLengthSquared ) {
        occlusion.mDiffuseNormal = normalize( ao.yzw );
    }
    return occlusion;
}

// Image lighting: the irradiance around the diffuse normal and the prefiltered specular, coat and
// transmission lobes, each weighted by its environment albedo. Ray-traced diffuse already includes
// visibility and sky illumination: it replaces only the enabled lobe to avoid counting environment
// light twice. The stylized looks take the irradiance on their diffuse alone.
PbrImageLighting EvaluateImageLighting( FSInput input, CameraInfo camera, OpenPbrPoint surface, OpenPbrEnvironmentWeights environment,
    PbrLobeColors colors, PbrViewFrame view, float3 n, float3 coatNormal, float3 diffuseNormal, bool stylized, bool useRayLighting ) {
    SamplerState samplerCube = samplers[parameters.mSamplerCubeID];
    TextureCube prefilteredMap = texturesCube[parameters.mPrefilterCubeRtID];
    TextureCube irradianceMap = texturesCube[parameters.mIrradianceCubeRtID];

    float maxLod = max( float( parameters.mPrefilterMipLevelsAndSkybox & kPbrPrefilterMipMask ) - 1, 0 );
    float3 irradiance = irradianceMap.SampleLevel( samplerCube, diffuseNormal, 0 ).rgb;
    float3 diffuse = irradiance * environment.mDiffuse;
    ReflectionProbeSet probes = GetPixelReflectionProbes( camera, input.mFragmentViewPos, input.mScreenPos );
    float3 specular = SampleSpecularEnvironment( prefilteredMap, samplerCube, probes, input.mFragmentWorldPos, view.mReflection,
                          surface.mSpecularRoughness, surface.mSpecularRoughness * maxLod ) * environment.mSpecular;

    if ( any( environment.mCoat > 0.0 ) ) {
        specular += SampleSpecularEnvironment( prefilteredMap, samplerCube, probes, input.mFragmentWorldPos,
                        reflect( -view.mView, coatNormal ), surface.mCoatRoughness, surface.mCoatRoughness * maxLod ) * environment.mCoat;
    }

    if ( any( environment.mTransmission > 0.0 ) ) {
        // Environment transmission is a thin-volume approximation for ordinary glass meshes. Water's
        // separate shader additionally samples scene colour.
        specular += prefilteredMap.SampleLevel( samplerCube, environment.mRefraction, surface.mSpecularRoughness * maxLod ).rgb * environment.mTransmission;
    }

    diffuse *= parameters.mScaleIblAmbient;
    specular *= parameters.mScaleIblAmbient;

    bool rayDiffuse = useRayLighting && ( parameters.mPrefilterMipLevelsAndSkybox & kPbrRayDiffuseBit ) != 0;
    bool raySpecular = useRayLighting && ( parameters.mPrefilterMipLevelsAndSkybox & kPbrRaySpecularBit ) != 0;

    PbrImageLighting lighting;
    lighting.mEnvironmentSpecular = raySpecular ? float3( 0.0 ) : specular;
    lighting.mLighting = ( rayDiffuse ? float3( 0.0 ) : diffuse ) + lighting.mEnvironmentSpecular;

    if ( stylized ) {
        lighting.mLighting = irradianceMap.SampleLevel( samplerCube, n, 0 ).rgb * colors.mDiffuse * parameters.mScaleIblAmbient;
    }
    return lighting;
}

// AO only modulates image lighting. Direct light and ray-traced indirect light do not consume it,
// so disabled image lighting needs neither AO texture read. The occlusion role applies by its
// strength: 1 + s ( texel - 1 ); the decals' occlusion multiplies either way.
float EvaluateAmbientOcclusion( MaterialParameters material, RasterMaterialTextures maps, float screenOcclusion,
    float decalOcclusion, bool environmentLighting ) {
    float ambientOcclusion = 1.0;
    if ( environmentLighting ) {
        ambientOcclusion = screenOcclusion;
        int occlusionTexture = GetMaterialTexture( material, MaterialMapOcclusion );
        if ( occlusionTexture >= 0 ) {
            ambientOcclusion *= lerp( 1.0, maps.Sample( MaterialMapOcclusion, occlusionTexture ).r, material.mOcclusionStrength );
        }
    }

    return ambientOcclusion * decalOcclusion;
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

// Alpha-one pixels of BLEND materials use the opaque pass and FogComposite.
// Only translucent fragments apply fog here, so each surface receives it once.
// Transparent surfaces need fog evaluated at their own distance because their depth may
// differ from the opaque prepass receiver used by the fullscreen fog pass.
float3 ApplyTransparentFog( float3 color, FSInput input, CameraInfo camera ) {
    FogFrameData fog = LoadBufferValue<FogFrameData>( camera.mFogFrame, 0 );
    if ( fog.mTextures.w == 0 ) {
        return color;
    }

    float4 clip = CameraClipPosition( float4( input.mFragmentWorldPos, 1.0 ), camera );
    float2 uv = float2( clip.x / clip.w * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5 );
    float3 origin;
    float3 direction;

    FogCameraRay( camera.mInverseViewProjection, camera.mViewPosition.xyz, camera.mProjection[3][3] != 0.0, uv, origin, direction );

    float3 radiance;
    float3 transmittance;

    ReadIntegratedFog( textures2D[fog.mTextures.x], textures2D[fog.mTextures.y], samplers[fog.mTextures.z], uv, length( input.mFragmentWorldPos - origin ), fog, radiance, transmittance );
    return color * transmittance + radiance;
}

// ---------------------------------------------------------------------------------------------
// Shading
// ---------------------------------------------------------------------------------------------

// Whole forward surface shading, shared by the raster pass and the visibility-buffer
// compute pass. Derivatives are explicit (SampleGrad throughout). Returns false where
// the fragment shader discards: coverage, sidedness and the water clip plane.
bool ShadePbrSurface( FSInput input, PbrSurfaceDerivatives derivatives, out FSOutput output ) {
    output = ( FSOutput )0;

    // The hot block only; the sections below are loaded where their features shade.
    MaterialParameters material = LoadMaterial( parameters.mMaterialsPtr, input.mMaterialIndex );
    ApplyMaterialUvTransform( material, input, derivatives );

    bool transparentPass = ( parameters.mPrefilterMipLevelsAndSkybox & PBR_TRANSPARENT_SURFACE_PASS ) != 0;
    bool afterDepthOfField = ( parameters.mPrefilterMipLevelsAndSkybox & PBR_AFTER_DEPTH_OF_FIELD_PASS ) != 0;
    if ( transparentPass && afterDepthOfField != MaterialDrawnAfterDepthOfField( material ) ) {
        return false;
    }

    float3 receiverNormal = EvaluateReceiverNormal( input, derivatives );
    float3 flatNormal = SurfaceFaceNormal( derivatives.mWorldDx, derivatives.mWorldDy, input.mNormal );

    bool waterRefraction = ( parameters.mPrefilterMipLevelsAndSkybox & kPbrWaterRefractionPass ) != 0;
    if ( waterRefraction && IsAboveWaterPlane( input ) ) {
        return false;
    }

    if ( MaterialBackfaceDiscard( input.mFaceFlags, input.mIsFrontFace ) ) {
        return false;
    }

    // Ray-traced lighting evaluates OpenPBR; the raster looks keep raster lights, shadows and IBL.
    uint shadingModel = GetSurfaceModel( material );
    bool stylized = SurfaceStylized( shadingModel );
    bool useRayLighting = !waterRefraction && shadingModel == SurfaceModelOpenPbr;
    bool environmentLighting = ( parameters.mPrefilterMipLevelsAndSkybox & kPbrEnvironmentLightingBit ) != 0u;

    CameraInfo camera = ( ( BufferReference<CameraInfo> )parameters.mCameraPtr )[0];
    OpenPbrTableBindings tables = camera.mOpenPbrTables;
    SamplerState samplerBasic = samplers[parameters.mSamplerBasicID];// Normal 2D samplers

    // The graph sees the UVs before parallax; every map after it sees the shifted ones.
    MaterialGraphResult graphResult = EvaluateSurfaceGraph( input, derivatives, material, samplerBasic );
    PbrHeightMapping height = EvaluateHeightMapping( input, derivatives, material, camera, samplerBasic );

    // OpenPBR's parameters: factors times texture roles and the vertex colour, the checkerboard and
    // gradient, then the graph. Coverage is decided before any lighting.
    RasterMaterialTextures maps = MakeRasterMaterialTextures( material, samplerBasic, input.mTexCoord0, input.mTexCoord1, derivatives.mUv0Dx, derivatives.mUv0Dy, derivatives.mUv1Dx, derivatives.mUv1Dy );
    OpenPbrPoint surface = ResolveRasterOpenPbr( material, maps, float4( input.mVertexColor ), input.mFragmentWorldPos, abs( derivatives.mWorldDx ) + abs( derivatives.mWorldDy ), flatNormal, graphResult );

    float alpha;
    if ( !EvaluateCoverage( material, surface.mOpacity, transparentPass, alpha ) ) {
        return false;
    }

    PbrDecals decals = MakePbrDecals( input, derivatives, material, camera, surface, receiverNormal, waterRefraction );
    EvaluateSurfaceDecals( input, camera, decals, surface );

    // Culling-camera diagnostics keep material cutouts, sidedness and transparent opacity.
    uint cullingClass = ( input.mFaceFlags & kGeometryDebugMask ) >> kGeometryDebugShift;
    if ( cullingClass != 0 ) {
        output.mColor = float4( CullingDebugTint( cullingClass ), alpha );
        return true;
    }

    if ( shadingModel == SurfaceModelUnlit ) {
        output.mColor = float4( surface.mBaseColor + surface.mEmission + decals.mSurface.mEmission, alpha );
        return true;
    }

    // The shading normal, the decals' normals over it, and the coat's.
    bool frontFacing = MaterialFrontFacing( input.mFaceFlags, input.mIsFrontFace );
    float3 n = EvaluateShadingNormal( input, derivatives, material, maps, height, graphResult, shadingModel, flatNormal, frontFacing, samplerBasic );
    n = EvaluateDecalNormals( input, camera, decals, n );
    float3 coatNormal = EvaluateCoatNormal( input, derivatives, material, maps, surface, n, frontFacing, samplerBasic );

    PbrViewFrame view = EvaluateViewFrame( input, derivatives, camera, surface, n );
    OpenPbrRasterSurface shading = MakeOpenPbrRasterSurface( tables, surface, n, view.mTangent, view.mView, coatNormal );
    PbrLobeColors colors = EvaluateLobeColors( surface, material, stylized );

    // Direct lights first, then image lighting. SSAO and material occlusion modulate the indirect
    // term rather than darkening direct illumination indiscriminately.
    float3 lightContribution = EvaluateDirectLighting( input, camera, surface, colors, shading, tables, n, view.mView, receiverNormal, shadingModel, stylized, useRayLighting, waterRefraction );

    float NdotV = clamp( dot( n, view.mView ), kMinNdotV, 1.0 );
    OpenPbrEnvironmentWeights environment = EvaluateEnvironmentWeights( shading, tables, surface, view.mView, NdotV );
    PbrScreenOcclusion screenOcclusion = EvaluateScreenOcclusion( input, n, environmentLighting );

    PbrImageLighting image = ( PbrImageLighting )0;
    if ( environmentLighting ) {
        image = EvaluateImageLighting( input, camera, surface, environment, colors, view, n, coatNormal, screenOcclusion.mDiffuseNormal, stylized, useRayLighting );
    }

    float ambientOcclusion = EvaluateAmbientOcclusion( material, maps, screenOcclusion.mOcclusion, decals.mSurface.mOcclusion, environmentLighting );
    float3 hairOcclusion = EvaluateHairOcclusion( camera, input.mFragmentWorldPos, n, environmentLighting );

    float3 color = lightContribution + image.mLighting * ambientOcclusion * hairOcclusion;
    if ( useRayLighting && parameters.mRayIndirect != kInvalidTextureIndex ) {
        color += textures2D[parameters.mRayIndirect].Load( int3( int2( input.mScreenPos.xy ), 0 ) ).rgb;
    }

    color += EvaluateEmission( input, derivatives, material, tables, surface, NdotV ) + decals.mSurface.mEmission;

    if ( camera.mShadowDebugView != kShadowDebugViewOff ) {
        // Tint the fully shaded scene so textures and shadows remain visible.
        // Multiplication preserves dark shadows without adding debug emission.
        float3 tint = ShadowDebugTint( camera, -input.mFragmentViewPos.z, input.mScreenPos.xyz );
        color *= lerp( float3( 1.0 ), tint, kShadowDebugTintWeight );
    }

    if ( transparentPass && camera.mFogFrame != 0 ) {
        color = ApplyTransparentFog( color, input, camera );
    }

#if defined( MKT_SSR_CAPTURE )
    // The material's environment-specular weight, so the reflection compositor can replace that
    // lobe without duplicating its energy. The coat and the raster looks keep their environment.
    if ( !stylized && surface.mCoatWeight <= 0.0 ) {
        output.mSurfaceResponse = float4( environment.mSpecular, surface.mSpecularRoughness );
        output.mEnvironmentSpecular = float4( image.mEnvironmentSpecular * ambientOcclusion, 1 );
    }
#endif
    output.mColor = float4( color, alpha );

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
