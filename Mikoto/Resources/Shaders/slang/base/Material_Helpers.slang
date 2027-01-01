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
#include "MaterialGraphView.slang"
#include "SurfaceCoverage_Helpers.slang"
#include "SurfaceShading_Helpers.slang"

#include "MaterialParameters.slang"
#include "../openpbr/OpenPbr_Parameters.slang"

// The material maps, aliasing the shared texture heap ( MaterialGraph_Helpers does the same ).
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) materialTextures;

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

// For pixel art, where the texture has to be read for it ( MaterialHardPixelsBit ).
float2 SnapMaterialUV( MaterialParameters material, int texture, float2 uv ) {
    bool hasHardPixels = ( material.mFlags.y & MaterialHardPixelsBit ) != 0 && texture >= 0;
    return hasHardPixels ? SnapToTexel( materialTextures[NonUniformResourceIndex( texture )], uv ) : uv;
}

float2 GetMaterialTextureUV( MaterialParameters material, uint map, float2 uv ) {
    return SnapMaterialUV( material, GetMaterialTexture( material, map ), GetTextureTransformUV( LoadMaterialTextureTransform( material, map ), uv ) );
}

float2 GetMaterialTextureGradient( MaterialParameters material, uint map, float2 gradient ) {
    return GetTextureTransformGradient( LoadMaterialTextureTransform( material, map ), gradient );
}

// A material's texture roles in raster: each role reads its own UV set through its transform, with
// that set's screen derivatives carried through the transform for mip and anisotropy selection.
struct RasterMaterialTextures : IMaterialTextures {
    MaterialParameters mMaterial;
    SamplerState mSampler;
    float2 mUv0;
    float2 mUv1;
    float2 mUv0Dx;
    float2 mUv0Dy;
    float2 mUv1Dx;
    float2 mUv1Dy;

    float4 Sample( uint map, int texture ) {
        if ( texture < 0 ) {
            return float4( 1.0 );
        }
        bool second = GetMaterialUvSet( mMaterial, map ) != 0;
        TextureTransformRows transform = LoadMaterialTextureTransform( mMaterial, map );
        return materialTextures[NonUniformResourceIndex( texture )].SampleGrad( mSampler,
            SnapMaterialUV( mMaterial, texture, GetTextureTransformUV( transform, second ? mUv1 : mUv0 ) ),
            WidenMaterialGradient( mMaterial, map, GetTextureTransformGradient( transform, second ? mUv1Dx : mUv0Dx ) ),
            WidenMaterialGradient( mMaterial, map, GetTextureTransformGradient( transform, second ? mUv1Dy : mUv0Dy ) ) );
    }

    // A role's UV ( after its transform ) and its derivatives, for passes that sample on their own.
    float2 GetUv( uint map ) {
        return GetMaterialTextureUV( mMaterial, map, GetMaterialUvSet( mMaterial, map ) != 0 ? mUv1 : mUv0 );
    }

    float2 GetUvDx( uint map ) {
        return WidenMaterialGradient( mMaterial, map, GetMaterialTextureGradient( mMaterial, map, GetMaterialUvSet( mMaterial, map ) != 0 ? mUv1Dx : mUv0Dx ) );
    }

    float2 GetUvDy( uint map ) {
        return WidenMaterialGradient( mMaterial, map, GetMaterialTextureGradient( mMaterial, map, GetMaterialUvSet( mMaterial, map ) != 0 ? mUv1Dy : mUv0Dy ) );
    }
};

/** uv0 and uv1 are the mesh's sets with the material's UV transform applied, their derivatives too. */
RasterMaterialTextures MakeRasterMaterialTextures( MaterialParameters material, SamplerState sampler, float2 uv0, float2 uv1,
    float2 uv0Dx, float2 uv0Dy, float2 uv1Dx, float2 uv1Dy ) {
    RasterMaterialTextures textures;
    textures.mMaterial = material;
    textures.mSampler = sampler;
    textures.mUv0 = uv0;
    textures.mUv1 = uv1;
    textures.mUv0Dx = uv0Dx;
    textures.mUv0Dy = uv0Dy;
    textures.mUv1Dx = uv1Dx;
    textures.mUv1Dy = uv1Dy;
    return textures;
}

/** OpenPBR's parameters at a raster sample: the record through its texture roles and the vertex
 *  colour, the checkerboard and gradient over the base colour, then the graph's outputs. */
OpenPbrPoint ResolveRasterOpenPbr( MaterialParameters material, RasterMaterialTextures textures, float4 vertexColor,
    float3 position, float3 positionFootprint, float3 faceNormal, MaterialGraphResult graph ) {
    OpenPbrPoint p = ResolveOpenPbrPoint( material, LoadMaterialLayers( material ), LoadMaterialVolume( material ), textures, vertexColor );
    if ( HasMaterialFeature( material, MaterialFeatureCheckerboard ) ) {
        MaterialSurfaceDetail detail = LoadMaterialSurfaceDetail( material );
        if ( detail.mCheckerboardColorA.w != 0.0 ) {
            p.mBaseColor *= CheckerboardColor( position, positionFootprint, faceNormal, detail.mCheckerboardColorA,
                detail.mCheckerboardColorB, detail.mCheckerboardOffset );
        }
    }
    p.mBaseColor *= GetSurfaceGradientTint( material, textures.mUv0, position );
    graph.mMask &= material.mGraphOutputs;
    ApplyOpenPbrGraph( p, graph );
    return p;
}

// What a material's emission is multiplied by to be a radiance in shader units.
float GetEmissionScale( CameraInfo camera, MaterialParameters material ) {
    return ( material.mFlags.y & MaterialEmissionFollowsExposureBit ) != 0 ? GetUnlitLight( camera ) : 1.0;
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

// The screen-space subsurface pass blurs OpenPBR's subsurface ( SubsurfaceLighting ): opaque OpenPBR
// surfaces with subsurface ( their raster section holds the kernel's settings ). Through a thin leaf light goes in one
// place, so there is nothing to blur.
bool UsesScreenSubsurface( MaterialParameters material ) {
    return GetSurfaceModel( material ) == SurfaceModelOpenPbr && HasOpenPbrFeature( material, OpenPbrFeatureSubsurface ) &&
           !HasOpenPbrFeature( material, OpenPbrFeatureThinWalled ) && HasMaterialFeature( material, MaterialFeatureRaster ) && material.mAlphaMode != AlphaModeBlend;
}

// How much of the spread light replaces the sharp one: subsurface_weight, scaled by the raster look's strength.
float GetScreenSubsurfaceWeight( MaterialParameters material ) {
    return saturate( LoadMaterialVolume( material ).mSubsurfaceColorWeight.w ) * LoadMaterialRaster( material ).mScreenSubsurface.x;
}

// Coverage passes take only the graph's opacity: it replaces geometry_opacity, texture included
// ( MaterialAlpha ).
void ApplySurfaceGraphFactors( inout MaterialParameters material, MaterialGraphResult graph ) {
    if ( ( graph.mMask & material.mGraphOutputs & GraphOpacity ) != 0 ) {
        material.mEmission.w = saturate( graph.mColorOpacity.a );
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

// Coverage is geometry_opacity times the base colour's alpha and the vertex alpha, in every pass.
int MaterialAlphaTexture( MaterialParameters material ) {
    return GetMaterialTexture( material, MaterialMapBaseColor );
}

float2 MaterialAlphaUV( MaterialParameters material, float2 uv0, float2 uv1 ) {
    float2 uv = ( GetMaterialUvSet( material, MaterialMapBaseColor ) == 0 ? uv0 : uv1 ) * material.mUvTransform.xy + material.mUvTransform.zw;
    return GetMaterialTextureUV( material, MaterialMapBaseColor, uv );
}

float MaterialAlpha( MaterialParameters material, float textureAlpha, float vertexAlpha ) {
    float factor = material.mEmission.w;
    if ( ( material.mGraphOutputs & GraphOpacity ) != 0 ) {
        return saturate( factor );
    }
    return saturate( factor * textureAlpha * vertexAlpha );
}

bool MaterialAlphaDiscard( MaterialParameters material, float alpha ) {
    return ( material.mAlphaMode == AlphaModeMask && alpha < material.mAlphaCutoff ) ||
           ( material.mAlphaMode == AlphaModeBlend && alpha <= 0.0f );
}

// Match the packed PBR pass flag in GeometryShadingModule. Keep the low bits
// available for the environment mip count within the 128-byte push constants.
static const uint PBR_TRANSPARENT_SURFACE_PASS = 1u << 28;

// With PBR_TRANSPARENT_SURFACE_PASS: the pass that draws over the picture after depth of field.
static const uint PBR_AFTER_DEPTH_OF_FIELD_PASS = 1u << 26;

// Whether the material's blended surfaces belong to that pass; the other transparent passes skip them.
bool MaterialDrawnAfterDepthOfField( MaterialParameters material ) {
    return ( material.mFlags.y & MaterialAfterDepthOfFieldBit ) != 0;
}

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
    bool translucent = IsTranslucentBlend( alpha, material.mAlphaMode == AlphaModeBlend );
    return translucent != transparentPass;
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
    if ( mesh.mVirtual.mPage != 0 ) {
        vertex.mPosition = LoadVirtualPosition( mesh.mVirtual, vertexID );
        return vertex;
    }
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

void SetVirtualAttributes( inout VertexDescription vertex, VirtualAttributes attributes ) {
    vertex.mNormal = attributes.mNormal;
    vertex.mColor = attributes.mColor;
    vertex.mUv0 = attributes.mUv0;
    vertex.mUv1 = attributes.mUv1;
}

// Read only the attributes required by geometry/depth evaluation. Avoiding the full shading
// stream reduces bandwidth in early passes.
VertexDescription PullDepthVertex( GeometryInstance mesh, uint vertexID ) {
    Pointer attributes = mesh.mAttributes;
    VertexDescription vertex = PullPositionVertex( mesh, vertexID );
    if ( mesh.mVirtual.mPage != 0 ) {
        SetVirtualAttributes( vertex, LoadVirtualAttributes( mesh.mVirtual, vertexID ) );
        return vertex;
    }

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
    if ( mesh.mVirtual.mPage != 0 ) {
        SetVirtualAttributes( vertex, LoadVirtualAttributes( mesh.mVirtual, vertexID ) );
        return vertex;
    }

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
