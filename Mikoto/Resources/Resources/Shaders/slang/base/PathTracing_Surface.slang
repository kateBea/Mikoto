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

// Hit surfaces: rebuild the glTF material at a triangle hit (attributes,
// textures with ray-cone footprints, normal mapping, shading model) and filter
// hardware intersections for visibility and shadows (alpha coverage, ray-origin
// offsets against self-intersection).

#pragma once

#include "Iridescence_Helpers.slang"
#include "SheenLayer_Helpers.slang"
#include "Specular_Helpers.slang"

#include "Checkerboard_Helpers.slang"
#include "TerrainMaterial_Helpers.slang"
#include "../pbrt/RayDifferentials.slang"
#include "Decal_Helpers.slang"

// Authoring clamp: alpha_min = 0.025^2 in the opaque GGX BSDF.
static const float kMinPerceptualRoughness = 0.025;

// Floors for footprint projection at grazing angles and on degenerate triangles / UVs.
static const float kMinTriangleDoubleArea = 1e-12;
static const float kMinUvDeterminant = 1e-10;
static const float kMinShadingVectorLengthSquared = 1e-12;
static const float kAlphaOpaqueTolerance = 1e-6;
static const float kDeterministicAlphaThreshold = 0.5;

// IEC 61966-2-1 sRGB decoding (piecewise, not a pure gamma):
//   c <= 0.04045:  c / 12.92
//   otherwise:     ( ( c + 0.055 ) / 1.055 )^2.4
float3 SrgbToLinear( float3 value ) {
    return select( value <= 0.04045, value / 12.92, pow( ( value + 0.055 ) / 1.055, 2.4 ) );
}

float4 SampleMaterialTexture( int index, float2 uv, float2 dx = float2( 0 ), float2 dy = float2( 0 ) ) {
    if ( index < 0 ) {
        return float4( 1.0 );
    }

    // Ray stages have no implicit raster derivatives. Supply the projected
    // footprint explicitly so both mip selection and anisotropy can operate.
    return GetMaterialTexture( uint( index ) ).SampleGrad( GetMaterialSampler(), uv, dx, dy );
}

float2 GetMaterialTexCoord( float4 uv, int set ) {
    return set == 0 ? uv.xy : uv.zw;
}

float4 GetMaterialMap( uint materialIndex, int texture, uint map, int set, float4 uv, float4 dx, float4 dy ) {
    // Untextured surfaces are common (including the transmission dragons).
    // Return the neutral texel before touching their unused UV transform rows.
    if ( texture < 0 ) {
        return float4( 1.0 );
    }
    TextureTransformRows transform = GetMaterialTextureTransform( materialIndex, map );
    return SampleMaterialTexture( texture, GetTextureTransformUV( transform, GetMaterialTexCoord( uv, set ) ),
        GetTextureTransformGradient( transform, GetMaterialTexCoord( dx, set ) ),
        GetTextureTransformGradient( transform, GetMaterialTexCoord( dy, set ) ) );
}

// Object-space vertex moved into world space by its instance:
//
//   p_world = M p,   n_world = normalize( n M^-1 )   (row vector, i.e. the inverse transpose)
VertexRecord TransformVertex( VertexRecord vertex, float3x4 objectToWorld, float3x4 worldToObject ) {
    vertex.mPosition.xyz = mul( objectToWorld, float4( vertex.mPosition.xyz, 1.0 ) );

    float3 normal = mul( vertex.mNormal.xyz, ( float3x3 )worldToObject );
    vertex.mNormal.xyz = dot( normal, normal ) > kMinShadingVectorLengthSquared ? normalize( normal ) : normal;

    return vertex;
}

// The pixel's footprint at a hit ( pbrt/RayDifferentials.slang, PBRT v4 10.1 ): the pixel's ray
// differentials turned towards the hit and intersected with its tangent plane. Progressive path
// tracing integrates the pixel over its whole sample budget, so the footprint shrinks with it;
// the denoised and hybrid modes take this frame's samples.
void GetWorldFootprint( float3 position, float3 geometricNormal, float3 toEye, out float3 worldDx, out float3 worldDy ) {
    uint2 pixel = DispatchRaysIndex().xy;
    RayDifferential camera;
    GenerateCameraRay( pixel, kPixelCenter, camera.mOrigin, camera.mDirection );
    GenerateCameraRay( pixel, kPixelCenter + float2( 1.0, 0.0 ), camera.mOriginX, camera.mDirectionX );
    GenerateCameraRay( pixel, kPixelCenter + float2( 0.0, 1.0 ), camera.mOriginY, camera.mDirectionY );

    bool isProgressive = Parameters.mFrame.w != 0;
    float scale = GetFootprintScale( isProgressive ? Parameters.mOptions.w : Parameters.mFrame.y );
    ApproximateDpDxy( camera, position, geometricNormal, scale, worldDx, worldDy );
}

// A world footprint in a triangle's texture coordinates, through the edges' reciprocal basis:
//
//   r1 = ( e2 x n ) / |e1 x e2|,   r2 = ( n x e1 ) / |e1 x e2|,   n along e1 x e2
//   du = ( uv_b - uv_a ) ( r1 . dp ) + ( uv_c - uv_a ) ( r2 . dp )
void GetUvFootprint( float3 edge1, float3 edge2, float3 faceNormal, float4 uvEdge1, float4 uvEdge2,
    float3 worldDx, float3 worldDy, out float4 uvDx, out float4 uvDy ) {
    float area = max( length( cross( edge1, edge2 ) ), kMinTriangleDoubleArea );
    float3 reciprocal1 = cross( edge2, faceNormal ) / area;
    float3 reciprocal2 = cross( faceNormal, edge1 ) / area;
    uvDx = uvEdge1 * dot( reciprocal1, worldDx ) + uvEdge2 * dot( reciprocal2, worldDx );
    uvDy = uvEdge1 * dot( reciprocal1, worldDy ) + uvEdge2 * dot( reciprocal2, worldDy );
}

// Terrain layer textures sit in the material heap; ray stages pass explicit footprints.
struct RayTerrainSampler : ITerrainTextureSampler {
    uint mSampler;

    float4 Sample( uint texture, float2 coordinates, float2 dx, float2 dy ) {
        return GetMaterialTexture( texture ).SampleGrad( RaySamplers[NonUniformResourceIndex( mSampler )], coordinates, dx, dy );
    }
};

// A traced terrain hit shades like the raster terrain ( TerrainPlane_Frag ): its layers at the
// hit, then its material graph. The path tracer lights the result; raster terrain lighting is
// not involved. a, b and c are already in world space.
Surface EvaluateTerrainSurface( Surface surface, InstanceRecord placement, uint3 indices, float3 weights,
    VertexRecord a, VertexRecord b, VertexRecord c, float3 toEye, float winding ) {
    TerrainSurfaceData terrain = LoadBufferValue<TerrainSurfaceData>( Parameters.mTerrainSurfaces,
        GetSurfaceRecord( placement ) * sizeof( TerrainSurfaceData ) );

    float2 uv = a.mUV.xy * weights.x + b.mUV.xy * weights.y + c.mUV.xy * weights.z;
    float height = LoadSurfaceScalar( placement, indices.x ) * weights.x + LoadSurfaceScalar( placement, indices.y ) * weights.y +
                   LoadSurfaceScalar( placement, indices.z ) * weights.z;
    float3 normal = a.mNormal.xyz * weights.x + b.mNormal.xyz * weights.y + c.mNormal.xyz * weights.z;
    normal = dot( normal, normal ) > kMinShadingVectorLengthSquared ? normalize( normal ) : surface.mGeometricNormal;

    float3 worldDx;
    float3 worldDy;
    float4 uvDx;
    float4 uvDy;
    float3 edge1 = b.mPosition.xyz - a.mPosition.xyz;
    float3 edge2 = c.mPosition.xyz - a.mPosition.xyz;
    GetWorldFootprint( surface.mPosition, surface.mGeometricNormal, toEye, worldDx, worldDy );
    GetUvFootprint( edge1, edge2, surface.mGeometricNormal * winding, b.mUV - a.mUV, c.mUV - a.mUV, worldDx, worldDy, uvDx, uvDy );

    RayTerrainSampler layerTextures = { terrain.mControls.x };
    TerrainLayerShading layers = EvaluateTerrainLayers( layerTextures, terrain, surface.mPosition, worldDx, worldDy, normal, uv, height );

    MaterialGraphInputs graphInput = GetMaterialGraphInputs( uv, surface.mPosition, normal, float4( layers.mAlbedo, 1 ) );
    graphInput.mUvDx = uvDx.xy;
    graphInput.mUvDy = uvDy.xy;
    graphInput.mPositionDx = worldDx;
    graphInput.mPositionDy = worldDy;
    SetMaterialGraphTangentFrame( graphInput, b.mUV.xy - a.mUV.xy, c.mUV.xy - a.mUV.xy, edge1, edge2 );
    MaterialGraphResult graph = EvaluateMaterialGraph( terrain.mGraph, graphInput, RaySamplers[NonUniformResourceIndex( terrain.mControls.x )],
        GraphAllOutputs );

    float3 albedo = ( graph.mMask & GraphColor ) != 0 ? graph.mColorOpacity.rgb : layers.mAlbedo;
    float roughness = ( graph.mMask & GraphRoughness ) != 0 ? graph.mSurface.y : layers.mRoughness;
    float3 shadingNormal = ( graph.mMask & GraphNormal ) != 0 ? normalize( graph.mNormal.xyz ) : layers.mNormal;

    surface.mNormal = dot( shadingNormal, surface.mGeometricNormal ) < 0.0 ? -shadingNormal : shadingNormal;
    surface.mBase = max( albedo, 0.0 );
    surface.mMetallic = ( graph.mMask & GraphMetallic ) != 0 ? saturate( graph.mSurface.x ) : 0.0;
    surface.mRoughness = clamp( roughness, kMinPerceptualRoughness, 1.0 );
    surface.mEmission = ( graph.mMask & GraphEmissionColor ) != 0 ? max( graph.mEmission.rgb * graph.mSurface.z, 0.0 ) : float3( 0.0 );
    surface.mF90 = 1.0;
    surface.mSpecularStrength = 1.0;
    surface.mDielectricF0 = float3( 0.04 );

    // Terrain takes decals on its layers and channels, as raster terrain does.
    ApplyRayDecals( surface, GetTerrainDecalLayers( terrain ), GetTerrainDecalChannels( terrain ), toEye, worldDx, worldDy );
    surface.mF0 = lerp( surface.mDielectricF0, surface.mBase, surface.mMetallic );

    return surface;
}

// A traced hair strip ( RaySurfaceKind::eHair, RayTracingHairSurface_Comp ): its normal rows hold the
// fibre's tangent and its UV's x runs across the fibre, so h = 2 u - 1 ( PBRT's curves ). The
// shading frame's normal is the direction to the viewer projected onto the fibre's normal plane.
Surface EvaluateHairSurface( Surface surface, MaterialRecord material, VertexRecord a, VertexRecord b, VertexRecord c,
    float3 weights, float3 toEye ) {
    float3 tangent = a.mNormal.xyz * weights.x + b.mNormal.xyz * weights.y + c.mNormal.xyz * weights.z;
    tangent = dot( tangent, tangent ) > kMinShadingVectorLengthSquared ? normalize( tangent ) : Tangent( surface.mGeometricNormal );
    float across = a.mUV.x * weights.x + b.mUV.x * weights.y + c.mUV.x * weights.z;

    float3 eye = dot( toEye, toEye ) > 0.0 ? normalize( toEye ) : surface.mGeometricNormal;
    float3 normal = eye - tangent * dot( tangent, eye );

    if ( dot( normal, normal ) <= kMinShadingVectorLengthSquared ) {
        normal = surface.mGeometricNormal - tangent * dot( tangent, surface.mGeometricNormal );
    }

    surface.mTangent = tangent;
    surface.mNormal = dot( normal, normal ) > kMinShadingVectorLengthSquared ? normalize( normal ) : Tangent( tangent );
    surface.mHair = float4( clamp( 2.0 * across - 1.0, -1.0, 1.0 ), material.mOptical.y, material.mOptical.z, material.mOptical.w );
    surface.mIOR = material.mOptical.x;
    surface.mAbsorption = material.mAbsorption.xyz;
    surface.mBase = exp( -4.0 * surface.mAbsorption );
    surface.mRoughness = material.mOptical.y;
    surface.mMetallic = 0.0;
    surface.mTransmission = 0.0;
    surface.mThickness = 0.0;
    surface.mF0 = float3( 0.04 );
    surface.mDielectricF0 = float3( 0.04 );
    surface.mF90 = 1.0;
    surface.mSpecularStrength = 1.0;
    surface.mEmission = 0.0;
    surface.mIsDoubleSided = true;
    surface.mIsThinWalled = false;

    return surface;
}

// Everything transport needs at a hit, evaluated once per vertex: interpolated
// position (with its floating-point error bound), normals, texture coordinates and
// their footprint, and the material model's BSDF coefficients. The instance places
// the shape's object-space triangle in the world and selects the material.
// Decal textures come from the same bindless arrays as the materials'.
struct RayDecalTextures : IDecalTextures {
    float4 SampleGrad( uint texture, uint sampler, float2 uv, float2 dx, float2 dy ) {
        return GetMaterialTexture( texture ).SampleGrad( RaySamplers[NonUniformResourceIndex( sampler )], uv, dx, dy );
    }
};

// Decals over a hit's material, as raster applies them ( base/Decal_Helpers ), found through the
// decal BVH. Their footprint is the camera ray's, so primary hits filter as raster does.
// channels: the decal channels the surface's material takes.
void ApplyRayDecals( inout Surface surface, uint layers, uint channels, float3 toEye, float3 worldDx, float3 worldDy ) {
    if ( Parameters.mDecals == 0 || layers == 0 || channels == 0 ) {
        return;
    }

    float3 facing = dot( surface.mGeometricNormal, toEye ) < 0.0 ? -surface.mGeometricNormal : surface.mGeometricNormal;
    if ( all( worldDx == 0.0 ) && all( worldDy == 0.0 ) && any( toEye != 0.0 ) ) {
        GetWorldFootprint( surface.mPosition, surface.mGeometricNormal, toEye, worldDx, worldDy );
    }

    DecalReceiver receiver;
    receiver.mPosition = surface.mPosition;
    receiver.mPositionDx = worldDx;
    receiver.mPositionDy = worldDy;
    receiver.mGeometricNormal = facing;
    receiver.mViewPosition = Parameters.mCamera.xyz;
    receiver.mLayers = layers;
    receiver.mTransparent = surface.mAlphaMode == kAlphaModeBlend;

    RayDecalTextures textures;
    DecalSurface decals = MakeDecalSurface( surface.mBase, surface.mRoughness, surface.mMetallic, surface.mNormal );
    ApplyDecalsAtPoint( textures, Parameters.mDecals, receiver, channels, decals );

    surface.mBase = max( decals.mBaseColor, 0.0 );
    surface.mRoughness = clamp( decals.mRoughness, kMinPerceptualRoughness, 1.0 );
    surface.mMetallic = saturate( decals.mMetallic );
    surface.mNormal = decals.mNormal;
    surface.mEmission += decals.mEmission;
}

Surface EvaluateSurface( uint instance, uint triangle, float2 barycentrics, bool isVisibilityQuery = false, float3 toEye = float3( 0 ) ) {
    InstanceRecord placement = LoadInstanceRecord( instance );
    float3x4 objectToWorld = GetObjectToWorld( placement );
    float3x4 worldToObject = GetWorldToObject( placement );

    uint3 indices = LoadInstanceTriangle( placement, triangle );
    VertexRecord a = LoadInstanceVertex( placement, indices.x );
    VertexRecord b = LoadInstanceVertex( placement, indices.y );
    VertexRecord c = LoadInstanceVertex( placement, indices.z );

    MaterialRecord material = LoadMaterialRecord( placement.mMaterial );
    MaterialGraphBinding graphBinding = {};
    if ( kPathMaterialGraph && ( material.mProperties.w & RayMaterialGraphBit ) != 0 ) {
        graphBinding = GetRayMaterialGraph( placement.mMaterial );
    }
    float3 weights = float3( 1.0 - barycentrics.x - barycentrics.y, barycentrics );

    // Position, its rounding bound and the geometric normal come from the object-space triangle
    // ( closest hit only names it ); light samples get the same bounds.
    Surface surface = ( Surface )0;
    ReconstructHit( a.mPosition.xyz, b.mPosition.xyz, c.mPosition.xyz, barycentrics, objectToWorld, worldToObject,
        surface.mPosition, surface.mPositionError, surface.mGeometricNormal );

    // Everything below (footprints, tangents, interpolated normals) works in world space.
    // A mirroring instance reverses the world-space winding against the outward normal;
    // handedness-dependent frames take this sign.
    float winding = determinant( ( float3x3 )objectToWorld ) < 0.0 ? -1.0 : 1.0;
    a = TransformVertex( a, objectToWorld, worldToObject );
    b = TransformVertex( b, objectToWorld, worldToObject );
    c = TransformVertex( c, objectToWorld, worldToObject );

    surface.mAlpha = 1.0;
    surface.mAlphaMode = uint( material.mValues.z );
    surface.mCutoff = material.mValues.w;
    surface.mIsDoubleSided = material.mExtra.y != 0.0;
    surface.mModel = material.mProperties.x;
    surface.mMaterial = placement.mMaterial;
    surface.mProfile = material.mProperties.z;
    surface.mIsThinWalled = material.mProperties.y != 0;
    surface.mIOR = material.mOptical.x;
    surface.mTransmission = material.mOptical.y;
    surface.mThickness = material.mOptical.z;
    surface.mAbsorption = material.mAbsorption.xyz;
    surface.mScattering = material.mScattering.xyz;
    surface.mAnisotropy = material.mAbsorption.w;
    surface.mIsDoubleSided = surface.mIsDoubleSided || surface.mModel == MATERIAL_SUBSURFACE || surface.mModel == MATERIAL_DIELECTRIC;
    surface.mIsAreaLight = material.mEmission.w != 0.0;
    surface.mIsEmissionTwoSided = surface.mIsAreaLight ? material.mEmission.w > 1.0 : surface.mIsDoubleSided;
    surface.mIsEmissionOnly = material.mExtra.z != 0.0;

    // Opaque visibility needs sidedness only; alpha coverage still needs textures.
    if ( isVisibilityQuery && surface.mAlphaMode == kAlphaModeOpaque ) {
        return surface;
    }

    if ( kPathHair && IsSurfaceInstance( placement ) && GetSurfaceKind( placement ) == RaySurfaceHair && surface.mModel == MATERIAL_HAIR ) {
        return EvaluateHairSurface( surface, material, a, b, c, weights, toEye );
    }

    if ( kPathTerrain && IsSurfaceInstance( placement ) && GetSurfaceKind( placement ) == RaySurfaceTerrain && Parameters.mTerrainSurfaces != 0 ) {
        return EvaluateTerrainSurface( surface, placement, indices, weights, a, b, c, toEye, winding );
    }

    float4 uvA = a.mUV * material.mUVTransform.xyxy + material.mUVTransform.zwzw;
    float4 uvB = b.mUV * material.mUVTransform.xyxy + material.mUVTransform.zwzw;
    float4 uvC = c.mUV * material.mUVTransform.xyxy + material.mUVTransform.zwzw;
    float4 uv = uvA * weights.x + uvB * weights.y + uvC * weights.z;

    float3 worldDx = 0;
    float3 worldDy = 0;
    float4 uvDx = 0;
    float4 uvDy = 0;
    if ( graphBinding.mProgram != 0 || any( material.mMaps >= 0 ) || any( material.mSheenTextureInfo.xy >= 0 ) ||
         any( material.mSpecularTextureInfo.xy >= 0 ) || material.mCheckerboardColorA.w != 0 ) {
        GetWorldFootprint( surface.mPosition, surface.mGeometricNormal, toEye, worldDx, worldDy );
        GetUvFootprint( b.mPosition.xyz - a.mPosition.xyz, c.mPosition.xyz - a.mPosition.xyz, surface.mGeometricNormal * winding,
            uvB - uvA, uvC - uvA, worldDx, worldDy, uvDx, uvDy );
    }


    // Use the height map's UV set to build its tangent frame. Parallax shifts
    // the UVs used for shading while the geometric intersection stays fixed.
    float3 heightDu = 0.0;
    float3 heightDv = 0.0;
    bool hasHeightTangentFrame = HeightTangents( b.mPosition.xyz - a.mPosition.xyz, c.mPosition.xyz - a.mPosition.xyz,
        GetMaterialTexCoord( uvB - uvA, material.mHeightInfo.y ), GetMaterialTexCoord( uvC - uvA, material.mHeightInfo.y ), heightDu, heightDv );
    float2 heightUV = GetMaterialTexCoord( uv, material.mHeightInfo.y );

    static const uint parallaxMode = 2u;
    if ( !isVisibilityQuery && material.mHeightInfo.x >= 0 && uint( material.mHeightMapping.z ) == parallaxMode && hasHeightTangentFrame && dot( toEye, toEye ) > 0.0 ) {
        heightUV = HeightParallax( GetMaterialTexture( uint( material.mHeightInfo.x ) ), GetMaterialSampler(), heightUV,
            normalize( toEye ), surface.mGeometricNormal, heightDu, heightDv, material.mHeightMapping.x,
            material.mHeightMapping.y, uint( material.mHeightMapping.w ) );

        if ( material.mHeightInfo.y == 0 ) {
            uv.xy = heightUV;
        }
        else {
            uv.zw = heightUV;
        }
    }

    float4 color = a.mColor * weights.x + b.mColor * weights.y + c.mColor * weights.z;
    float4 texel = GetMaterialMap( surface.mMaterial, material.mMaps.x, material.mExtra.w > 0.0 ? MaterialMapDiffuse : MaterialMapBaseColor, material.mUVSets.x, uv, uvDx, uvDy );
    float4 base = material.mBase * float4( SrgbToLinear( texel.rgb ), texel.a ) * color;

    if ( material.mCheckerboardColorA.w != 0.0 ) {
        // Integrate cells over the pixel instead of relying on a few random
        // point samples to resolve an arbitrarily high-frequency checkerboard.
        base.rgb *= CheckerboardColor( surface.mPosition, abs( worldDx ) + abs( worldDy ), surface.mGeometricNormal, material.mCheckerboardColorA.rgb,
            material.mCheckerboardColorB, material.mCheckerboardOffset.xyz );
    }
    if ( !isVisibilityQuery && ( material.mProperties.w & RayMaterialGradientBit ) != 0 ) {
        ColorGradientSettings gradient = GetRayColorGradient( surface.mMaterial );
        float coordinate = GetColorGradientCoordinate( gradient, uv.xy, surface.mPosition, 0.0, 0.0, 0.0, 0.0 );
        base.rgb *= lerp( float3( 1.0 ), EvaluateColorGradient( gradient, coordinate ).rgb, gradient.mRange.z );
    }
    float3 graphNormal = normalize( a.mNormal.xyz * weights.x + b.mNormal.xyz * weights.y + c.mNormal.xyz * weights.z );
    MaterialGraphInputs graphInput = GetMaterialGraphInputs( uv.xy, surface.mPosition, graphNormal, color );
    graphInput.mUvDx = uvDx.xy;
    graphInput.mUvDy = uvDy.xy;
    graphInput.mPositionDx = worldDx;
    graphInput.mPositionDy = worldDy;
    float2 edgeUV1 = uvB.xy - uvA.xy;
    float2 edgeUV2 = uvC.xy - uvA.xy;
    SetMaterialGraphTangentFrame( graphInput, edgeUV1, edgeUV2,
        b.mPosition.xyz - a.mPosition.xyz, c.mPosition.xyz - a.mPosition.xyz );
    SetMaterialGraphObjectToWorld( graphInput, float4x4( objectToWorld[0], objectToWorld[1], objectToWorld[2], float4( 0, 0, 0, 1 ) ) );
    // An empty mask overrides nothing; the specialized shader without graphs never interprets one.
    MaterialGraphResult graph = ( MaterialGraphResult )0;
    if ( kPathMaterialGraph ) {
        graph = EvaluateMaterialGraph( graphBinding, graphInput, GetMaterialSampler(), isVisibilityQuery ? GraphOpacity : GraphAllOutputs );
    }
    base = ApplyMaterialGraphColor( base, graph );
    if ( ( graph.mMask & GraphOpacity ) != 0 ) {
        base.a = saturate( graph.mColorOpacity.a );
    }
    surface.mAlpha = saturate( base.a );
    if ( isVisibilityQuery ) {
        return surface;
    }

    float3 normal = a.mNormal.xyz * weights.x + b.mNormal.xyz * weights.y + c.mNormal.xyz * weights.z;

    // Hybrid tracing shades hair strips with the default model, but their normal rows hold the
    // fibre's tangent: take the hair frame's normal instead, the direction to the viewer projected
    // onto the fibre's normal plane ( EvaluateHairSurface ).
    if ( IsSurfaceInstance( placement ) && GetSurfaceKind( placement ) == RaySurfaceHair && dot( normal, normal ) > kMinShadingVectorLengthSquared ) {
        float3 fibre = normalize( normal );
        float3 eye = dot( toEye, toEye ) > 0.0 ? normalize( toEye ) : surface.mGeometricNormal;
        normal = eye - fibre * dot( fibre, eye );
        if ( dot( normal, normal ) <= kMinShadingVectorLengthSquared ) {
            normal = surface.mGeometricNormal - fibre * dot( fibre, surface.mGeometricNormal );
        }
    }

    surface.mNormal = dot( normal, normal ) > kMinShadingVectorLengthSquared ? normalize( normal ) : surface.mGeometricNormal;
    if ( dot( surface.mNormal, surface.mGeometricNormal ) < 0.0 ) {
        surface.mNormal = -surface.mNormal;
    }

    if ( material.mHeightInfo.x >= 0 && material.mHeightMapping.z != 0.0 && hasHeightTangentFrame ) {
        surface.mNormal = HeightBumpNormal( GetMaterialTexture( uint( material.mHeightInfo.x ) ), GetMaterialSampler(),
            heightUV, surface.mNormal, heightDu, heightDv, material.mHeightMapping.x );
    }

    // Reconstruct the texture's tangent frame while rejecting degenerate UVs.
    if ( material.mMaps.w >= 0 ) {
        TextureTransformRows normalTransform = GetMaterialTextureTransform( surface.mMaterial, MaterialMapNormal );
        float2 d1 = GetTextureTransformGradient( normalTransform, GetMaterialTexCoord( uvB - uvA, material.mUVSets.w ) );
        float2 d2 = GetTextureTransformGradient( normalTransform, GetMaterialTexCoord( uvC - uvA, material.mUVSets.w ) );
        float determinant = d1.x * d2.y - d1.y * d2.x;
        if ( abs( determinant ) > kMinUvDeterminant ) {
            float3 tangent = ( ( b.mPosition.xyz - a.mPosition.xyz ) * d2.y -
                                 ( c.mPosition.xyz - a.mPosition.xyz ) * d1.y ) /
                             determinant;
            tangent -= surface.mNormal * dot( surface.mNormal, tangent );
            if ( dot( tangent, tangent ) > kMinShadingVectorLengthSquared ) {
                tangent = normalize( tangent );
                float3 bitangent = cross( surface.mNormal, tangent ) * sign( determinant ) * winding;
                float3 mapped = GetMaterialMap( surface.mMaterial, material.mMaps.w, MaterialMapNormal, material.mUVSets.w, uv, uvDx, uvDy ).xyz * 2.0 - 1.0;
                mapped.xy *= material.mExtra.x;
                normal = tangent * mapped.x + bitangent * mapped.y + surface.mNormal * mapped.z;
                if ( dot( normal, normal ) > kMinShadingVectorLengthSquared ) {
                    surface.mNormal = normalize( normal );
                }
            }
        }
    }

    if ( ( graph.mMask & GraphNormal ) != 0 ) {
        surface.mNormal = normalize( graph.mNormal.xyz );
        if ( dot( surface.mNormal, surface.mGeometricNormal ) < 0 ) {
            surface.mNormal = -surface.mNormal;
        }
    }

    // Preserve glTF's RGB metallic/roughness and legacy specular/glossiness inputs.
    // https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#metallic-roughness-material
    float4 mr = GetMaterialMap( surface.mMaterial, material.mMaps.y, material.mExtra.w > 0.0 ? MaterialMapSpecularGlossiness : MaterialMapMetallicRoughness, material.mUVSets.y, uv, uvDx, uvDy );
    surface.mBase = max( base.rgb, 0.0 );
    surface.mEmission = max( material.mEmission.rgb * SrgbToLinear( GetMaterialMap( surface.mMaterial, material.mMaps.z, MaterialMapEmissive, material.mUVSets.z, uv, uvDx, uvDy ).rgb ), 0.0 );
    surface.mMetallic = saturate( material.mValues.x * mr.b );
    surface.mRoughness = clamp( material.mValues.y * mr.g, 0.0, 1.0 );
    surface.mF90 = 1.0;
    surface.mSpecularStrength = 1.0;
    surface.mDielectricF0 = float3( 0.04 );
    surface.mHasCustomSpecular = kPathSpecular && material.mSpecularOptions.x != 0 && material.mExtra.w == 0.0 &&
        ( surface.mModel == MATERIAL_PBR || surface.mModel == MATERIAL_CLEAR_COAT || surface.mModel == MATERIAL_DIELECTRIC );
    if ( surface.mHasCustomSpecular ) {
        // KHR_materials_specular: preserve independent UVs and explicit mip
        // footprints; only colour RGB is decoded from sRGB.
        int4 info = material.mSpecularTextureInfo;
        surface.mSpecularStrength = material.mSpecularColorStrength.a * GetMaterialMap( surface.mMaterial, info.x, MaterialMapSpecularStrength, info.z, uv, uvDx, uvDy ).a;
        float3 color = material.mSpecularColorStrength.rgb * GetSpecularLinearColor( GetMaterialMap( surface.mMaterial, info.y, MaterialMapSpecularColor, info.w, uv, uvDx, uvDy ).rgb );
        if ( surface.mModel == MATERIAL_DIELECTRIC ) {
            float ratio = ( surface.mIOR - 1.0 ) / ( surface.mIOR + 1.0 );
            surface.mDielectricF0 = float3( ratio * ratio );
        }
        surface.mDielectricF0 = GetSpecularInterfaceF0( surface.mDielectricF0, color );
        surface.mF90 = lerp( surface.mSpecularStrength, 1.0, surface.mMetallic );
    }
    surface.mF0 = lerp( surface.mDielectricF0 * surface.mSpecularStrength, surface.mBase, surface.mMetallic );
    if ( kPathSpecular && material.mExtra.w > 0.0 ) {
        // Specular-glossiness: the specular colour is the dielectric interface's own F0.
        surface.mF0 = material.mSpecular.rgb * SrgbToLinear( mr.rgb );
        surface.mDielectricF0 = surface.mF0;
        surface.mHasCustomSpecular = true;
        surface.mRoughness = clamp( 1.0 - ( 1.0 - material.mValues.y ) * mr.a, kMinPerceptualRoughness, 1.0 );
    }
    // KHR_materials_iridescence shares raster's linear channels and independent
    // texture transforms. Ray-cone gradients choose the thickness/factor mips.
    // A graph-driven thin-film weight replaces the factor; IOR and thickness stay the material's.
    if ( ( graph.mMask & GraphThinFilmWeight ) != 0 ) {
        material.mIridescence.x = saturate( graph.mLayers.w );
    }
    if ( kPathIridescence && material.mIridescence.x > 0.0 && material.mExtra.w == 0.0 &&
         ( surface.mModel == MATERIAL_PBR || surface.mModel == MATERIAL_CLEAR_COAT || surface.mModel == MATERIAL_DIELECTRIC ) ) {
        int4 info = material.mIridescenceTextureInfo;
        float factorSample = GetMaterialMap( surface.mMaterial, info.x, MaterialMapIridescence, info.z, uv, uvDx, uvDy ).r;
        float thicknessSample = GetMaterialMap( surface.mMaterial, info.y, MaterialMapIridescenceThickness, info.w, uv, uvDx, uvDy ).g;
        surface.mIridescence = GetIridescenceParameters( material.mIridescence, factorSample, thicknessSample );
        if ( surface.mIridescence.x > 0.0 && surface.mModel == MATERIAL_DIELECTRIC && !surface.mHasCustomSpecular ) {
            // Physical dielectric materials use their authored substrate IOR;
            // the standard metallic/roughness substrate retains its default F0.
            float ratio = ( surface.mIOR - 1.0 ) / ( surface.mIOR + 1.0 );
            surface.mDielectricF0 = float3( ratio * ratio );
        }
    }

    if ( ( graph.mMask & GraphMetallic ) != 0 ) {
        surface.mMetallic = saturate( graph.mSurface.x );
    }
    if ( ( graph.mMask & GraphRoughness ) != 0 ) {
        surface.mRoughness = clamp( graph.mSurface.y, kMinPerceptualRoughness, 1 );
    }
    if ( ( graph.mMask & ( GraphEmissionColor | GraphEmissionStrength ) ) != 0 ) {
        surface.mEmission = max( graph.mEmission.rgb * graph.mSurface.z, 0 );
        if ( ( graphBinding.mConnectedMask & GraphEmissionColor ) == 0 ) {
            surface.mEmission *= SrgbToLinear( GetMaterialMap( surface.mMaterial, material.mMaps.z, MaterialMapEmissive, material.mUVSets.z, uv, uvDx, uvDy ).rgb );
        }
    }

    // Shadow rays only need coverage, which decals do not change.
    if ( !isVisibilityQuery ) {
        uint refused = ( material.mProperties.w >> RayMaterialDecalRefusedShift ) & MaterialDecalRefusedMask;
        ApplyRayDecals( surface, placement.mDecalLayers, kDecalChannelAll & ~refused, toEye, worldDx, worldDy );
    }

    surface.mF0 = lerp( surface.mDielectricF0 * surface.mSpecularStrength, surface.mBase, surface.mMetallic );

    // KHR_materials_sheen. Ray stages use the same selected visibility model
    // and directional-albedo table as raster, with explicit texture gradients.
    surface.mSheenColor = kPathSheen ? material.mSheenColorRoughness.rgb : float3( 0.0 );
    surface.mSheenRoughness = material.mSheenColorRoughness.a;
    surface.mUseSimplerVisibilityTerm = material.mSheenOptions.x != 0;
    if ( any( surface.mSheenColor > 0.0 ) ) {
        int4 sheenInfo = material.mSheenTextureInfo;
        surface.mSheenColor *= GetSheenLinearColor( GetMaterialMap( surface.mMaterial, sheenInfo.x, MaterialMapSheenColor, sheenInfo.z, uv, uvDx, uvDy ).rgb );
        surface.mSheenRoughness *= GetMaterialMap( surface.mMaterial, sheenInfo.y, MaterialMapSheenRoughness, sheenInfo.w, uv, uvDx, uvDy ).a;
        surface.mSheenAlbedo = GetSheenDirectionalAlbedo( GetMaterialTexture( Parameters.mSheenAlbedoLut ),
            saturate( abs( dot( surface.mNormal, toEye ) ) ), surface.mSheenRoughness, surface.mUseSimplerVisibilityTerm );
    }

    if ( kPathClearCoat && surface.mModel == MATERIAL_CLEAR_COAT ) {
        surface.mCoatWeight = saturate( material.mCoat.x );
        surface.mCoatRoughness = saturate( material.mCoat.y );
        surface.mCoatColor = material.mCoatTint.rgb;
        surface.mCoatIOR = material.mCoatTint.w;
        surface.mCoatDarkening = material.mLobes.w;
    }

    // OpenPBR lobes; each stays zero in a specialized shader without it.
    surface.mDiffuseRoughness = kPathDiffuseRoughness ? material.mLobes.x : 0.0;

    if ( kPathDispersion && surface.mModel == MATERIAL_DIELECTRIC ) {
        surface.mDispersion = material.mOptical.w;
    }

    // The anisotropic lobe stretches along dP/du of the first UV set, turned by the material's
    // rotation ( MetallicRoughnessBRDF.slang's GetAnisotropicFrame, here with the triangle's edges ).
    if ( kPathAnisotropy && material.mLobes.y > 0.0 ) {
        float2 du = uvB.xy - uvA.xy;
        float2 dv = uvC.xy - uvA.xy;
        float determinant = du.x * dv.y - dv.x * du.y;
        float3 edge1 = b.mPosition.xyz - a.mPosition.xyz;
        float3 edge2 = c.mPosition.xyz - a.mPosition.xyz;
        float3 tangent = abs( determinant ) > kMinUvDeterminant ? ( edge1 * dv.y - edge2 * du.y ) / determinant : float3( 0.0 );
        tangent -= surface.mNormal * dot( surface.mNormal, tangent );
        tangent = dot( tangent, tangent ) > kMinShadingVectorLengthSquared ? normalize( tangent ) : Tangent( surface.mNormal );

        float angle = 2.0 * PI * material.mLobes.z;
        surface.mTangent = cos( angle ) * tangent + sin( angle ) * cross( surface.mNormal, tangent );
        surface.mSpecularAnisotropy = material.mLobes.y;
    }

    // Layer weights from the graph replace the material's own, as raster's
    // ApplySurfaceGraphFactors does; sheen scales its colour.
    if ( ( graph.mMask & GraphCoatWeight ) != 0 && surface.mModel == MATERIAL_CLEAR_COAT ) {
        surface.mCoatWeight = saturate( graph.mLayers.x );
    }
    if ( ( graph.mMask & GraphSheenWeight ) != 0 ) {
        surface.mSheenColor *= saturate( graph.mLayers.y );
    }
    if ( ( graph.mMask & GraphTransmission ) != 0 && surface.mModel == MATERIAL_DIELECTRIC ) {
        surface.mTransmission = saturate( graph.mLayers.z );
    }

    if ( surface.mModel == MATERIAL_CONDUCTOR ) {
        surface.mMetallic = 1.0;
    }
    if ( surface.mModel == MATERIAL_UNLIT ) {
        surface.mEmission += surface.mBase;
        surface.mIsEmissionOnly = true;
    }
    return surface;
}

// Offsets a new ray's origin along the geometric normal, to the side the ray
// leaves through, by the position's error bound (PBRT OffsetRayOrigin), so it
// cannot re-hit its own triangle. The shading normal is unaffected.
float3 GetOffsetRayOrigin( Surface surface, float3 direction ) {
    return OffsetRayOrigin( surface.mPosition, surface.mPositionError, surface.mGeometricNormal, direction );
}

// Shader execution reordering ( SER ): the hit is found first, the threads of the wave are
// regrouped by the material they hit, and only then is the closest-hit shader invoked.
// Neighbouring threads then shade the same material in ray generation instead of diverging. The
// material index rides in the instance's custom index ( RayTracingModule::AppendInstance ), so the
// key costs no memory load; misses sort apart under key zero. The engine defines
// MKT_SHADER_EXECUTION_REORDERING for ray generation when the configuration asks for SER and the
// device offers it: VK_EXT_ray_tracing_invocation_reorder on Vulkan, Shader Model 6.9 ( DXR 1.2 )
// on D3D12.
static const uint kReorderHintBits = 16;

void TraceSurfaceRay( RayDesc ray, inout Hit hit ) {
#if defined( MKT_SHADER_EXECUTION_REORDERING )
    RaytracingAccelerationStructure scene = LoadRayScene( Parameters.mSceneIndex );
    HitObject hitObject = HitObject::TraceRay( scene, RAY_FLAG_NONE, RAY_ALL_INSTANCES, kSurfaceHitGroupOffset, kGeometryHitGroupStride,
        kSurfaceMissShaderIndex, ray, hit );
    uint hint = hitObject.IsHit() ? hitObject.GetInstanceID() + 1u : 0u;
    ReorderThread( hitObject, hint, kReorderHintBits );

    // The SPIR-V hit object invokes with its acceleration structure; HLSL's native one without.
#if defined( MKT_SUPPORT_D3D12 )
    HitObject::Invoke( hitObject, hit );
#else
    HitObject::Invoke( scene, hitObject, hit );
#endif
#else
    TraceRay( LoadRayScene( Parameters.mSceneIndex ), RAY_FLAG_NONE, RAY_ALL_INSTANCES, kSurfaceHitGroupOffset, kGeometryHitGroupStride, kSurfaceMissShaderIndex, ray, hit );
#endif
}

// Closest usable hit along a ray: candidate hits are filtered by alpha coverage
// (stochastic or deterministic) and, on request, translucent surfaces are skipped.
bool IntersectSurface( float3 origin, float3 direction, float maximum, inout PathSampler random, out Surface surface, out Hit hit,
    bool shouldSkipTranslucentSurfaces = false, bool isVisibilityQuery = false, bool useDeterministicAlphaCoverage = false ) {
    RayDesc ray = { origin, 0.0, direction, maximum };
    surface = ( Surface )0;
    hit = ( Hit )0;

    // Engine adapter: retry nearest hits to implement glTF sidedness and coverage
    // on opaque BLASes. Advancing one representable t avoids skipping thin layers.
    static const uint kMaxAlphaCoverageLayers = 128u;
    for ( uint layer = 0; layer < kMaxAlphaCoverageLayers; ++layer ) {
        hit.mDistance = RAY_MISS_DISTANCE;
        TraceSurfaceRay( ray, hit );
        if ( hit.mDistance < 0.0 ) {
            return false;
        }

        surface = EvaluateSurface( hit.mInstance, hit.mTriangle, hit.mBarycentrics, isVisibilityQuery, -direction );
        bool isBackFace = dot( surface.mGeometricNormal, direction ) > 0.0;
        surface.mIsFrontFace = !isBackFace;
        bool isTranslucentSurface = surface.mAlphaMode == kAlphaModeBlend && surface.mAlpha < 1.0 - kAlphaOpaqueTolerance;
        // Stochastic alpha ( PBRT 7.1.1 ): a blended surface stops the ray with probability alpha,
        // decided by a hash of the ray and the hit distance rather than a sampler dimension.
        float alphaSample = HashFloat( origin, direction, hit.mDistance );
        bool shouldRejectIntersection = ( !surface.mIsDoubleSided && !surface.mIsAreaLight && isBackFace ) || ( shouldSkipTranslucentSurfaces && isTranslucentSurface ) ||
                      ( surface.mAlphaMode == kAlphaModeMask && surface.mAlpha < surface.mCutoff ) ||
                      ( isTranslucentSurface && ( useDeterministicAlphaCoverage ? surface.mAlpha < kDeterministicAlphaThreshold : alphaSample >= surface.mAlpha ) );
        if ( !shouldRejectIntersection ) {
            // PBRT DiffuseAreaLight::L: the unlit back remains an opaque surface.
            // https://pbr-book.org/4ed/Light_Sources/Area_Lights
            if ( surface.mIsAreaLight && !surface.mIsEmissionTwoSided && isBackFace ) {
                surface.mEmission = float3( 0.0 );
            }

            if ( dot( surface.mNormal, surface.mGeometricNormal ) < 0.0 ) {
                surface.mNormal = -surface.mNormal;
            }
            if ( isBackFace ) {
                surface.mNormal = -surface.mNormal;
                surface.mGeometricNormal = -surface.mGeometricNormal;
            }
            return true;
        }

        ray.TMin = NextFloat( hit.mDistance, true );
        if ( ray.TMin >= maximum ) {
            return false;
        }
    }
    return false;
}

// Check whether a finite surface connection is unobstructed. The endpoints and origin offset
// use the same geometry convention as transport continuation.
bool IsDirectionVisible( Surface surface, float3 direction, float maximum, inout PathSampler random ) {
    Surface blocker;
    Hit hit;
    return !IntersectSurface( GetOffsetRayOrigin( surface, direction ), direction, maximum, random, blocker, hit, false, true );
}

bool IsSurfaceConnectionVisible( Surface surface, float3 target, inout PathSampler random ) {
    float3 origin = GetOffsetRayOrigin( surface, target - surface.mPosition );
    float3 delta = target - origin;
    float distance = length( delta );
    if ( distance <= 0.0 ) {
        return false;
    }

    Surface blocker;
    Hit hit;
    return !IntersectSurface( origin, delta / distance, NextFloat( distance, false ), random, blocker, hit, false, true );
}

bool IsSurfaceConnectionVisible( Surface surface, Surface light, inout PathSampler random ) {
    // PBRT's SpawnRayTo offsets both ends before constructing a connection ray.
    // https://pbr-book.org/4ed/Shapes/Managing_Rounding_Error
    return IsSurfaceConnectionVisible( surface, GetOffsetRayOrigin( light, surface.mPosition - light.mPosition ), random );
}
