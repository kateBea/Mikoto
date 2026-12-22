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

// MRT capture for the diffuse -> horizontal -> vertical -> composite pipeline.
// https://bentobaux.github.io/posts/separable-subsurface-scattering-in-unity-6/
// Further ref: https://github.com/KhronosGroup/glTF-Sample-Viewer/blob/glTF-WebGL-PBR/shaders/pbr-frag.glsl
// https://github.com/KhronosGroup/glTF-Sample-Viewer.git (branch glTF-WebGL-PBR)

// Evaluate surface illumination while separating the diffuse contribution that will be
// spatially scattered. Shadow visibility and material evaluation agree with the regular forward
// surface path.

#pragma once

#include "base/PunctualLighting_Helpers.slang"
#include "base/AreaLighting_Helpers.slang"
#include "base/Atmosphere_Helpers.slang"
#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/Clouds_Shadow.slang"
#include "base/ClusteringLights_Helpers.slang"
#include "base/Lighting_Helpers.slang"
#include "base/Material_Helpers.slang"
#include "base/Math_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "base/ShadowMap_Helpers.slang"
#include "base/SurfaceShading_Helpers.slang"
#include "base/Tonemap_Helpers.slang"
#include "openpbr/OpenPbr_Raster.slang"

// The AO index may carry the bent-normal bit ( 1 << 30, see PBR_Shading_Frag.slang ).
static const uint kAoTextureIndexMask = ~( 1u << 30 );

// The backlight wraps this far past the terminator: saturate( ( w - n.l ) / ( 1 + w ) ).
static const float kBacklightWrap = 0.3;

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

// The specular environment along @p ray at @p position: the reflection probes' share, the sky the rest.
float3 SampleSpecularEnvironment( TextureCube sky, SamplerState sampler, ReflectionProbeSet probes, float3 position, float3 ray, float roughness, float skyLod ) {
    SubsurfaceProbeCubes cubes = { sampler };
    float remaining;
    float3 local = EvaluateReflectionProbes( cubes, probes, position, ray, roughness, remaining );

    return remaining > kReflectionProbeMinWeight ? local + remaining * sky.SampleLevel( sampler, ray, skyLod ).rgb : local;
}

MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );

#include "base/ReflectionProbe_Helpers.slang"
#include "base/Video_Helpers.slang"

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

// Average nearby depth comparisons instead of filtering raw depth. The filter stays tied to
// receiver geometry so map bias and sloping surfaces use compatible depths.
// The fixed PCF neighborhood contains nine depth comparisons (3x3).
static const uint kSubsurfacePcfTapCount = 9;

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
    float sum = 0;
    for ( int y = -kShadowPcfRadius; y <= kShadowPcfRadius; ++y ) {
        for ( int x = -kShadowPcfRadius; x <= kShadowPcfRadius; ++x ) {
            sum += CompareShadowTexel( record, viewProjection, texture, int2( width, height ), pixel + int2( x, y ),
                ndc, world, normal, bias );
        }
    }
    return sum / float( kSubsurfacePcfTapCount );
}

// Select the directional cascade or local-light face and evaluate visibility. Cached
// directional visibility is valid only when its camera-depth receiver matches the shaded
// fragment.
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
        float contact = record.TextureID( kDirectionalReceiverSlot ) == 0xffffffffu ? 1 :
            GrassContactVisibility( textures2D[NonUniformResourceIndex( record.TextureID( kDirectionalReceiverSlot ) )], screenPosition, false );
        // Tardif's filtered visibility applies only to the camera-depth receiver.
        // Transparent layers and uncovered MSAA samples retain per-surface shadow comparisons.
        // https://alextardif.com/shadowmapping.html
        if ( record.TextureID( kDirectionalVisibilitySlot ) != 0xffffffffu && record.TextureID( kDirectionalReceiverSlot ) != 0xffffffffu ) {
            int2 pixel = int2( screenPosition.xy );
            float depth = textures2D[NonUniformResourceIndex( record.TextureID( kDirectionalReceiverSlot ) )].Load( int3( pixel, 0 ) ).r;
            if ( abs( depth - screenPosition.z ) <= 2e-6 ) {
                return min( contact, textures2D[NonUniformResourceIndex( record.TextureID( kDirectionalVisibilitySlot ) )].Load( int3( pixel, 0 ) ).r );
            }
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
        float sum = 0;
        // Re-select the face for every filter ray, including across cube seams.
        for ( int y = -kShadowPcfRadius; y <= kShadowPcfRadius; ++y ) {
            for ( int x = -kShadowPcfRadius; x <= kShadowPcfRadius; ++x ) {
                float3 ray = normalize( direction + ( tangent * x + bitangent * y ) * ( 2.0 / width ) );
                sum += ShadowTexel( recordIndex, record, PointShadowFace( ray ),
                    record.mPositionRange.xyz + ray * distance, world, normal, bias );
            }
        }
        return sum / float( kSubsurfacePcfTapCount );
    }
    return ShadowPCF( recordIndex, record, 0, world, normal, bias );
}

// Artist-authored thickness transmission, independently implemented from:
// https://bentobaux.github.io/posts/separable-subsurface-scattering-in-unity-6/#bonus-adding-transmission
// https://github.com/bentoBAUX/Separable-Subsurface-Scattering-in-Unity-6
// Attenuation is precomputed from near/far profiles on material edits ( MaterialRaster's
// mScreenTransmission ). This optional backlight approximation deliberately does not estimate
// shadow thickness. weight: GetScreenSubsurfaceWeight.
float3 SubsurfaceTransmission( LightInfo light, float3 transmission, float3 weight, float3 albedo, float3 world, float3 normal ) {
    if ( !any( transmission > 0 ) ) {
        return float3( 0 );
    }
    float3 vector = light.mPosition.xyz - world;
    float distance = length( vector );
    float3 l = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ? normalize( -light.mDirection.xyz ) : vector / max( distance, 1e-6 );
    float back = saturate( ( kBacklightWrap - dot( l, normal ) ) / ( 1.0 + kBacklightWrap ) );
    float3 radiance = light.mDiffuse.rgb;
    if ( light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ) {
        radiance *= light.mIntensity;
    }
    else if ( light.mActiveLightType == LIGHT_TYPE_POINT || light.mActiveLightType == LIGHT_TYPE_SPOT ) {
        radiance *= light.mIntensity * GetPunctualAttenuation( light, vector );
    }
    else if ( light.mActiveLightType == LIGHT_TYPE_AREA ) {
        // Reuse the back-facing shape integral for the existing artist-thickness approximation.
        radiance *= light.mIntensity * SampleAreaLight( light, world, -normal, l, 1.0 ).mIrradiance;
        if ( light.mAreaEmission.x != 0xffffffffu ) {
            radiance *= AreaDiffuseTexture( light, world, -normal,
                textures2D[NonUniformResourceIndex( light.mAreaEmission.x )], samplers[NonUniformResourceIndex( light.mAreaEmission.y )] );
        }
        back = 1.0;
    }
    return albedo * radiance * transmission * back * weight;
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
    if ( !UsesScreenSubsurface( material ) || raster.mScreenSubsurface.x <= 0.0 || raster.mScreenSubsurface.y <= 0.0 ||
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
    float3 transmission = raster.mScreenTransmission.rgb;
    float3 subsurfaceWeight = GetScreenSubsurfaceWeight( material );
    float3 diffuseAlbedo = surface.mBaseColor * surface.mBaseWeight * ( 1.0 - surface.mMetalness );
    float iorRatio = ( surface.mSpecularIor - 1.0 ) / ( surface.mSpecularIor + 1.0 );
    float3 areaF0 = lerp( float3( iorRatio * iorRatio ) * surface.mSpecularWeight, surface.mBaseColor * surface.mBaseWeight, surface.mMetalness ) *
                    surface.mSpecularColor;
    float3 cover = shading.mBxDF.mViewScale.rgb * ( 1.0 - shading.mBxDF.mFuzz.Reflected() );

    // Accumulate direct illumination only from the pixel cluster light list.
    float3 lightContribution = float3( 0.0 );
    float3 sharpSpecular = float3( 0.0 );

    BufferReference<Cluster> clusterBuffer = ( BufferReference<Cluster> )parameters.mClusterPtr;
    BufferReference<LightInfo> lightCullingBuffer = ( BufferReference<LightInfo> )parameters.mLightsPtr;

    float3 gridSize = float3( parameters.mGridSize1.xy, parameters.mGridSizeZ );

    uint clusterIndex = ComputeTileIndex( input.mFragmentViewPos, gridSize, camera.mPlanes.xy, input.mScreenPos,
        camera.mScreenDimensions.xy );

    if ( clusterIndex < parameters.mClusterBufferSize ) {
        ClusterHeader cluster = LoadClusterHeader( clusterBuffer.address, clusterIndex );
        ClusterLightIterator lights = GetClusterLightIterator( clusterBuffer.address, clusterIndex, cluster, parameters.mActiveLightCount );
        uint lightIndex;
        while ( GetNextClusterLight( lights, lightIndex ) ) {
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

            lightContribution += SubsurfaceTransmission( light, transmission, subsurfaceWeight, diffuseAlbedo, input.mFragmentWorldPos, n );

            // Range, cone and surface-facing tests can eliminate the light.
            // Do not fetch its PCF taps when visibility cannot affect the result.
            if ( any( contribution != float3( 0.0 ) ) || any( lightSpecular != float3( 0.0 ) ) ) {
                float shadow = LightShadow( light, input.mFragmentWorldPos, receiverNormal, -input.mFragmentViewPos.z, input.mScreenPos.xyz );
                lightContribution += contribution * shadow;
                sharpSpecular += lightSpecular * shadow;
            }
        }
    }

    if ( useRayLighting && parameters.mRayDirect != 0xffffffffu ) {
        lightContribution += textures2D[parameters.mRayDirect].Load( int3( int2( input.mScreenPos.xy ), 0 ) ).rgb;
    }

    // Image lighting stays sharp, as in the forward pass ( GetOpenPbrEnvironmentWeights ).
    float NdotV = clamp( dot( n, v ), 0.001, 1.0 );
    float3 iblLighting = float3( 0.0 );
    bool environmentLighting = ( parameters.mPrefilterMipLevelsAndSkybox & 0x80000000u ) != 0u;

    if ( environmentLighting ) {
        float maxLod = max( float( parameters.mPrefilterMipLevelsAndSkybox & 0x07ffffffu ) - 1, 0 );
        float2 integratedBrdf = brdfLUT.SampleLevel( samplerCube, float2( NdotV, 1 - surface.mSpecularRoughness ), 0 ).rg;
        OpenPbrEnvironmentWeights environment = GetOpenPbrEnvironmentWeights( shading, tables, integratedBrdf, v );
        float3 diffuse = irradianceMap.SampleLevel( samplerCube, n, 0 ).rgb * environment.mDiffuse;
        ReflectionProbeSet probes = GetPixelReflectionProbes( camera, input.mFragmentViewPos, input.mScreenPos );
        float3 specular = SampleSpecularEnvironment( prefilteredMap, samplerCube, probes, input.mFragmentWorldPos, reflection,
                              surface.mSpecularRoughness, surface.mSpecularRoughness * maxLod ) * environment.mSpecular;
        if ( any( environment.mCoat > 0.0 ) ) {
            specular += SampleSpecularEnvironment( prefilteredMap, samplerCube, probes, input.mFragmentWorldPos, reflection,
                            surface.mCoatRoughness, surface.mCoatRoughness * maxLod ) * environment.mCoat;
        }
        bool rayDiffuse = useRayLighting && ( parameters.mPrefilterMipLevelsAndSkybox & 0x40000000u ) != 0;
        bool raySpecular = useRayLighting && ( parameters.mPrefilterMipLevelsAndSkybox & 0x20000000u ) != 0;
        iblLighting = ( ( rayDiffuse ? float3( 0.0 ) : diffuse ) + ( raySpecular ? float3( 0.0 ) : specular ) ) * parameters.mScaleIblAmbient;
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

    // Emission, with a video screen's pixel grid and viewing angle ( Video_Helpers ).
    bool emissionUv0 = GetMaterialUvSet( material, MaterialMapEmission ) == 0;
    float3 emission = ApplyVideoDisplay( material, emissionUv0 ? input.mTexCoord0 : input.mTexCoord1,
        emissionUv0 ? uv0Dx : uv1Dx, emissionUv0 ? uv0Dy : uv1Dy, NdotV, GetOpenPbrViewedEmission( tables, surface, NdotV ) );

    // Explicit identity covers unlit/shadowed pixels too; luminance is not a mask.
    output.mColor = float4( lightContribution, float( input.mMaterialIndex + 1u ) );
    output.mSpecular = float4( sharpSpecular, 0 );
    output.mAmbient = float4( iblLighting * ambientOcclusion + emission, 0 );
    output.mIdentityDepth = float4( -input.mFragmentViewPos.z, 0, 0, float( input.mDrawIdentity ) );
    return output;
}
