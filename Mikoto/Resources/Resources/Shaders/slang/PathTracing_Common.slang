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

// Shared ray-scene layouts, hit payloads and indexed-geometry loads. CPU uploads and ray stages
// must preserve these field offsets and index conventions.

#pragma once

#include "base/MaterialGraph_Helpers.slang"
#include "base/PathTracing_Constants.slang"
#include "base/TextureTransform_Helpers.slang"
#include "base/BufferReference.slang"
#include "base/PushConstants.slang"

// CPU layout: RayTracingModule::FrameConstants. Shapes live in two buffer pairs: the
// ray-traced shapes packed on the CPU (mAttributes, mIndices) and the raster arena
// (mArenaAttributes, mArenaIndices). Shapes deformed on the GPU take their positions and
// normals from mDeformed instead. Closest hit reads the exact positions each BLAS was
// built from, so the intersection is reconstructed bit for bit.
struct FrameParameters {
    float4x4 mInverseViewProjection;
    float4 mCamera;
    uint4 mFrame;// frame number, samples per frame, scattering depth, path mode
    float2 mDisplay;
    uint mOutput;
    uint mSceneIndex;
    uint4 mOptions;// Indirect history samples, shadow SPP (zero disables), hybrid flags, sample/depth cap.
    uint64_t mAttributes;
    uint64_t mIndices;
    uint64_t mData;
    uint64_t mViewEffects;
    uint mHistory;
    uint mAuxiliary;
    uint mMaterialSampler;
    uint mAtmosphereSampler;
    uint mAtmosphereTextures[3];
    uint mLightTree;// byte offset of the LightTreeHeader in mData; zero without bounded lights
    uint64_t mArenaAttributes;
    uint mOcclusionOutput;
    uint mOcclusionHistory;
    uint4 mOcclusion;// Enabled, samples, accumulated samples, cosine sampling.
    float mOcclusionMaxDistance;
    uint mSheenAlbedoLut;
    uint64_t mVolumes;
    uint64_t mDenoiser;
    uint64_t mReconstruction;
    uint64_t mArenaIndices;
    uint64_t mDeformed;// RayTracingDeform_Comp output: float4 positions, normals, previous positions
    uint64_t mTerrainSurfaces;// TerrainSurfaceData records ( RaySurfaceTerrain ), or zero
    uint64_t mEnvironmentDistribution;// the sky's importance table ( pbrt/InfiniteLights.slang ), or zero
    uint64_t mRgbToSpectrumTable;// the RGB-to-spectrum table ( pbrt/Spectrum.slang ), or zero
    uint mSpectral;// nonzero: path tracing carries sampled wavelengths instead of RGB
    uint mFramePadding;
    uint64_t mDecals;// the view's DecalFrame ( base/Decal_Helpers ), or zero
};

struct PushParameters {
    uint64_t mFrame;
};

MKT_DECLARE_PUSH_CONSTANT_BUFFER( PushParameters, Push );
// The frame record. Each use reads just the field it names, straight from the buffer, so there
// is nothing to load first and every stage ( ray generation, closest hit, miss ) can use it.
#if defined( MKT_SUPPORT_D3D12 )
#define Parameters LoadBufferValue<FrameParameters>( Push.mFrame, 0 )
#else
#define Parameters ( ( ( FrameParameters * )Push.mFrame )[0] )
#endif

// Note on shader size: Slang's direct SPIR-V output inlines every call, and so does the driver
// for whatever is left out of line, so a routine costs one copy per call site. The driver's
// compile time grows faster than the instruction count, and past a limit it refuses the pipeline
// ( NVIDIA: VK_ERROR_INITIALIZATION_FAILED ). [noinline] does not help: the driver inlines the
// call anyway, without the per-site trimming Slang would have done, so the shader ends up bigger.
// What keeps the ray generation shader small is calling its heavy routines ( EvaluateSurface,
// IntersectSurface, EvaluateBSDF, SampleBSDF, ShadowTransmittance ) from as few places as
// possible: one scattering site in the path loop ( PathTracing_Integrator.slang ) and one
// connection for every light kind ( ConnectLightSample, pbrt/Lights.slang ).

// The payload names the hit and nothing more, as vk_gltf_renderer's: ray generation rebuilds the
// position, its error bound and the geometric normal from these while it evaluates the surface
// ( EvaluateSurface ), so closest hit loads no vertices and the trace call keeps fewer live values.
// https://github.com/nvpro-samples/vk_gltf_renderer/blob/main/shaders/raytracer_interface.h.slang
[raypayload] struct Hit {
    float mDistance : read( caller ) : write( caller, closesthit, miss );
    uint mTriangle : read( caller ) : write( caller, closesthit );// global triangle id: the instance's first triangle + PrimitiveIndex()
    uint mInstance : read( caller ) : write( caller, closesthit );// TLAS instance index
    float2 mBarycentrics : read( caller ) : write( caller, closesthit );
};

// These records mirror RayTracingModule's packed scene upload.
struct SceneRecord {
    uint mMaterialCount;
    uint mLightCount;
    uint mEmitterCount;
    uint mLightOffset;
    uint mEmitterOffset;
    int mEnvironment;
    uint mFaceOffset;
    uint mHasFaces;
    uint mInstanceOffset;
    uint mInstanceCount;
    uint mDirectionalLightCount;// lights are packed directional first
    uint mPadding;
};

// One TLAS instance (RayTracingModule's WorldRayTracingData::Instance). Shapes are
// stored once in object space; this record places one copy of a shape:
//
//   world position = ObjectToWorld * p,   world normal = normalize( n * WorldToObject )
//
// A hit's global triangle id t ( the record's mTriangleOffset plus PrimitiveIndex; the TLAS
// InstanceID has only 24 bits, too few for large scenes ) reads its
// shape-local indices at mFirstIndex + 3 ( t - mTriangleOffset ). The shape's streams
// sit at the given byte offsets (float3 position and normal, float4 colour, float2 UVs
// per vertex) in the arena or in the packed shape buffers.
struct InstanceRecord {
    float4 mObjectToWorld[3];
    float4 mWorldToObject[3];
    uint mMaterial;
    uint mTriangleOffset;
    uint mFirstIndex;
    uint mFlags;
    uint mPositionOffset;
    uint mNormalOffset;
    uint mColorOffset;
    uint mUv0Offset;
    uint mUv1Offset;
    uint mHistoryVertex;// First previous-position slot: packed history, or the deformed buffer ( float4 index ).
    uint mSurface;      // Surface instances: kind << RaySurfaceKindShift | record in the kind's buffer.
    uint mDecalLayers;  // the decal layers the instance receives ( base/Decal_Helpers )
};

// InstanceRecord::mSurface; mirrors RaySurfaceKind and kRaySurfaceKindShift.
static const uint RaySurfaceKindShift = 24;
static const uint RaySurfaceRecordMask = ( 1u << RaySurfaceKindShift ) - 1u;
static const uint RaySurfaceTerrain = 0;
static const uint RaySurfaceHair = 3;

// InstanceRecord::mFlags; mirrors kRayInstanceArenaBit, kRayInstanceDeformedBit and
// kRayInstanceSurfaceBit. A deformed instance takes its positions and normals ( byte offsets
// into mDeformed, float4 each ) from the deformed buffer; an arena one reads its other streams
// from the arena. A surface ( terrain ) is deformed without the arena: indices and UVs are
// packed, and its colours come from the deformed buffer too.
static const uint InstanceArenaBit = 1u << 0;
static const uint InstanceDeformedBit = 1u << 1;
static const uint InstanceSurfaceBit = 1u << 2;

// Object-space shading vertex gathered from a shape's streams.
struct VertexRecord {
    float4 mPosition;
    float4 mNormal;
    float4 mUV;
    float4 mColor;
};

#include "base/ColorGradient_Helpers.slang"
#include "base/MaterialParameters.slang"

// The path tracer's view of a MaterialParameters record, resolved once per hit for
// the BSDF it evaluates (see GetRayMaterial). The texture-transform table, colour
// gradient and graph binding stay in GPU storage and are fetched on demand, so the
// per-hit state never carries the large UV table.
struct MaterialRecord {
    float4 mBase;
    float4 mEmission;
    float4 mValues;// Emission.w: material=0, front area=1, two-sided area=2
    int4 mMaps;
    float4 mExtra;// normal scale, two sided, pure area emitter, specular workflow
    int4 mUVSets;
    float4 mSpecular;
    float4 mUVTransform;
    uint4 mProperties;
    float4 mOptical;
    float4 mAbsorption;
    float4 mScattering;
    float4 mHeightMapping;
    int4 mHeightInfo;
    float4 mCheckerboardColorA;
    float4 mCheckerboardColorB;
    float4 mCheckerboardOffset;

    // KHR_materials_sheen
    float4 mSheenColorRoughness;
    int4 mSheenTextureInfo;
    uint4 mSheenOptions;

    // KHR_materials_specular: linear RGB/strength; texture indices/UVs; enabled.
    float4 mSpecularColorStrength;
    int4 mSpecularTextureInfo;
    uint4 mSpecularOptions;

    // KHR_materials_iridescence
    float4 mIridescence;
    int4 mIridescenceTextureInfo;

    // Clear coat weight and roughness ( MaterialParameters::mSurfaceShading.xy ).
    float4 mCoat;

    // OpenPBR lobes: EON diffuse roughness, anisotropy, rotation ( turns ), coat darkening; the
    // coat's transmittance tint and IOR ( MaterialParameters::mLobeShading, mCoatTint ).
    float4 mLobes;
    float4 mCoatTint;
};

// MaterialRecord::mProperties.w: tables the hit must fetch from the stored record.
static const uint RayMaterialGradientBit = 1u << 0;
static const uint RayMaterialGraphBit = 1u << 1;
// The decal channels the material refuses, as in MaterialParameters ( MaterialDecalRefusedShift ).
static const uint RayMaterialDecalRefusedShift = 8;

struct LightRecord {
    // Spot.xy: spot cone cosines; Spot.z: emitting sphere radius or solar half-angle (radians).
    float4 mPositionType;
    float4 mDirectionRadius;
    float4 mColorIntensity;// Color, and intensity in shader units as LightInfo.mIntensity ( LightUnits.hh ).
    float4 mSpot;
};

// Emissive triangle, sorted by global triangle id. mArea is in world space; mBitTrail is its
// path through the light tree ( pbrt/LightSampler.slang ).
struct EmitterRecord {
    uint mTriangle;
    float mArea;
    uint mInstance;
    uint mBitTrail;
    uint4 mPadding;
};

SceneRecord GetSceneData() {
    return LoadBufferValue<SceneRecord>( Parameters.mData, 0 );
}

InstanceRecord LoadInstanceRecord( uint instance ) {
    uint offset = GetSceneData().mInstanceOffset;
    return LoadBufferValue<InstanceRecord>( Parameters.mData, offset + instance * sizeof( InstanceRecord ) );
}

float3x4 GetObjectToWorld( InstanceRecord instance ) {
    return float3x4( instance.mObjectToWorld[0], instance.mObjectToWorld[1], instance.mObjectToWorld[2] );
}

float3x4 GetWorldToObject( InstanceRecord instance ) {
    return float3x4( instance.mWorldToObject[0], instance.mWorldToObject[1], instance.mWorldToObject[2] );
}

bool IsArenaInstance( InstanceRecord instance ) {
    return ( instance.mFlags & InstanceArenaBit ) != 0;
}

bool IsDeformedInstance( InstanceRecord instance ) {
    return ( instance.mFlags & InstanceDeformedBit ) != 0;
}

bool IsSurfaceInstance( InstanceRecord instance ) {
    return ( instance.mFlags & InstanceSurfaceBit ) != 0;
}

uint GetSurfaceKind( InstanceRecord instance ) {
    return instance.mSurface >> RaySurfaceKindShift;
}

uint GetSurfaceRecord( InstanceRecord instance ) {
    return instance.mSurface & RaySurfaceRecordMask;
}

// A surface keeps a per-vertex scalar in its positions' w: the normalised height for terrain.
float LoadSurfaceScalar( InstanceRecord instance, uint vertex ) {
    return LoadBufferValue<float4>( Parameters.mDeformed + instance.mPositionOffset, vertex * sizeof( float4 ) ).w;
}

uint64_t GetInstanceAttributes( InstanceRecord instance ) {
    return IsArenaInstance( instance ) ? Parameters.mArenaAttributes : Parameters.mAttributes;
}

// Shape-local vertex indices of a global triangle id.
uint3 LoadInstanceTriangle( InstanceRecord instance, uint triangle ) {
    uint64_t indices = IsArenaInstance( instance ) ? Parameters.mArenaIndices : Parameters.mIndices;
    uint first = instance.mFirstIndex + 3 * ( triangle - instance.mTriangleOffset );

    return LoadBufferValue<uint3>( indices, first * sizeof( uint ) );
}

// Object-space position, exactly as the BLAS was built from it.
float3 LoadInstancePosition( InstanceRecord instance, uint vertex ) {
    if ( IsDeformedInstance( instance ) ) {
        return LoadBufferValue<float4>( Parameters.mDeformed + instance.mPositionOffset, vertex * sizeof( float4 ) ).xyz;
    }

    return LoadBufferFloat3( GetInstanceAttributes( instance ) + instance.mPositionOffset, vertex * sizeof( float3 ) );
}

float3 LoadInstanceNormal( InstanceRecord instance, uint vertex ) {
    if ( IsDeformedInstance( instance ) ) {
        return LoadBufferValue<float4>( Parameters.mDeformed + instance.mNormalOffset, vertex * sizeof( float4 ) ).xyz;
    }

    return LoadBufferFloat3( GetInstanceAttributes( instance ) + instance.mNormalOffset, vertex * sizeof( float3 ) );
}

VertexRecord LoadInstanceVertex( InstanceRecord instance, uint vertex ) {
    uint64_t attributes = GetInstanceAttributes( instance );

    VertexRecord record;
    record.mPosition = float4( LoadInstancePosition( instance, vertex ), 0.0 );
    record.mNormal = float4( LoadInstanceNormal( instance, vertex ), 0.0 );
    record.mColor = IsSurfaceInstance( instance ) ?
        LoadBufferValue<float4>( Parameters.mDeformed + instance.mColorOffset, vertex * sizeof( float4 ) ) :
        LoadBufferValue<float4>( attributes + instance.mColorOffset, vertex * sizeof( float4 ) );
    record.mUV = float4( LoadBufferValue<float2>( attributes + instance.mUv0Offset, vertex * sizeof( float2 ) ),
        LoadBufferValue<float2>( attributes + instance.mUv1Offset, vertex * sizeof( float2 ) ) );

    return record;
}

// PBRT's error-bounded spawn points adapted to hardware traversal using NVIDIA's
// reconstruction and transform bounds. With object-space vertices a, b, c and
// barycentrics (u, v):
//
//   p_object = a + u (b - a) + v (c - a)
//   p_world  = M p_object, translation added last so its rounding stays out of the sums
//   n_world  = normalize( cross( b - a, c - a ) * M^-1 )
//
// The inverse transpose keeps the authored outward side outward even when M mirrors,
// so shapes keep their winding and need no per-instance index swap.
//
// The returned error bounds |p_world - exact| per axis. c1 is calibrated for NVIDIA RTX hardware.
// https://pbr-book.org/4ed/Shapes/Managing_Rounding_Error
// https://developer.nvidia.com/blog/solving-self-intersection-artifacts-in-directx-raytracing/
void ReconstructHit( float3 a, float3 b, float3 c, float2 barycentrics,
    float3x4 objectToWorld, float3x4 worldToObject,
    out float3 position, out float3 error, out float3 normal ) {
    precise float3 edge1 = b - a;
    precise float3 edge2 = c - a;
    precise float3 objectPosition = a + mad( barycentrics.x, edge1, barycentrics.y * edge2 );

    precise float3 worldPosition;
    for ( uint axis = 0; axis < 3; ++axis ) {
        worldPosition[axis] = objectToWorld[axis][3] +
                              mad( objectToWorld[axis][0], objectPosition.x,
                                  mad( objectToWorld[axis][1], objectPosition.y, objectToWorld[axis][2] * objectPosition.z ) );
    }

    const float c0 = 5.9604644775390625e-8;
    const float c1 = 1.7881397695873602e-7;
    const float c2 = 1.1920931797249068e-7;

    float3 extents = abs( edge1 ) + abs( edge2 ) + abs( abs( edge1 ) - abs( edge2 ) );
    float extent = max( extents.x, max( extents.y, extents.z ) );
    float3 objectError = c0 * abs( a ) + c1 * extent;
    float3 translation = float3( objectToWorld[0][3], objectToWorld[1][3], objectToWorld[2][3] );
    float3 worldError = c1 * mul( abs( ( float3x3 )objectToWorld ), abs( objectPosition ) ) + c2 * abs( translation );
    objectError += c2 * mul( abs( worldToObject ), float4( abs( worldPosition ), 1.0 ) );

    position = worldPosition;
    error = worldError + mul( abs( ( float3x3 )objectToWorld ), objectError );

    float3 transformedNormal = mul( cross( edge1, edge2 ), ( float3x3 )worldToObject );
    normal = normalize( transformedNormal );
}

// Last frame's world position of a hit, for NRD/DLSS motion. The history buffer
// (RayTracingModule::CapturePositionHistory) holds
//
//   [ object-to-world rows, 3 float4 per instance ][ object-space position per packed vertex ]
//
// so the previous position is M_previous * ( u a + v b + w c ) with this frame's
// triangle indices: an instance that moved reprojects through its old transform.
// GPU-deformed shapes keep their previous positions beside the current ones in mDeformed.
// Static arena shapes never deform, so their current positions stand in for the previous ones.
float3 GetPreviousHitPosition( uint64_t history, uint instance, uint triangle, float2 barycentrics ) {
    InstanceRecord record = LoadInstanceRecord( instance );
    uint3 indices = LoadInstanceTriangle( record, triangle );
    float3 weights = float3( 1.0 - barycentrics.x - barycentrics.y, barycentrics );

    uint64_t rows = history + instance * 3 * sizeof( float4 );
    uint64_t positions = history + ( GetSceneData().mInstanceCount * 3 + record.mHistoryVertex ) * sizeof( float4 );

    float3 local;
    if ( IsDeformedInstance( record ) ) {
        uint64_t previous = Parameters.mDeformed + record.mHistoryVertex * sizeof( float4 );
        local = LoadBufferValue<float4>( previous, indices.x * sizeof( float4 ) ).xyz * weights.x +
                LoadBufferValue<float4>( previous, indices.y * sizeof( float4 ) ).xyz * weights.y +
                LoadBufferValue<float4>( previous, indices.z * sizeof( float4 ) ).xyz * weights.z;
    }
    else if ( IsArenaInstance( record ) ) {
        local = LoadInstancePosition( record, indices.x ) * weights.x +
                LoadInstancePosition( record, indices.y ) * weights.y +
                LoadInstancePosition( record, indices.z ) * weights.z;
    }
    else {
        local = LoadBufferValue<float4>( positions, indices.x * sizeof( float4 ) ).xyz * weights.x +
                LoadBufferValue<float4>( positions, indices.y * sizeof( float4 ) ).xyz * weights.y +
                LoadBufferValue<float4>( positions, indices.z * sizeof( float4 ) ).xyz * weights.z;
    }

    float3x4 objectToWorld = float3x4( LoadBufferValue<float4>( rows, 0 ),
        LoadBufferValue<float4>( rows, sizeof( float4 ) ),
        LoadBufferValue<float4>( rows, 2 * sizeof( float4 ) ) );

    return mul( objectToWorld, float4( local, 1.0 ) );
}

uint64_t GetMaterialRecordAddress( uint index ) {
    return Parameters.mData + sizeof( SceneRecord ) + index * sizeof( PackedMaterial );
}

// Resolves the shared record for path tracing. The workflow selects the BSDF inputs:
//
//   metallic-roughness:   base = baseColor,  (metallic, roughness)  = factors,      map = MR
//   specular-glossiness:  base = diffuse,    (0, 1 - glossiness),    F0 = specular, map = SG
//
// Conductors and unlit surfaces always take the metallic-roughness inputs. Emission is
// factor * strength; area emitters carry their radiance there with strength 1.
MaterialRecord GetRayMaterial( uint64_t record ) {
    // The path tracer reads every section of the stored record ( PackedMaterial ).
    MaterialParameters source = LoadBufferValue<MaterialParameters>( record, 0 );
    source.mRecordAddress = record;
    MaterialLobes lobes = LoadMaterialLobes( source );
    MaterialSheen sheen = LoadMaterialSheen( source );
    MaterialSpecular specular = LoadMaterialSpecular( source );
    MaterialIridescence film = LoadMaterialIridescence( source );
    MaterialVolume volume = LoadMaterialVolume( source );
    MaterialSurfaceDetail detail = LoadMaterialSurfaceDetail( source );

    uint model = source.mOpticalProperties.x;
    uint flags = source.mOpticalProperties.w;
    bool isSpecularWorkflow = source.mWorkflow == PBR_WORKFLOW_SPECULAR_GLOSSINESS && model != MATERIAL_CONDUCTOR && model != MATERIAL_UNLIT;

    float emitterSides = ( flags & MaterialAreaEmitterBit ) == 0 ? 0.0 : ( flags & MaterialTwoSidedEmissionBit ) != 0 ? 2.0 : 1.0;
    uint tables = ( HasMaterialFeature( source, MaterialFeatureColorGradient ) ? RayMaterialGradientBit : 0u ) |
                  ( HasMaterialFeature( source, MaterialFeatureGraph ) ? RayMaterialGraphBit : 0u ) |
                  ( ( ( flags >> MaterialDecalRefusedShift ) & MaterialDecalRefusedMask ) << RayMaterialDecalRefusedShift );

    MaterialRecord material;
    material.mBase = isSpecularWorkflow ? source.mDiffuseFactor : source.mBaseColorFactor;
    material.mEmission = float4( source.mEmissiveFactor.rgb * source.mEmissiveStrength, emitterSides );
    material.mValues = float4( isSpecularWorkflow ? 0.0 : source.mMetallicFactor,
        isSpecularWorkflow ? 1.0 - source.mSpecularFactor.w : source.mRoughnessFactor,
        source.mAlphaMask, source.mAlphaMaskCutoff );

    material.mMaps = int4( isSpecularWorkflow ? source.mDiffuseIndex : source.mAlbedoIndex,
        isSpecularWorkflow ? source.mSpecularGlossinessIndex : source.mMetallicRoughnessIndex,
        source.mEmissiveIndex, source.mNormalIndex );
    material.mUVSets = int4( source.mBaseColorTextureSet,
        isSpecularWorkflow ? source.mSpecularGlossinessSet : source.mMetallicRoughnessTextureSet,
        source.mEmissiveTextureSet, source.mNormalTextureSet );
    material.mExtra = float4( source.mNormalScale,
        ( flags & MaterialDoubleSidedBit ) != 0 ? 1.0 : 0.0,
        ( flags & MaterialPureEmitterBit ) != 0 ? 1.0 : 0.0,
        isSpecularWorkflow ? 1.0 : 0.0 );

    material.mSpecular = source.mSpecularFactor;
    material.mUVTransform = source.mUvTransform;
    material.mProperties = uint4( model, source.mOpticalProperties.y, source.mOpticalProperties.z, tables );
    material.mOptical = volume.mOptical;
    material.mAbsorption = volume.mAbsorption;
    material.mScattering = volume.mScattering;

    material.mHeightMapping = detail.mHeightMapping;
    material.mHeightInfo = int4( source.mHeightIndex, int( source.mHeightUVSet ), 0, 0 );
    material.mCheckerboardColorA = detail.mCheckerboardColorA;
    material.mCheckerboardColorB = detail.mCheckerboardColorB;
    material.mCheckerboardOffset = detail.mCheckerboardOffset;

    material.mSheenColorRoughness = sheen.mSheenColorRoughness;
    material.mSheenTextureInfo = sheen.mSheenTextureInfo;
    material.mSheenOptions = sheen.mSheenOptions;
    material.mSpecularColorStrength = specular.mSpecularColorStrength;
    material.mSpecularTextureInfo = specular.mSpecularTextureInfo;
    material.mSpecularOptions = specular.mSpecularOptions;
    material.mIridescence = film.mIridescence;
    material.mIridescenceTextureInfo = film.mIridescenceTextureInfo;
    material.mCoat = float4( source.mSurfaceShading.xy, 0.0, 0.0 );
    material.mLobes = lobes.mLobeShading;
    material.mCoatTint = lobes.mCoatTint;

    return material;
}

MaterialRecord LoadMaterialRecord( uint index ) {
    return GetRayMaterial( GetMaterialRecordAddress( index ) );
}

MaterialGraphBinding GetRayMaterialGraph( uint index ) {
    return LoadBufferValue<MaterialGraphBinding>( GetMaterialRecordAddress( index ), GetMaterialGraphOffset() );
}

ColorGradientSettings GetRayColorGradient( uint index ) {
    return LoadBufferValue<ColorGradientSettings>( GetMaterialRecordAddress( index ), GetMaterialGradientOffset() );
}

// Fetch two rows directly from the stored record. Dynamic map selection then changes
// a buffer address, not an index into a large per-invocation array.
TextureTransformRows GetMaterialTextureTransform( uint index, uint map ) {
    uint offset = GetMaterialTransformOffset() + map * sizeof( TextureTransformRows );
    return LoadBufferValue<TextureTransformRows>( GetMaterialRecordAddress( index ), offset );
}

// PBRT offsets outside the position's uncertainty interval, then rounds outward.
// https://pbr-book.org/4ed/Shapes/Managing_Rounding_Error
float NextFloat( float value, bool shouldRoundUp ) {
    if ( isinf( value ) && ( shouldRoundUp == ( value > 0.0 ) ) ) {
        return value;
    }
    if ( value == 0.0 ) {
        return asfloat( shouldRoundUp ? 1u : 0x80000001u );
    }

    uint bits = asuint( value );
    return asfloat( shouldRoundUp == ( value > 0.0 ) ? bits + 1u : bits - 1u );
}

float3 OffsetRayOrigin( float3 position, float3 error, float3 normal, float3 direction ) {
    float3 offset = dot( abs( normal ), error ) * normal;
    if ( dot( direction, normal ) < 0.0 ) {
        offset = -offset;
    }

    float3 origin = position + offset;
    for ( uint axis = 0; axis < 3; ++axis ) {
        if ( offset[axis] != 0.0 ) {
            origin[axis] = NextFloat( origin[axis], offset[axis] > 0.0 );
        }
    }
    return origin;
}
