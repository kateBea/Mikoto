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

// CPU-mirrored material/geometry records and shared vertex pulling. Coverage helpers centralize
// sidedness and alpha tests so picking, depth, shadows and color agree on visible surfaces.

#pragma once

#include "TextureTransform_Helpers.slang"
#include "Checkerboard_Helpers.slang"
#include "Memory_Helpers.slang"
#include "MaterialGraph_Helpers.slang"
#include "SurfaceCoverage_Helpers.slang"

// ============================================================================
// Constants
// ============================================================================
static const int PBR_WORKFLOW_METALLIC_ROUGHNESS = 0;
static const int PBR_WORKFLOW_SPECULAR_GLOSSINESS = 1;
static const int PBR_WORKFLOW_UNLIT = 2;

static const int PBR_ALPHA_OPAQUE = 0;
static const int PBR_ALPHA_MASK = 1;
static const int PBR_ALPHA_BLEND = 2;

static const int INVALID_UV_SET = -1;
static const int INVALID_TEXTURE_INDEX = -1;

static const float MIN_ROUGHNESS = 0.04;

// ============================================================================
// Structs
// ============================================================================
#include "ColorGradient_Helpers.slang"

struct MaterialParameters {
    float4 mBaseColorFactor;
    float4 mEmissiveFactor;
    float4 mDiffuseFactor;
    float4 mSpecularFactor; // RGB specular factor, W glossiness factor.

    float mMetallicFactor;
    float mRoughnessFactor;
    float mAlphaMask;
    float mAlphaMaskCutoff;
    float mEmissiveStrength;

    int mBaseColorTextureSet;
    int mMetallicRoughnessTextureSet;
    int mSpecularGlossinessSet;
    int mNormalTextureSet;
    int mOcclusionTextureSet;
    int mEmissiveTextureSet;

    int mAlbedoIndex;
    int mDiffuseIndex;
    int mNormalIndex;
    int mMetallicIndex;
    int mRoughnessIndex;
    int mAoIndex;
    int mEmissiveIndex;
    int mMetallicRoughnessIndex;
    int mSpecularGlossinessIndex;

    int mIsBloomy;

    int mWorkflow;

    int mPadding[2];
    float4 mSubsurface;            // Screen-space scatter scale, weight, shading model, cell bands.
    float4 mSurfaceShading;        // Coat weight/roughness, toon threshold/softness. Subsurface.w holds cell bands.
    float4 mSubsurfaceColorOpacity;// Per-channel scattering weight and suppression; not coverage.
    
    int mClearCoatNormalIndex;
    int mClearCoatNormalTextureSet;
    float mClearCoatNormalScale;
    
    float mNormalScale;
    float4 mSubsurfaceTransmission;// Precomputed near/far attenuation RGB.
    float4 mUvTransform;

    float4 mHeightMapping;// Scale, midlevel, mode, maximum POM steps
    int mHeightIndex;
    uint mHeightUVSet;
    uint2 mHeightPadding;
    
    float4 mCheckerboardColorA;
    float4 mCheckerboardColorB;
    float4 mCheckerboardOffset;

    // KHR_materials_sheen; matches MeshMaterialInfo.
    float4 mSheenColorRoughness;
    int4 mSheenTextureInfo;
    uint4 mSheenOptions;
    
    // KHR_materials_specular: linear RGB/strength; texture indices/UVs; enabled.
    float4 mSpecularColorStrength;
    int4 mSpecularTextureInfo;
    uint4 mSpecularOptions;
    
    // KHR_materials_iridescence: synchronized with the corresponding CPU record.
    float4 mIridescence;
    int4 mIridescenceTextureInfo;

    // KHR_texture_transform: two affine UV rows per MapType.
    float4 mTextureTransforms[MaterialTextureTransformRowCount];
    ColorGradientSettings mColorGradient;
    MaterialGraphBinding mGraph;
};

// Surface gradients tint albedo only. Coverage stays with authored material/
// texture alpha, preserving identical depth, shadow, picking and shaded coverage.
float3 GetSurfaceGradientTint( MaterialParameters material, float2 uv, float3 world ) {
    if ( material.mColorGradient.mOptions.x == 0 ) {
        return 1.0;
    }
    float coordinate = GetColorGradientCoordinate( material.mColorGradient, uv, world, 0.0, 0.0, 0.0, 0.0 );
    return lerp( float3( 1.0 ), EvaluateColorGradient( material.mColorGradient, coordinate ).rgb, material.mColorGradient.mRange.z );
}

float2 GetMaterialTextureUV( MaterialParameters material, uint map, float2 uv ) {
    return GetTextureTransformUV( material.mTextureTransforms, map, uv );
}

float2 GetMaterialTextureGradient( MaterialParameters material, uint map, float2 gradient ) {
    return GetTextureTransformGradient( material.mTextureTransforms, map, gradient );
}

uint GetMaterialBaseMap( MaterialParameters material ) {
    return material.mWorkflow == PBR_WORKFLOW_SPECULAR_GLOSSINESS ? MaterialMapDiffuse : MaterialMapBaseColor;
}

bool GetMaterialTextureTransformsEqual( MaterialParameters material, uint first, uint second ) {
    uint a = first * MaterialTextureRowsPerMap;
    uint b = second * MaterialTextureRowsPerMap;
    return all( material.mTextureTransforms[a] == material.mTextureTransforms[b] ) &&
        all( material.mTextureTransforms[a + 1] == material.mTextureTransforms[b + 1] );
}

struct MeshParameters {
    float4x4 mTransform;

    // For vertex pulling, this tells the offset into the  array of vertices
    uint mVertexOffset;
    uint mIndexOffset;

    int mAnimatorID;// MatricesIndex
    int mHasArmature;
};

struct VertexDescription {
    float3 mPosition;
    float mPad0;
    float3 mNormal;
    float mPad1;

    float4 mColor;

    float2 mUv0;
    float2 mUv1;

    // Matches the imported uint4 stream; interpreting these bits as float indices
    // would select the wrong bone even though both vector types occupy 16 bytes.
    uint4 mJoints0;
    float4 mWeights0;

    uint4 mJoints1;
    float4 mWeights1;
};

// Persistent GPU instance record.
struct MeshGeometryInfo {
    float4x4 mTransform;

    // Index into the buffer
    // of list of skinning matrices
    int mSkinningMatricesID;
    int mHasArmature;

    // Direct byte offset into the shared growable arena. The pass supplies its
    // current base address, so storage growth does not invalidate this record.
    uint mPositionOffset;

    // TODO: add a list of shadow casters. This will be an index into the array of shadow casters
    // buffer to know from which lights this entity needs shadows casted from, ofc there will be a limit you cannot
    // just slap a unlimited amount of shadow casters

    uint mObjectID;

    uint mIsHighlighted;
    uint mAlphaMode;
    uint mFaceFlags;
    uint mMaterialIndex;
    uint64_t mSkinnedPositions;
    uint64_t mSkinnedNormals;
    float4 mFoliageMotion;
    float4 mFoliageWind;
    float4 mFoliageShape;
    uint mNormalOffset;
    uint mColorOffset;
    uint mUv0Offset;
    uint mUv1Offset;
    uint mJoints0Offset;
    uint mWeights0Offset;
    uint mJoints1Offset;
    uint mWeights1Offset;
};

// Preparation resolves persistent slots and merges draw flags once per instance.
// firstInstance still indexes the same draw-instance order, including sorted
// transparent commands and independently culled shadow/highlight command lists.
// The address points directly to records; there is no per-vertex view/map lookup.
MeshGeometryInfo LoadMeshGeometry( Pointer address, uint drawInstance ) {
    return LoadBufferValue<MeshGeometryInfo>( address, drawInstance * sizeof( MeshGeometryInfo ) );
}

// ============================================================================
// Helpers
// ============================================================================º
float4 SRGBtoLINEAR( float4 srgbIn ) {
    float3 linOut = pow( srgbIn.xyz, float3( 2.2 ) );
    return float4( linOut, srgbIn.a );
}

// Match MeshGeometryInfo::mFaceFlags. Mirroring reverses raster winding but
// must not change which side the material considers its outward-facing side.
bool MaterialFrontFacing( uint faceFlags, bool rasterFrontFacing ) {
    return rasterFrontFacing != ( ( faceFlags & 2u ) != 0 );
}

// Raster culling remains disabled for mixed-material indirect batches. Reject
// single-sided backfaces consistently before any pass writes color or depth.
bool MaterialBackfaceDiscard( uint faceFlags, bool rasterFrontFacing ) {
    return ( faceFlags & 1u ) == 0 && !MaterialFrontFacing( faceFlags, rasterFrontFacing );
}

// Opacity stays linear and uses the same texture, UV set, factor, and vertex alpha
// in the depth, selection, and color passes.

// Graph results replace authored factors. A connected socket owns the whole
// property, including its texture lookup; do not multiply its value a second time.
void ApplySurfaceGraphFactors( inout MaterialParameters material, MaterialGraphResult graph ) {
    if ( ( graph.mMask & GraphColor ) != 0 ) {
        material.mBaseColorFactor.rgb = graph.mColorOpacity.rgb;
        material.mDiffuseFactor.rgb = graph.mColorOpacity.rgb;
    }
    if ( ( graph.mMask & GraphOpacity ) != 0 ) {
        material.mBaseColorFactor.a = saturate( graph.mColorOpacity.a );
        material.mDiffuseFactor.a = material.mBaseColorFactor.a;
    }
    if ( ( graph.mMask & GraphMetallic ) != 0 ) {
        material.mMetallicFactor = saturate( graph.mSurface.x );
    }
    if ( ( graph.mMask & GraphRoughness ) != 0 ) {
        material.mRoughnessFactor = saturate( graph.mSurface.y );
    }
    if ( ( graph.mMask & GraphEmissionStrength ) != 0 ) {
        material.mEmissiveStrength = max( graph.mSurface.z, 0 );
    }
    if ( ( graph.mMask & GraphEmissionColor ) != 0 ) {
        material.mEmissiveFactor.rgb = graph.mEmission.rgb;
    }
    if ( ( material.mGraph.mConnectedMask & GraphEmissionColor ) != 0 ) {
        material.mEmissiveIndex = INVALID_TEXTURE_INDEX;
    }
}

MaterialGraphInputs GetSurfaceGraphInputs( float2 uv, float3 position, float3 normal, float4 color,
    float2 uvDx, float2 uvDy, float3 positionDx, float3 positionDy ) {
    MaterialGraphInputs input = GetMaterialGraphInputs( uv, position, normal, color );
    input.mNormalDx = ddx( normal );
    input.mNormalDy = ddy( normal );
    input.mUvDx = uvDx;
    input.mUvDy = uvDy;
    input.mPositionDx = positionDx;
    input.mPositionDy = positionDy;
    SetMaterialGraphTangentFrame( input, uvDx, uvDy, positionDx, positionDy );
    return input;
}

int MaterialAlphaTexture( MaterialParameters material ) {
    return material.mWorkflow == PBR_WORKFLOW_SPECULAR_GLOSSINESS ? material.mDiffuseIndex : material.mAlbedoIndex;
}

float2 MaterialAlphaUV( MaterialParameters material, float2 uv0, float2 uv1 ) {
    float2 uv = ( material.mBaseColorTextureSet == 0 ? uv0 : uv1 ) * material.mUvTransform.xy + material.mUvTransform.zw;
    return GetMaterialTextureUV( material, GetMaterialBaseMap( material ), uv );
}

// Combine material alpha factors, the selected UV set and the texture sample. Centralizing this
// query keeps depth/shadow coverage compatible with shaded surfaces.
float MaterialAlpha( MaterialParameters material, float textureAlpha, float vertexAlpha ) {
    float factor = material.mWorkflow == PBR_WORKFLOW_SPECULAR_GLOSSINESS ? material.mDiffuseFactor.a
                                                                         : material.mBaseColorFactor.a;
    if ( ( material.mGraph.mConnectedMask & GraphOpacity ) != 0 ) {
        return saturate( factor );
    }
    return saturate( factor * textureAlpha * vertexAlpha );
}

bool MaterialAlphaDiscard( MaterialParameters material, float alpha ) {
    return ( material.mAlphaMask == PBR_ALPHA_MASK && alpha < material.mAlphaMaskCutoff ) ||
           ( material.mAlphaMask == PBR_ALPHA_BLEND && alpha <= 0.0f );
}

// Match the packed PBR pass flag in GeometryShadingModule. Keep the low bits
// available for the environment mip count within the 128-byte push constants.
static const uint PBR_TRANSPARENT_SURFACE_PASS = 1u << 28;

// Decide whether this fragment belongs to the current opaque/transparent surface pass. Blend
// classification and alpha cutoff are applied before expensive lighting.
bool MaterialSurfaceDiscard( MaterialParameters material, float alpha, bool transparentPass ) {
    if ( MaterialAlphaDiscard( material, alpha ) ) {
        return true;
    }
    // BLEND describes a material, not every pixel it produces. Its alpha-one
    // pixels must occlude through depth, independently of mesh-centre sorting.
    // Interpolated vertex alpha and filtered texture alpha can round just below
    // one, even for fully opaque source data (e.g. Bistro's BLEND materials).
    // An exact comparison lets depth and color disagree, producing pinholes.
    // Share the same tiny rounding band in both passes; it is far smaller than
    // one 8/16-bit texture-alpha step. Fractional glass remains translucent.
    bool translucent = IsTranslucentBlend( alpha, material.mAlphaMask == PBR_ALPHA_BLEND );
    return translucent != transparentPass;
}

// Gets metallic factor from specular glossiness workflow inputs
float ConvertMetallic( float3 diffuse, float3 specular, float maxSpecular ) {
    float perceivedDiffuse =
        sqrt( 0.299 * diffuse.r * diffuse.r + 0.587 * diffuse.g * diffuse.g + 0.114 * diffuse.b * diffuse.b );
    float perceivedSpecular =
        sqrt( 0.299 * specular.r * specular.r + 0.587 * specular.g * specular.g + 0.114 * specular.b * specular.b );
    if ( perceivedSpecular < MIN_ROUGHNESS ) {
        return 0.0;
    }
    float a = MIN_ROUGHNESS;
    float b = perceivedDiffuse * ( 1.0 - maxSpecular ) / ( 1.0 - MIN_ROUGHNESS ) + perceivedSpecular -
              2.0 * MIN_ROUGHNESS;
    float c = MIN_ROUGHNESS - perceivedSpecular;
    float D = max( b * b - 4.0 * a * c, 0.0 );
    return clamp( ( -b + sqrt( D ) ) / ( 2.0 * a ), 0.0, 1.0 );
}

// Inverse square attenuation for point lights (more expensive)
float SphereLightAttenuation( float distance, float radius ) {
    float d2 = distance * distance;
    float r2 = radius * radius;

    return ( 2.0 / r2 ) * ( 1.0 - ( distance / sqrt( d2 + r2 ) ) );
}

// MeshGeometryInfo carries stream offsets directly. Attribute reads now depend
// only on the instance record, with no allocation-table read between them.
// Read a tightly packed float3 stream using the mesh-local index supplied by
// the indexed draw. Position and shading streams use the same resolved index.
float3 PullFloat3( uint64_t address, uint vertexID ) {
    // Keep the CPU stream's 12-byte stride explicit, then load the vector as a
    // single typed value. Indexing a std430 float3 array would imply 16-byte
    // stride; byte-offset addressing keeps packed positions/normals unchanged.
    // The memory helper preserves this vector load on both backends without
    // requiring float4 padding or an extra read beyond the stream's last XYZ.
    return LoadBufferFloat3( address, vertexID * sizeof( float3 ) );
}

VertexDescription PullPositionVertex( MeshGeometryInfo mesh, Pointer attributes, uint vertexID ) {
    VertexDescription vertex = ( VertexDescription )0;
    if ( mesh.mSkinnedPositions != 0 ) {
        float4 position = ( ( BufferReference<float4> )mesh.mSkinnedPositions )[vertexID];
        vertex.mPosition = position.xyz;
        vertex.mPad0 = position.w;
        return vertex;
    }
    vertex.mPosition = PullFloat3( ( attributes + mesh.mPositionOffset ), vertexID );
    // Static meshes omit joint streams; zero joint offset selects the static path.
    if ( mesh.mSkinningMatricesID > 0 && mesh.mJoints0Offset != 0 ) {
        vertex.mJoints0 = ( ( BufferReference<uint4> )( attributes + mesh.mJoints0Offset ) )[vertexID];
        vertex.mWeights0 = ( ( BufferReference<float4> )( attributes + mesh.mWeights0Offset ) )[vertexID];
        vertex.mJoints1 = ( ( BufferReference<uint4> )( attributes + mesh.mJoints1Offset ) )[vertexID];
        vertex.mWeights1 = ( ( BufferReference<float4> )( attributes + mesh.mWeights1Offset ) )[vertexID];
    }
    return vertex;
}

// Read only the attributes required by geometry/depth evaluation. Avoiding the full shading
// stream reduces bandwidth in early passes.
VertexDescription PullDepthVertex( MeshGeometryInfo mesh, Pointer attributes, uint vertexID ) {
    VertexDescription vertex = PullPositionVertex( mesh, attributes, vertexID );

    // Keep alpha cutouts identical to shading, without fetching any normals.
    vertex.mUv0 = ( ( BufferReference<float2> )( attributes + mesh.mUv0Offset ) )[vertexID];
    vertex.mUv1 = ( ( BufferReference<float2> )( attributes + mesh.mUv1Offset ) )[vertexID];
    vertex.mColor.a = ( ( BufferReference<float> )( attributes + mesh.mColorOffset ) )[vertexID * 4 + 3];

    return vertex;
}

// Load only the shading attributes at their direct arena offsets. Position and
// normal cache overrides still share the same mesh-local hardware vertex index.
VertexDescription PullShadingVertex( MeshGeometryInfo mesh, Pointer attributes, uint vertexID ) {
    VertexDescription vertex = PullPositionVertex( mesh, attributes, vertexID );
    vertex.mNormal = mesh.mSkinnedNormals != 0 ? 
        ( ( BufferReference<float4> )mesh.mSkinnedNormals )[vertexID].xyz : 
        PullFloat3( ( attributes + mesh.mNormalOffset ), vertexID );

    vertex.mColor = ( ( BufferReference<float4> )( attributes + mesh.mColorOffset ) )[vertexID];
    vertex.mUv0 = ( ( BufferReference<float2> )( attributes + mesh.mUv0Offset ) )[vertexID];
    vertex.mUv1 = ( ( BufferReference<float2> )( attributes + mesh.mUv1Offset ) )[vertexID];

    return vertex;
}

static const uint MaterialGraphCoverageAttributesBit = 1u << 4;

VertexDescription PullCoverageVertex( MeshGeometryInfo mesh, Pointer attributes, uint vertexID ) {
    // Keep ordinary depth/shadow bandwidth unchanged. Only graphs whose opacity
    // reads normals, tangents or vertex RGB need the complete attribute streams.
    if ( ( mesh.mFaceFlags & MaterialGraphCoverageAttributesBit ) != 0 ) {
        return PullShadingVertex( mesh, attributes, vertexID );
    }
    return PullDepthVertex( mesh, attributes, vertexID );
}
