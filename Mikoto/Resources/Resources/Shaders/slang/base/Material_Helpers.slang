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
#include "SurfaceShading_Helpers.slang"

#include "MaterialParameters.slang"

static const float MIN_ROUGHNESS = 0.04;

// Surface gradients tint albedo only. Coverage stays with authored material/
// texture alpha, preserving identical depth, shadow, picking and shaded coverage.
float3 GetSurfaceGradientTint( MaterialParameters material, float2 uv, float3 world ) {
    if ( !HasMaterialFeature( material, MaterialFeatureColorGradient ) ) {
        return 1.0;
    }
    ColorGradientSettings gradient = LoadMaterialColorGradient( material );
    float coordinate = GetColorGradientCoordinate( gradient, uv, world, 0.0, 0.0, 0.0, 0.0 );
    return lerp( float3( 1.0 ), EvaluateColorGradient( gradient, coordinate ).rgb, gradient.mRange.z );
}

float2 GetMaterialTextureUV( MaterialParameters material, uint map, float2 uv ) {
    return GetTextureTransformUV( LoadMaterialTextureTransform( material, map ), uv );
}

float2 GetMaterialTextureGradient( MaterialParameters material, uint map, float2 gradient ) {
    return GetTextureTransformGradient( LoadMaterialTextureTransform( material, map ), gradient );
}

uint GetMaterialBaseMap( MaterialParameters material ) {
    return material.mWorkflow == PBR_WORKFLOW_SPECULAR_GLOSSINESS ? MaterialMapDiffuse : MaterialMapBaseColor;
}

bool GetMaterialTextureTransformsEqual( MaterialParameters material, uint first, uint second ) {
    if ( !HasMaterialFeature( material, MaterialFeatureTextureTransforms ) ) {
        return true;
    }
    TextureTransformRows a = LoadMaterialTextureTransform( material, first );
    TextureTransformRows b = LoadMaterialTextureTransform( material, second );
    return all( a.mRow0 == b.mRow0 ) && all( a.mRow1 == b.mRow1 );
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

// The drawn instance ( GeometryInstance ) and its loaders.
#include "Geometry_Helpers.slang"

// ============================================================================
// Helpers
// ============================================================================º
float4 SRGBtoLINEAR( float4 srgbIn ) {
    float3 linOut = pow( srgbIn.xyz, float3( 2.2 ) );
    return float4( linOut, srgbIn.a );
}

// Match GeometryInstance::mFaceFlags. Mirroring reverses raster winding but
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
    if ( ( material.mGraphOutputs & GraphEmissionColor ) != 0 ) {
        material.mEmissiveIndex = INVALID_TEXTURE_INDEX;
    }

    // Layer weights replace the lobe's own weight in the lane its model reads: the
    // clear coat's weight and the dielectric's transmission share mSurfaceShading with other
    // models ( MeshMaterialInfo's PackRasterShading ). Sheen and thin film live in sections
    // loaded later, which take their weights there ( ApplySheenGraphWeight,
    // ApplyIridescenceGraphWeight ).
    uint model = uint( material.mSubsurface.z );
    if ( ( graph.mMask & GraphCoatWeight ) != 0 && model == SURFACE_CLEAR_COAT ) {
        material.mSurfaceShading.x = saturate( graph.mLayers.x );
    }
    if ( ( graph.mMask & GraphTransmission ) != 0 && model == SURFACE_DIELECTRIC ) {
        material.mSurfaceShading.y = saturate( graph.mLayers.z );
    }
}

// The graph's sheen weight scales the sheen colour.
void ApplySheenGraphWeight( inout MaterialSheen sheen, MaterialGraphResult graph ) {
    if ( ( graph.mMask & GraphSheenWeight ) != 0 ) {
        sheen.mSheenColorRoughness.rgb *= saturate( graph.mLayers.y );
    }
}

// The graph's thin-film weight replaces the iridescence factor.
void ApplyIridescenceGraphWeight( inout MaterialIridescence film, MaterialGraphResult graph ) {
    if ( ( graph.mMask & GraphThinFilmWeight ) != 0 ) {
        film.mIridescence.x = saturate( graph.mLayers.w );
    }
}

// Object-space graph inputs read the instance's placement, loaded only for graphs that use them.
void SetSurfaceGraphPlacement( inout MaterialGraphInputs input, MaterialGraphBinding graph, uint64_t scene, uint slot ) {
    if ( MaterialGraphReadsObjectSpace( graph ) ) {
        SetMaterialGraphObjectToWorld( input, LoadGeometryTransform( LoadGeometryScene( scene ), slot ) );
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

// GetSurfaceGraphInputs with explicit normal derivatives, for passes that have
// no helper lanes (the visibility-buffer resolve runs in compute).
MaterialGraphInputs GetSurfaceGraphInputsGrad( float2 uv, float3 position, float3 normal, float4 color,
    float2 uvDx, float2 uvDy, float3 positionDx, float3 positionDy, float3 normalDx, float3 normalDy ) {
    MaterialGraphInputs input = GetMaterialGraphInputs( uv, position, normal, color );
    input.mNormalDx = normalDx;
    input.mNormalDy = normalDy;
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
    if ( ( material.mGraphOutputs & GraphOpacity ) != 0 ) {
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

// GeometryInstance carries the arena base and stream offsets of its mesh: attribute reads
// depend only on the instance and mesh records.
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

VertexDescription PullPositionVertex( GeometryInstance mesh, uint vertexID ) {
    Pointer attributes = mesh.mAttributes;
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
VertexDescription PullDepthVertex( GeometryInstance mesh, uint vertexID ) {
    Pointer attributes = mesh.mAttributes;
    VertexDescription vertex = PullPositionVertex( mesh, vertexID );

    // Keep alpha cutouts identical to shading, without fetching any normals.
    vertex.mUv0 = ( ( BufferReference<float2> )( attributes + mesh.mUv0Offset ) )[vertexID];
    vertex.mUv1 = ( ( BufferReference<float2> )( attributes + mesh.mUv1Offset ) )[vertexID];
    vertex.mColor.a = ( ( BufferReference<float> )( attributes + mesh.mColorOffset ) )[vertexID * 4 + 3];

    return vertex;
}

// Load only the shading attributes at their direct arena offsets. Position and
// normal cache overrides still share the same mesh-local hardware vertex index.
VertexDescription PullShadingVertex( GeometryInstance mesh, uint vertexID ) {
    Pointer attributes = mesh.mAttributes;
    VertexDescription vertex = PullPositionVertex( mesh, vertexID );
    vertex.mNormal = mesh.mSkinnedNormals != 0 ? 
        ( ( BufferReference<float4> )mesh.mSkinnedNormals )[vertexID].xyz : 
        PullFloat3( ( attributes + mesh.mNormalOffset ), vertexID );

    vertex.mColor = ( ( BufferReference<float4> )( attributes + mesh.mColorOffset ) )[vertexID];
    vertex.mUv0 = ( ( BufferReference<float2> )( attributes + mesh.mUv0Offset ) )[vertexID];
    vertex.mUv1 = ( ( BufferReference<float2> )( attributes + mesh.mUv1Offset ) )[vertexID];

    return vertex;
}

static const uint MaterialGraphCoverageAttributesBit = 1u << 4;

VertexDescription PullCoverageVertex( GeometryInstance mesh, uint vertexID ) {
    // Keep ordinary depth/shadow bandwidth unchanged. Only graphs whose opacity
    // reads normals, tangents or vertex RGB need the complete attribute streams.
    if ( ( mesh.mFaceFlags & MaterialGraphCoverageAttributesBit ) != 0 ) {
        return PullShadingVertex( mesh, vertexID );
    }
    return PullDepthVertex( mesh, vertexID );
}
