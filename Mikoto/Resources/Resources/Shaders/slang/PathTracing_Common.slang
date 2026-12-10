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

// CPU layout: RayTracingModule::FrameConstants. Sharing it also lets closest hit
// reconstruct the intersection from the exact positions used to build the BLAS.
struct FrameParameters {
    float4x4 mInverseViewProjection;
    float4 mCamera;
    uint4 mFrame;// frame number, samples per frame, scattering depth, path mode
    float2 mDisplay;
    uint mOutput;
    uint mSceneIndex;
    uint4 mOptions;// Indirect history samples, shadow SPP (zero disables), hybrid flags, sample/depth cap.
    uint64_t mVertices;
    uint64_t mIndices;
    uint64_t mData;
    uint64_t mViewEffects;
    uint mHistory;
    uint mAuxiliary;
    uint mMaterialSampler;
    uint mAtmosphereSampler;
    uint mAtmosphereTextures[3];
    uint mLightDistribution;
    uint64_t mBuildPositions;
    uint mOcclusionOutput;
    uint mOcclusionHistory;
    uint4 mOcclusion;// Enabled, samples, accumulated samples, cosine sampling.
    float mOcclusionMaxDistance;
    uint mSheenAlbedoLut;
    uint64_t mVolumes;
    uint64_t mDenoiser;
    uint64_t mReconstruction;
};

struct PushParameters {
    uint64_t mFrame;
};

MKT_DECLARE_PUSH_CONSTANT_BUFFER( PushParameters, Push );
#define Parameters LoadBufferValue<FrameParameters>( Push.mFrame, 0 )

[raypayload] struct Hit {
    float mDistance : read( caller ) : write( caller, closesthit, miss );
    uint mTriangle : read( caller ) : write( caller, closesthit );
    float2 mBarycentrics : read( caller ) : write( caller, closesthit );
    float3 mPosition : read( caller ) : write( closesthit );
    float3 mPositionError : read( caller ) : write( closesthit );
    float3 mGeometricNormal : read( caller ) : write( closesthit );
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
};

struct VertexRecord {
    float4 mPosition;
    float4 mNormal;
    float4 mUV;
    float4 mColor;
};

// Shading reads only this fixed-size prefix. The UV table remains in GPU
// storage but must never be copied into the per-hit transport/material state.
#include "base/ColorGradient_Helpers.slang"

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

    // KHR_materials_sheen; matches raytracing::Material.
    float4 mSheenColorRoughness;
    int4 mSheenTextureInfo;
    uint4 mSheenOptions;

    // KHR_materials_specular: linear RGB/strength; texture indices/UVs; enabled.
    float4 mSpecularColorStrength;
    int4 mSpecularTextureInfo;
    uint4 mSpecularOptions;

    // KHR_materials_iridescence; part of the fixed per-hit material prefix.
    float4 mIridescence;
    int4 mIridescenceTextureInfo;
};

// Match kRayMaterialGradientBit / kRayMaterialGraphBit on the CPU.
static const uint RayMaterialGradientBit = 1u << 0;
static const uint RayMaterialGraphBit = 1u << 1;

// Complete CPU upload layout (raytracing::Material), used for stride only.
// Keeping the array out of MaterialRecord prevents dynamic UV lookups from
// materializing and repeatedly copying the entire local UV table in raygen.
struct MaterialStorageRecord {
    MaterialRecord mMaterial;
    float4 mTextureTransforms[MaterialTextureTransformRowCount];
    ColorGradientSettings mColorGradient;
    MaterialGraphBinding mGraph;
};

struct LightRecord {
    // Spot.xy: spot cone cosines; Spot.z: emitting sphere radius or solar half-angle (radians).
    float4 mPositionType;
    float4 mDirectionRadius;
    float4 mColorIntensity;
    float4 mSpot;
};

struct EmitterRecord {
    uint mTriangle;
    float mCDF;
    float mArea;
    float mProbability;
};

// Triangle indices and BLAS build positions are packed as three 32-bit values.
// Derive byte offsets from their types so raygen and closest hit agree.
uint3 LoadTriangleIndices( uint triangle ) {
    return LoadBufferValue<uint3>( Parameters.mIndices, triangle * sizeof( uint3 ) );
}

float3 LoadBuildPosition( uint vertex ) {
    return asfloat( LoadBufferValue<uint3>( Parameters.mBuildPositions, vertex * sizeof( uint3 ) ) );
}

uint64_t GetMaterialRecordAddress( uint index ) {
    return Parameters.mData + sizeof( SceneRecord ) + index * sizeof( MaterialStorageRecord );
}

MaterialRecord LoadMaterialRecord( uint index ) {
    return LoadBufferValue<MaterialRecord>( GetMaterialRecordAddress( index ), 0 );
}

MaterialGraphBinding GetRayMaterialGraph( uint index ) {
    uint offset = sizeof( MaterialRecord ) + MaterialTextureTransformRowCount * sizeof( float4 ) + sizeof( ColorGradientSettings );
    return LoadBufferValue<MaterialGraphBinding>( GetMaterialRecordAddress( index ), offset );
}

ColorGradientSettings GetRayColorGradient( uint index ) {
    uint offset = sizeof( MaterialRecord ) + MaterialTextureTransformRowCount * sizeof( float4 );
    return LoadBufferValue<ColorGradientSettings>( GetMaterialRecordAddress( index ), offset );
}

TextureTransformRows GetMaterialTextureTransform( uint index, uint map ) {
    // Fetch two rows directly from the uploaded record. Dynamic selection now
    // changes a buffer address, not an index into a large per-invocation array.
    // sizeof(MaterialRecord) is the offset of the table in MaterialStorageRecord;
    // the complete storage stride still includes every authored map transform.
    uint offset = sizeof( MaterialRecord ) + map * sizeof( TextureTransformRows );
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
