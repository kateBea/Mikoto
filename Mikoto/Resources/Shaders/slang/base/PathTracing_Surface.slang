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

// Hit surfaces: rebuild OpenPBR's parameters at a triangle hit (attributes,
// textures with ray-cone footprints, normal mapping, graph, decals) and filter
// hardware intersections for visibility and shadows (alpha coverage, ray-origin
// offsets against self-intersection).

#pragma once

#include "Weather.slang"
#include "TextureRequest_Helpers.slang"
#include "Checkerboard_Helpers.slang"
#include "HeightMapping_Helpers.slang"
#include "NormalMap_Helpers.slang"
#include "TerrainMaterial_Helpers.slang"
#include "../pbrt/RayDifferentials.slang"
#include "Decal_Helpers.slang"
#include "PathTracing_Water.slang"
#include "PathTracing_Drawn.slang"

// Floors for footprint projection at grazing angles and on degenerate triangles / UVs.
static const float kMinTriangleDoubleArea = 1e-12;
static const float kMinUvDeterminant = 1e-10;
static const float kMinShadingVectorLengthSquared = 1e-12;
static const float kAlphaOpaqueTolerance = 1e-6;
static const float kDeterministicAlphaThreshold = 0.5;

float4 SampleMaterialTexture( int index, float2 uv, float2 dx = float2( 0 ), float2 dy = float2( 0 ) ) {
    if ( index < 0 ) {
        return float4( 1.0 );
    }

    // Ray stages have no implicit raster derivatives. Supply the projected
    // footprint explicitly so both mip selection and anisotropy can operate.
    return GetMaterialTexture( uint( index ) ).SampleGrad( GetMaterialSampler(), uv, dx, dy );
}

float2 GetMaterialTexCoord( float4 uv, uint set ) {
    return set == 0 ? uv.xy : uv.zw;
}

// A material's texture roles at a hit: each role reads its UV set through its own transform, with
// the ray's footprint carried into the texture's space for mip and anisotropy selection.
struct RayMaterialTextures : IMaterialTextures {
    MaterialParameters mMaterial;
    float4 mUv;
    float4 mUvDx;
    float4 mUvDy;

    float4 Sample( uint map, int texture ) {
        // Untextured roles are common: return the neutral texel before touching their transform rows.
        if ( texture < 0 ) {
            return float4( 1.0 );
        }
        TextureTransformRows transform = LoadMaterialTextureTransform( mMaterial, map );
        uint set = GetMaterialUvSet( mMaterial, map );
        float2 uv = GetTextureTransformUV( transform, GetMaterialTexCoord( mUv, set ) );
        if ( ( mMaterial.mFlags.y & MaterialHardPixelsBit ) != 0 ) {
            uv = SnapToTexel( GetMaterialTexture( uint( texture ) ), uv );
        }
        return SampleMaterialTexture( texture, uv,
            GetTextureTransformGradient( transform, GetMaterialTexCoord( mUvDx, set ) ),
            GetTextureTransformGradient( transform, GetMaterialTexCoord( mUvDy, set ) ) );
    }
};

bool HasMaterialTextures( MaterialParameters material ) {
    for ( uint map = 0; map < MaterialTextureMapCount; ++map ) {
        if ( GetMaterialTexture( material, map ) >= 0 ) {
            return true;
        }
    }
    return false;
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
    uint2 pixel = GetPathPixel();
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

// The direction a triangle's texture u grows along, dP/du from its edges, made tangent to normal:
//
//   dP/du = ( e1 dv2 - e2 dv1 ) / ( du1 dv2 - du2 dv1 )
//
// Any tangent when the UVs are degenerate.
float3 GetTextureTangent( float3 edge1, float3 edge2, float2 uvEdge1, float2 uvEdge2, float3 normal ) {
    float determinant = uvEdge1.x * uvEdge2.y - uvEdge2.x * uvEdge1.y;
    float3 tangent = abs( determinant ) > kMinUvDeterminant ? ( edge1 * uvEdge2.y - edge2 * uvEdge1.y ) / determinant : float3( 0.0 );
    tangent -= normal * dot( normal, tangent );
    return dot( tangent, tangent ) > kMinShadingVectorLengthSquared ? normalize( tangent ) : Tangent( normal );
}

// Terrain layer textures sit in the material heap; ray stages pass explicit footprints.
struct RayTerrainSampler : ITerrainTextureSampler {
    uint mSampler;

    float4 Sample( uint texture, float2 coordinates, float2 dx, float2 dy ) {
        return GetMaterialTexture( texture ).SampleGrad( RaySamplers[NonUniformResourceIndex( mSampler )], coordinates, dx, dy );
    }
};

// Decal textures come from the same bindless arrays as the materials'.
struct RayDecalTextures : IDecalTextures {
    float4 SampleGrad( uint texture, uint sampler, float2 uv, float2 dx, float2 dy ) {
        return GetMaterialTexture( texture ).SampleGrad( RaySamplers[NonUniformResourceIndex( sampler )], uv, dx, dy );
    }
};

// Decals over a hit's material, as raster applies them ( base/Decal_Helpers ), found through the
// decal BVH. Their footprint is the camera ray's, so primary hits filter as raster does. Decals
// paint base colour, specular roughness, metalness, the normal and emission.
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
    OpenPbrPoint p = surface.mOpenPbr;
    DecalSurface decals = MakeDecalSurface( p.mBaseColor, p.mSpecularRoughness, p.mMetalness, surface.mNormal );
    ApplyDecalsAtPoint( textures, Parameters.mDecals, receiver, channels, decals );

    surface.mOpenPbr.mBaseColor = max( decals.mBaseColor, 0.0 );
    surface.mOpenPbr.mSpecularRoughness = saturate( decals.mRoughness );
    surface.mOpenPbr.mMetalness = saturate( decals.mMetallic );
    surface.mNormal = decals.mNormal;
    surface.mEmission += decals.mEmission;
}

// Rays that leave the view meet ground whose blades were never made, and only some of the blades in
// view are traced, so traced ground takes at least this share of its far look.
static const float kTracedFarGrass = 0.5;

// Terrain cut out by its material graph is open below this opacity, as in TerrainPlane_Frag.
static const float kTerrainOpacityCutoff = 0.5;

TerrainSurfaceData LoadTerrainSurface( InstanceRecord placement ) {
    return LoadBufferValue<TerrainSurfaceData>( Parameters.mTerrainSurfaces, GetSurfaceRecord( placement ) * sizeof( TerrainSurfaceData ) );
}

// Rain and snow on what a ray hit, as the raster shaders put them there.
void ApplyRayWeather( inout Surface surface, float porosity ) {
    float3 outside = surface.mGeometricNormal;
    ApplyWeather( Parameters.mWeather, surface.mOpenPbr, surface.mNormal, surface.mPosition, outside, porosity,
        GetWeatherFootprint( length( surface.mPosition - Parameters.mCamera.xyz ) ) );
    surface.mNormal = dot( surface.mNormal, outside ) < 0.0 ? -surface.mNormal : surface.mNormal;
}

bool IsTerrainCutOut( TerrainSurfaceData terrain ) {
    return ( terrain.mGraph.mConnectedMask & GraphOpacity ) != 0;
}

// A traced terrain hit shades like the raster terrain ( TerrainPlane_Frag ): its layers at the
// hit, then its material graph, as an OpenPBR base with the specification's defaults otherwise. The
// path tracer lights the result; raster terrain lighting is not involved. a, b and c are already in
// world space.
Surface EvaluateTerrainSurface( Surface surface, InstanceRecord placement, uint3 indices, float3 weights,
    VertexRecord a, VertexRecord b, VertexRecord c, float3 toEye, float winding ) {
    TerrainSurfaceData terrain = LoadTerrainSurface( placement );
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
    graphInput.mCameraVector = dot( toEye, toEye ) > 0.0 ? normalize( toEye ) : normal;
    MaterialGraphResult graph = EvaluateMaterialGraph( terrain.mGraph, graphInput, RaySamplers[NonUniformResourceIndex( terrain.mControls.x )],
        GraphAllOutputs );

    surface.mOpenPbr = MakeOpenPbrDefaults();
    surface.mOpenPbr.mBaseColor = max( layers.mAlbedo, 0.0 );
    surface.mOpenPbr.mSpecularRoughness = saturate( layers.mRoughness );
    ApplyOpenPbrGraph( surface.mOpenPbr, graph );
    surface.mEmission = surface.mOpenPbr.mEmission;

    float3 shadingNormal = ( graph.mMask & GraphNormal ) != 0 ? normalize( graph.mNormal.xyz ) : layers.mNormal;

    if ( IsTerrainCutOut( terrain ) ) {
        surface.mAlphaMode = kAlphaModeMask;
        surface.mCutoff = kTerrainOpacityCutoff;
        surface.mAlpha = graph.mColorOpacity.a;
    }

    float grass = max( GetFarGrassShare( terrain, length( surface.mPosition - Parameters.mCamera.xyz ) ), kTracedFarGrass );
    ApplyFarGrass( terrain, grass, surface.mPosition, normal, uv, height, surface.mOpenPbr.mBaseColor, surface.mOpenPbr.mSpecularRoughness, shadingNormal );
    surface.mNormal = dot( shadingNormal, surface.mGeometricNormal ) < 0.0 ? -shadingNormal : shadingNormal;

    // Terrain takes decals on its layers and channels, as raster terrain does.
    ApplyRayDecals( surface, GetTerrainDecalLayers( terrain ), GetTerrainDecalChannels( terrain ), toEye, worldDx, worldDy );
    if ( kPathWeather ) {
        ApplyRayWeather( surface, kAutomaticPorosity );
    }

    return surface;
}

// How wide a pixel is where the camera sees position.
float GetPixelWidth( float3 position ) {
    uint2 pixel = GetPathPixel();
    RayDifferential camera;
    GenerateCameraRay( pixel, kPixelCenter, camera.mOrigin, camera.mDirection );
    GenerateCameraRay( pixel, kPixelCenter + float2( 1.0, 0.0 ), camera.mOriginX, camera.mDirectionX );
    float reach = distance( position, camera.mOrigin );
    return distance( camera.mOrigin + camera.mDirection * reach, camera.mOriginX + camera.mDirectionX * reach );
}

// A traced hair strip ( RaySurfaceKind::eHair, RayTracingHairSurface_Comp ): its normal rows hold the
// fibre's tangent and its UV's x runs across the fibre, so h = 2 u - 1 ( PBRT's curves ). The
// shading frame's normal is the direction to the viewer projected onto the fibre's normal plane.
// The record's volume holds the fibre's optics ( RayTracingScene's hair records ): IOR, beta_m,
// beta_n and the cuticle tilt in mTransmission, sigma_a in mTransmissionScatter.
Surface EvaluateHairSurface( Surface surface, MaterialVolume optics, VertexRecord a, VertexRecord b, VertexRecord c,
    float3 weights, float2 barycentrics, float3 toEye ) {
    float3 tangent = a.mNormal.xyz * weights.x + b.mNormal.xyz * weights.y + c.mNormal.xyz * weights.z;
    tangent = dot( tangent, tangent ) > kMinShadingVectorLengthSquared ? normalize( tangent ) : Tangent( surface.mGeometricNormal );
    float across = surface.mFibre.w > 0.0 ? barycentrics.y : a.mUV.x * weights.x + b.mUV.x * weights.y + c.mUV.x * weights.z;

    float3 eye = dot( toEye, toEye ) > 0.0 ? normalize( toEye ) : surface.mGeometricNormal;
    float3 normal = eye - tangent * dot( tangent, eye );

    if ( dot( normal, normal ) <= kMinShadingVectorLengthSquared ) {
        normal = surface.mGeometricNormal - tangent * dot( tangent, surface.mGeometricNormal );
    }

    surface.mTangent = tangent;
    surface.mNormal = dot( normal, normal ) > kMinShadingVectorLengthSquared ? normalize( normal ) : Tangent( tangent );
    surface.mHair = float4( clamp( 2.0 * across - 1.0, -1.0, 1.0 ), optics.mTransmission.yzw );
    surface.mHairOffsets = 2.0 * max( a.mPosition.w, b.mPosition.w ) < GetPixelWidth( surface.mPosition ) ? kHairFarOffsets : 1;
    surface.mIOR = optics.mTransmission.x;
    surface.mAbsorption = optics.mTransmissionScatter.xyz;
    surface.mIsDoubleSided = true;

    // A material of its own: each point of the strand has its color and roughness ( RayTracingHairSurface_Comp ).
    if ( optics.mTransmissionScatter.w != 0.0 ) {
        float4 look = a.mColor * weights.x + b.mColor * weights.y + c.mColor * weights.z;
        surface.mAbsorption = -0.5 * log( max( look.rgb, 1e-3 ) );
        surface.mHair.y = look.w;
    }

    // Guides only ( denoisers, debug views ): the fibre's colour after a typical path through it,
    // exp( -4 sigma_a ), and its longitudinal roughness.
    surface.mOpenPbr = MakeOpenPbrDefaults();
    surface.mOpenPbr.mBaseColor = exp( -4.0 * surface.mAbsorption );
    surface.mOpenPbr.mSpecularRoughness = surface.mHair.y;
    surface.mOpenPbr.mSpecularIor = surface.mIOR;
    return surface;
}

// A tube's outward normal where the ray met it, from the hair frame's axes z ( towards the viewer ) and y, and h across:
//
//   n = h y + sqrt( 1 - h^2 ) z
void SetFibre( inout Surface surface, float4 start, float4 end, float2 coordinates, float3 toEye ) {
    float3 axis = end.xyz - start.xyz;
    float3 direction = dot( axis, axis ) > 0.0 ? normalize( axis ) : float3( 0.0, 1.0, 0.0 );
    float3 facing = toEye - direction * dot( direction, toEye );
    facing = dot( facing, facing ) > kMinShadingVectorLengthSquared ? normalize( facing ) : Tangent( direction );

    float beside = 2.0 * coordinates.y - 1.0;
    surface.mFibre = float4( direction, lerp( start.w, end.w, coordinates.x ) );
    surface.mGeometricNormal = normalize( cross( facing, direction ) * beside + facing * sqrt( max( 1.0 - beside * beside, 0.0 ) ) );
}

// A tangent-space normal map of one texture role over baseNormal, in the tangent frame of the role's
// own UV set and transform ( uv edges of the triangle, both sets ). Degenerate UVs leave baseNormal.
float3 ApplyRayNormalMap( MaterialParameters material, RayMaterialTextures textures, uint role, float scale, float3 baseNormal,
                          float3 edge1, float3 edge2, float4 uvEdge1, float4 uvEdge2, float winding ) {
    int texture = GetMaterialTexture( material, role );
    if ( texture < 0 ) {
        return baseNormal;
    }
    uint set = GetMaterialUvSet( material, role );
    TextureTransformRows transform = LoadMaterialTextureTransform( material, role );
    float2 d1 = GetTextureTransformGradient( transform, GetMaterialTexCoord( uvEdge1, set ) );
    float2 d2 = GetTextureTransformGradient( transform, GetMaterialTexCoord( uvEdge2, set ) );
    float determinant = d1.x * d2.y - d1.y * d2.x;
    if ( abs( determinant ) <= kMinUvDeterminant ) {
        return baseNormal;
    }
    float3 tangent = ( edge1 * d2.y - edge2 * d1.y ) / determinant;
    tangent -= baseNormal * dot( baseNormal, tangent );
    if ( dot( tangent, tangent ) <= kMinShadingVectorLengthSquared ) {
        return baseNormal;
    }
    tangent = normalize( tangent );
    float3 bitangent = cross( baseNormal, tangent ) * sign( determinant ) * winding;
    float3 mapped = UnpackNormal( textures.Sample( role, texture ).xy );
    mapped.xy *= scale;
    float3 normal = tangent * mapped.x + bitangent * mapped.y + baseNormal * mapped.z;
    return dot( normal, normal ) > kMinShadingVectorLengthSquared ? normalize( normal ) : baseNormal;
}

#if defined( MKT_CLUSTER_RAYS )
// Hits say which clusters rays use: the group they are in, or the finer one it was made from where it is off by more
// than the picture allows. The straight way from the camera is the shortest a path can have taken, so a mirror never
// makes this too coarse.
void RequestRayClusters( InstanceRecord instance, uint triangle, float3 position ) {
    if ( Parameters.mTextureRequests == 0 ) {
        return;
    }

    GeometrySceneRecord scene = LoadGeometryScene( Parameters.mGeometry );
    VirtualClusterView view = LoadRayCluster( instance, triangle );
    if ( view.mPage == 0 ) {
        return;
    }

    float3x3 linear = ( float3x3 )GetObjectToWorld( instance );
    float scale = sqrt( max( dot( linear[0], linear[0] ), max( dot( linear[1], linear[1] ), dot( linear[2], linear[2] ) ) ) );
    float allowed = Parameters.mClusterDetail.x * distance( position, Parameters.mCamera.xyz ) + Parameters.mClusterDetail.y;
    bool isTooCoarse = LoadVirtualClusterError( scene, view ) * scale > allowed;
    uint group = isTooCoarse ? view.mCluster.mFinerGroup : GetVirtualTriangleGroup( triangle );
    RequestClusterGroup( Parameters.mTextureRequests, view.mMesh.mFirstGroup + group );
}
#endif

// Everything transport needs at a hit, evaluated once per vertex: interpolated position ( with its
// floating-point error bound ), normals, texture coordinates and their footprint, and OpenPBR's
// parameters through textures, graph and decals. The instance places the shape's object-space
// triangle in the world and selects the material.
Surface EvaluateSurface( uint instance, uint triangle, float2 barycentrics, bool isVisibilityQuery = false, float3 toEye = float3( 0 ) ) {
    InstanceRecord placement = LoadInstanceRecord( instance );
    float3x4 objectToWorld = GetObjectToWorld( placement );
    float3x4 worldToObject = GetWorldToObject( placement );

    uint3 indices = LoadInstanceTriangle( placement, triangle );
    VertexRecord a = LoadInstanceVertex( placement, indices.x );
    VertexRecord b = LoadInstanceVertex( placement, indices.y );
    VertexRecord c = LoadInstanceVertex( placement, indices.z );

    MaterialParameters material = LoadRayMaterial( placement.mMaterial );
    MaterialGraphBinding graphBinding = {};
    if ( kPathMaterialGraph ) {
        graphBinding = LoadMaterialGraph( material );
    }
    bool isTube = IsTubeInstance( placement );
    float3 weights = GetHitWeights( placement, barycentrics );

    // Position, its rounding bound and the geometric normal come from the object-space triangle
    // ( closest hit only names it ); light samples get the same bounds.
    Surface surface = ( Surface )0;
    ReconstructHit( a.mPosition.xyz, b.mPosition.xyz, c.mPosition.xyz, weights.yz, objectToWorld, worldToObject,
        surface.mPosition, surface.mPositionError, surface.mGeometricNormal );

    // Everything below (footprints, tangents, interpolated normals) works in world space.
    // A mirroring instance reverses the world-space winding against the outward normal;
    // handedness-dependent frames take this sign.
    float winding = determinant( ( float3x3 )objectToWorld ) < 0.0 ? -1.0 : 1.0;
    a = TransformVertex( a, objectToWorld, worldToObject );
    b = TransformVertex( b, objectToWorld, worldToObject );
    c = TransformVertex( c, objectToWorld, worldToObject );

    if ( isTube ) {
        SetFibre( surface, a.mPosition, b.mPosition, barycentrics, toEye );
    }

    // Solid transmission and subsurface are entered and left through either side.
    uint flags = material.mFlags.y;
    bool isSolidVolume = HasOpenPbrFeature( material, OpenPbrFeatureTransmission | OpenPbrFeatureSubsurface ) &&
                         !HasOpenPbrFeature( material, OpenPbrFeatureThinWalled );
    surface.mAlpha = 1.0;
    surface.mAlphaMode = material.mAlphaMode;
    surface.mCutoff = material.mAlphaCutoff;
#if defined( MKT_CLUSTER_RAYS )
    if ( IsClusterInstance( placement ) && surface.mAlphaMode == kAlphaModeMask && LoadRayCluster( placement, triangle ).mCluster.IsSolid() ) {
        surface.mAlphaMode = kAlphaModeOpaque;
    }
#endif
    surface.mIsSolidVolume = isSolidVolume;
    surface.mIsDoubleSided = ( flags & MaterialDoubleSidedBit ) != 0 || isSolidVolume;
    surface.mModel = GetSurfaceModel( material );
    surface.mMaterial = placement.mMaterial;
    surface.mProfile = material.mFlags.z;
    surface.mIOR = material.mSurface.z;
    surface.mExteriorIor = 1.0;
    surface.mIsAreaLight = ( flags & MaterialAreaEmitterBit ) != 0;
    surface.mIsEmissionTwoSided = surface.mIsAreaLight ? ( flags & MaterialTwoSidedEmissionBit ) != 0 : surface.mIsDoubleSided;
    surface.mIsEmissionOnly = ( flags & MaterialPureEmitterBit ) != 0;

    // Shadow rays cross index-matched interfaces ( IsNullMediumBoundary ), which they tell by the
    // factors alone.
    if ( isSolidVolume ) {
        NoMaterialTextures factors;
        surface.mOpenPbr = ResolveOpenPbrPoint( material, LoadMaterialLayers( material ), LoadMaterialVolume( material ), factors, float4( 1.0 ) );
    }

    bool isTerrain = kPathTerrain && IsSurfaceInstance( placement ) && GetSurfaceKind( placement ) == RaySurfaceTerrain && Parameters.mTerrainSurfaces != 0;

    // Holes let every ray through; cut-outs have to be shaded to be known.
    if ( isTerrain ) {
        TerrainSurfaceData terrain = LoadTerrainSurface( placement );
        float2 uv = a.mUV.xy * weights.x + b.mUV.xy * weights.y + c.mUV.xy * weights.z;

        if ( IsTerrainSurfaceOpen( terrain, uv ) ) {
            surface.mAlphaMode = kAlphaModeMask;
            surface.mCutoff = kTerrainOpacityCutoff;
            surface.mAlpha = 0.0;
            return surface;
        }

        if ( !isVisibilityQuery || IsTerrainCutOut( terrain ) ) {
            return EvaluateTerrainSurface( surface, placement, indices, weights, a, b, c, toEye, winding );
        }
    }

    // Nothing of the water shows in a boat's hull or another dry area.
    if ( kPathWater && IsTracedWater( placement ) && IsWaterDry( LoadTracedWater( placement ), surface.mPosition ) ) {
        surface.mAlphaMode = kAlphaModeMask;
        surface.mCutoff = kTracedWaterCutoff;
        surface.mAlpha = 0.0;
        return surface;
    }

#if defined( MKT_CLUSTER_RAYS )
    if ( IsClusterInstance( placement ) && !isVisibilityQuery && all( GetPathPixel() % kTextureRequestBlock == GetTextureRequestPixel( Parameters.mFrame.x ) ) ) {
        RequestRayClusters( placement, triangle, surface.mPosition );
    }
#endif

    // Opaque visibility needs sidedness only; alpha coverage still needs textures.
    if ( isVisibilityQuery && surface.mAlphaMode == kAlphaModeOpaque ) {
        return surface;
    }

    if ( kPathHair && IsSurfaceInstance( placement ) && GetSurfaceKind( placement ) == RaySurfaceHair && surface.mModel == MATERIAL_HAIR ) {
        return EvaluateHairSurface( surface, LoadMaterialVolume( material ), a, b, c, weights, barycentrics, toEye );
    }

    float4 uvA = a.mUV * material.mUvTransform.xyxy + material.mUvTransform.zwzw;
    float4 uvB = b.mUV * material.mUvTransform.xyxy + material.mUvTransform.zwzw;
    float4 uvC = c.mUV * material.mUvTransform.xyxy + material.mUvTransform.zwzw;
    float4 uv = uvA * weights.x + uvB * weights.y + uvC * weights.z;
    float3 edge1 = b.mPosition.xyz - a.mPosition.xyz;
    float3 edge2 = c.mPosition.xyz - a.mPosition.xyz;

    bool hasCheckerboard = HasMaterialFeature( material, MaterialFeatureCheckerboard );
    float3 worldDx = 0;
    float3 worldDy = 0;
    float4 uvDx = 0;
    float4 uvDy = 0;
    if ( graphBinding.mProgram != 0 || hasCheckerboard || HasMaterialTextures( material ) ) {
        GetWorldFootprint( surface.mPosition, surface.mGeometricNormal, toEye, worldDx, worldDy );
        GetUvFootprint( edge1, edge2, surface.mGeometricNormal * winding, uvB - uvA, uvC - uvA, worldDx, worldDy, uvDx, uvDy );

        if ( !isVisibilityQuery && all( GetPathPixel() % kTextureRequestBlock == GetTextureRequestPixel( Parameters.mFrame.x ) ) ) {
            RequestMaterialTextures( Parameters.mTextureRequests, placement.mMaterial, material, uvDx.xy, uvDy.xy, uvDx.zw, uvDy.zw );
        }
    }

    // The height map's UV set builds its tangent frame. Parallax shifts the UVs used for shading
    // while the geometric intersection stays fixed.
    int heightTexture = GetMaterialTexture( material, MaterialMapHeight );
    uint heightSet = GetMaterialUvSet( material, MaterialMapHeight );
    MaterialSurfaceDetail detail = ( MaterialSurfaceDetail )0;
    if ( heightTexture >= 0 || hasCheckerboard ) {
        detail = LoadMaterialSurfaceDetail( material );
    }
    float3 heightDu = 0.0;
    float3 heightDv = 0.0;
    bool hasHeightTangentFrame = heightTexture >= 0 &&
        HeightTangents( edge1, edge2, GetMaterialTexCoord( uvB - uvA, heightSet ), GetMaterialTexCoord( uvC - uvA, heightSet ), heightDu, heightDv );
    float2 heightUV = GetMaterialTexCoord( uv, heightSet );

    if ( !isVisibilityQuery && hasHeightTangentFrame && uint( detail.mHeightMapping.z ) == kHeightModeParallax && dot( toEye, toEye ) > 0.0 ) {
        heightUV = HeightParallax( GetMaterialTexture( uint( heightTexture ) ), GetMaterialSampler(), heightUV,
            normalize( toEye ), surface.mGeometricNormal, heightDu, heightDv, detail.mHeightMapping.x,
            detail.mHeightMapping.y, uint( detail.mHeightMapping.w ) );

        if ( heightSet == 0 ) {
            uv.xy = heightUV;
        }
        else {
            uv.zw = heightUV;
        }
    }

    float4 color = a.mColor * weights.x + b.mColor * weights.y + c.mColor * weights.z;
    RayMaterialTextures textures = { material, uv, uvDx, uvDy };

    float3 graphNormal = normalize( a.mNormal.xyz * weights.x + b.mNormal.xyz * weights.y + c.mNormal.xyz * weights.z );
    MaterialGraphInputs graphInput = GetMaterialGraphInputs( uv.xy, surface.mPosition, graphNormal, color );
    graphInput.mUvDx = uvDx.xy;
    graphInput.mUvDy = uvDy.xy;
    graphInput.mPositionDx = worldDx;
    graphInput.mPositionDy = worldDy;
    SetMaterialGraphTangentFrame( graphInput, uvB.xy - uvA.xy, uvC.xy - uvA.xy, edge1, edge2 );

    // The path tracer averages one moment, so a graph's Time stands still there.
    graphInput.mCameraVector = dot( toEye, toEye ) > 0.0 ? normalize( toEye ) : graphNormal;
    SetMaterialGraphObjectToWorld( graphInput, float4x4( objectToWorld[0], objectToWorld[1], objectToWorld[2], float4( 0, 0, 0, 1 ) ) );
    // An empty mask overrides nothing; the specialized shader without graphs never interprets one.
    MaterialGraphResult graph = ( MaterialGraphResult )0;
    if ( kPathMaterialGraph ) {
        graph = EvaluateMaterialGraph( graphBinding, graphInput, GetMaterialSampler(), isVisibilityQuery ? GraphOpacity : GraphAllOutputs );
    }

    // Coverage: geometry_opacity times the base colour's alpha and the vertex colour's, unless the
    // graph drives it.
    if ( isVisibilityQuery ) {
        float coverage = material.mEmission.w * textures.Sample( MaterialMapBaseColor, GetMaterialTexture( material, MaterialMapBaseColor ) ).a * color.a;
        surface.mAlpha = saturate( ( graph.mMask & GraphOpacity ) != 0 ? graph.mColorOpacity.a : coverage );
        surface.mOpenPbr.mOpacity = surface.mAlpha;
        return surface;
    }

    MaterialVolume volume = LoadMaterialVolume( material );
    OpenPbrPoint p = ResolveOpenPbrPoint( material, LoadMaterialLayers( material ), volume, textures, color );
    if ( kPathMeasuredConductor && volume.mConductorEta.w != 0.0 ) {
        surface.mHasMeasuredConductor = true;
        surface.mConductorEta = volume.mConductorEta.xyz;
        surface.mConductorK = volume.mConductorK.xyz;
    }
    if ( hasCheckerboard && detail.mCheckerboardColorA.w != 0.0 ) {
        // Integrate cells over the pixel instead of relying on a few random
        // point samples to resolve an arbitrarily high-frequency checkerboard.
        p.mBaseColor *= CheckerboardColor( surface.mPosition, abs( worldDx ) + abs( worldDy ), surface.mGeometricNormal, detail.mCheckerboardColorA,
            detail.mCheckerboardColorB, detail.mCheckerboardOffset );
    }
    if ( HasMaterialFeature( material, MaterialFeatureColorGradient ) ) {
        ColorGradientSettings gradient = LoadMaterialColorGradient( material );
        float coordinate = GetColorGradientCoordinate( gradient, uv.xy, surface.mPosition, 0.0, 0.0, 0.0, 0.0 );
        p.mBaseColor *= lerp( float3( 1.0 ), EvaluateColorGradient( gradient, coordinate ).rgb, gradient.mRange.z );
    }
    ApplyOpenPbrGraph( p, graph );
    if ( ( flags & MaterialEmissionFollowsExposureBit ) != 0 ) {
        p.mEmission *= Parameters.mUnlitLight;
    }
    if ( kPathDrawn && surface.mModel == SurfaceModelAnime ) {
        ApplyRayLens( p, material, textures, edge1, edge2, uvB - uvA, uvC - uvA, graphNormal, toEye );
    }
    surface.mAlpha = p.mOpacity;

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

    if ( hasHeightTangentFrame && detail.mHeightMapping.z != 0.0 ) {
        surface.mNormal = HeightBumpNormal( GetMaterialTexture( uint( heightTexture ) ), GetMaterialSampler(),
            heightUV, surface.mNormal, heightDu, heightDv, detail.mHeightMapping.x );
    }

    // The coat's own normal map ( geometry_coat_normal ) bends the interpolated normal, not the base's map.
    float3 interpolatedNormal = surface.mNormal;
    surface.mNormal = ApplyRayNormalMap( material, textures, MaterialMapNormal, material.mNormalScale, surface.mNormal,
                                         edge1, edge2, uvB - uvA, uvC - uvA, winding );
    if ( kPathCoat && GetMaterialTexture( material, MaterialMapCoatNormal ) >= 0 ) {
        surface.mCoatNormal = ApplyRayNormalMap( material, textures, MaterialMapCoatNormal, LoadMaterialLayers( material ).mCoat.w,
                                                 interpolatedNormal, edge1, edge2, uvB - uvA, uvC - uvA, winding );
    }
    else if ( p.mIrisWeight > 0.0 ) {
        surface.mCoatNormal = interpolatedNormal;// the cornea's; the normal below is the iris's
    }

    if ( ( graph.mMask & GraphNormal ) != 0 ) {
        surface.mNormal = normalize( graph.mNormal.xyz );
        if ( dot( surface.mNormal, surface.mGeometricNormal ) < 0 ) {
            surface.mNormal = -surface.mNormal;
        }
    }

    surface.mOpenPbr = p;
    surface.mIOR = p.mSpecularIor;
    surface.mEmission = p.mEmission;

    if ( kPathWater && IsTracedWater( placement ) ) {
        GetWorldFootprint( surface.mPosition, surface.mGeometricNormal, toEye, worldDx, worldDy );
        ApplyTracedWater( surface, LoadTracedWater( placement ), indices, weights, worldDx, worldDy );
    }

    uint refused = ( flags >> MaterialDecalRefusedShift ) & MaterialDecalRefusedMask;
    ApplyRayDecals( surface, placement.mDecalLayers, kDecalChannelAll & ~refused, toEye, worldDx, worldDy );

    if ( kPathWeather && !IsTracedWater( placement ) && surface.mModel != SurfaceModelUnlit ) {
        ApplyRayWeather( surface, material.mPorosity );
    }

    // Anisotropic lobes stretch along dP/du of the first UV set, turned by the specular rotation;
    // the coat turns from it by its own ( MakeSurfaceOpenPbrInputs ).
    if ( kPathAnisotropy && ( surface.mOpenPbr.mSpecularAnisotropy > 0.0 || surface.mOpenPbr.mCoatAnisotropy > 0.0 ) ) {
        float3 tangent = GetTextureTangent( edge1, edge2, uvB.xy - uvA.xy, uvC.xy - uvA.xy, surface.mNormal );
        float angle = kTwoPi * surface.mOpenPbr.mSpecularRotation;
        surface.mTangent = cos( angle ) * tangent + sin( angle ) * cross( surface.mNormal, tangent );
    }

    // The medium a solid transmissive object encloses.
    if ( isSolidVolume && surface.mOpenPbr.mTransmissionWeight > 0.0 ) {
        GetOpenPbrMedium( surface.mOpenPbr, surface.mAbsorption, surface.mScattering );
        surface.mAnisotropy = surface.mOpenPbr.mTransmissionScatterAnisotropy;
    }

    // Unlit surfaces emit their colour and do not scatter.
    if ( surface.mModel == SurfaceModelUnlit ) {
        surface.mEmission += surface.mOpenPbr.mBaseColor * Parameters.mUnlitLight;
        surface.mIsEmissionOnly = true;
    }
    return surface;
}

// Offsets a new ray's origin along the geometric normal, to the side the ray
// leaves through, by the position's error bound (PBRT OffsetRayOrigin), so it
// cannot re-hit its own triangle. The shading normal is unaffected.
//
// Light leaves a tube of hair on any side, so a ray starts just outside it, on the side it leaves to.
static const float kFibreClearance = 1.05;

float3 GetOffsetRayOrigin( Surface surface, float3 direction ) {
    if ( surface.mFibre.w > 0.0 ) {
        float3 heading = normalize( direction );
        float3 outward = heading - surface.mFibre.xyz * dot( surface.mFibre.xyz, heading );
        outward = dot( outward, outward ) > kMinShadingVectorLengthSquared ? normalize( outward ) : surface.mGeometricNormal;
        return OffsetRayOrigin( surface.mPosition + outward * ( surface.mFibre.w * kFibreClearance ), surface.mPositionError, outward, direction );
    }

    return OffsetRayOrigin( surface.mPosition, surface.mPositionError, surface.mGeometricNormal, direction );
}

#if defined( MKT_SHADER_EXECUTION_REORDERING ) && !defined( MKT_PATH_COMPUTE ) && defined( MKT_SUPPORT_D3D12 )
void LoadHitAttributes( HitObject hitObject, out BuiltInTriangleIntersectionAttributes attributes ) {
    __intrinsic_asm "($0).GetAttributes($1)";
}
#endif

// Trace into a hit object, reorder, then read the triangle in ray generation. This keeps SER
// without invoking a separate closest-hit or miss shader for surface rays.
// https://github.com/nvpro-samples/vk_gltf_renderer/blob/eca1c838ab42d35b8a87cb6fb84f57fa78a13681/shaders/raytracer_interface.h.slang#L207-L229
static const uint kReorderHintBits = 16;

// One-sided surfaces are open from behind. Instances of the others turn culling off
// ( RayTracingModule::AppendInstance ), so the test is the hardware's.
static const uint kSurfaceRayFlags = RAY_FLAG_CULL_BACK_FACING_TRIANGLES;

#if defined( MKT_SHADER_EXECUTION_REORDERING ) && !defined( MKT_PATH_COMPUTE )
BuiltInTriangleIntersectionAttributes GetHitAttributes( HitObject hitObject ) {
#if defined( MKT_SUPPORT_D3D12 )
    // Slang writes the call as DXR 1.2's preview had it; since then the attributes are an output parameter.
    // https://github.com/microsoft/hlsl-specs/blob/main/proposals/0027-shader-execution-reordering.md
    BuiltInTriangleIntersectionAttributes attributes;
    LoadHitAttributes( hitObject, attributes );
    return attributes;
#else
    return hitObject.GetAttributes<BuiltInTriangleIntersectionAttributes>();
#endif
}
#endif

void TraceSurfaceRay( RayDesc ray, uint instances, inout Hit hit ) {
#if defined( MKT_PATH_COMPUTE )
    TraceInlineRay( ray, kSurfaceRayFlags, instances, hit );
#elif defined( MKT_SHADER_EXECUTION_REORDERING )
    RaytracingAccelerationStructure scene = OpenRayScene( Parameters.mScene );
    HitObject hitObject = HitObject::TraceRay( scene, kSurfaceRayFlags, instances, kSurfaceHitGroupOffset, kGeometryHitGroupStride,
        kSurfaceMissShaderIndex, ray, hit );

#if defined( MKT_SUPPORT_VULKAN )
    // Match vk_gltf_renderer on Vulkan. Let the driver use the hit object alone as the key.
    ReorderThread( hitObject );
#else
    // DXR also groups rays by the material in the instance's custom index. Zero denotes a miss.
    uint hint = hitObject.IsHit() ? hitObject.GetInstanceID() + 1u : 0u;
    ReorderThread( hitObject, hint, kReorderHintBits );
#endif

    if ( !hitObject.IsHit() ) {
        hit.mDistance = RAY_MISS_DISTANCE;
        return;
    }

    // As PathTracing_ClosestHit names a hit: the instance's first global triangle plus the BLAS's.
    // The hit's distance is DXR 1.2's RayTCurrent; SPIR-V's hit object ends its ray there.
    uint instance = hitObject.GetInstanceIndex();
    InstanceRecord record = LoadInstanceRecord( instance );

#if defined( MKT_CLUSTER_RAYS )
    // Only a hit shader learns the cluster: Slang has no way to ask an SPV_EXT_shader_invocation_reorder hit object yet.
    if ( IsClusterInstance( record ) ) {
        HitObject::Invoke( scene, hitObject, hit );
        return;
    }
#endif

#if defined( MKT_SUPPORT_D3D12 )
    hit.mDistance = hitObject.GetRayTCurrent();
#else
    hit.mDistance = hitObject.GetRayDesc().TMax;
#endif
    hit.mTriangle = GetHitTriangle( record, hitObject.GetPrimitiveIndex(), 0 );
    hit.mInstance = instance;
    if ( IsTubeInstance( record ) ) {
        hit.mBarycentrics = GetTubeCoordinates( record, hit.mTriangle, ray.Origin, ray.Direction, hit.mDistance );
        return;
    }

    hit.mBarycentrics = GetHitAttributes( hitObject ).barycentrics;
#else
    TraceRay( OpenRayScene( Parameters.mScene ), kSurfaceRayFlags, instances, kSurfaceHitGroupOffset, kGeometryHitGroupStride, kSurfaceMissShaderIndex, ray, hit );
#endif
}

#if defined( MKT_INLINE_RAY_QUERIES )
// The closest triangle along a ray, traced inline ( RayQuery ): no hit shader runs and no payload
// crosses the pipeline. The compute variant ( MKT_PATH_COMPUTE ) traces every ray with it. Coverage is
// tested by IntersectSurface, so a non-opaque candidate is committed as it comes, and the query keeps
// the nearest.
void TraceInlineRay( RayDesc ray, uint flags, uint instances, inout Hit hit ) {
    RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> query;
    query.TraceRayInline( OpenRayScene( Parameters.mScene ), flags, instances, ray );

    while ( query.Proceed() ) {
        if ( query.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE ) {
            query.CommitNonOpaqueTriangleHit();
        }
    }

    if ( query.CommittedStatus() == COMMITTED_NOTHING ) {
        return;
    }

    // As PathTracing_ClosestHit names a hit: the instance's first global triangle plus the BLAS's.
    uint instance = query.CommittedInstanceIndex();
    InstanceRecord record = LoadInstanceRecord( instance );
    hit.mDistance = query.CommittedRayT();
#if defined( MKT_CLUSTER_RAYS )
    hit.mTriangle = GetHitTriangle( record, query.CommittedPrimitiveIndex(), query.CommittedClusterID() );
#else
    hit.mTriangle = GetHitTriangle( record, query.CommittedPrimitiveIndex(), 0 );
#endif
    hit.mInstance = instance;

    if ( IsTubeInstance( record ) ) {
        hit.mBarycentrics = GetTubeCoordinates( record, hit.mTriangle, ray.Origin, ray.Direction, hit.mDistance );
        return;
    }

    hit.mBarycentrics = query.CommittedTriangleBarycentrics();
}
#endif

// Whether a ray along direction passes a surface it met at distance: from behind a one-sided one, or
// where masked and blended surfaces do not cover the ray.
//
// Stochastic alpha ( PBRT 7.1.1 ): a blended surface stops the ray with probability alpha, decided by a
// hash of the ray and the hit distance rather than a sampler dimension.
bool IsSurfaceOpen( Surface surface, float3 origin, float3 direction, float distance, bool useDeterministicAlphaCoverage ) {
    bool isBackFace = dot( surface.mGeometricNormal, direction ) > 0.0;
    if ( !surface.mIsDoubleSided && !surface.mIsAreaLight && isBackFace ) {
        return true;
    }
    if ( surface.mAlphaMode == kAlphaModeMask ) {
        return surface.mAlpha < surface.mCutoff;
    }
    if ( surface.mAlphaMode == kAlphaModeBlend && surface.mAlpha < 1.0 - kAlphaOpaqueTolerance ) {
        return useDeterministicAlphaCoverage ? surface.mAlpha < kDeterministicAlphaThreshold : HashFloat( origin, direction, distance ) >= surface.mAlpha;
    }
    return false;
}

// The same, and whether a ray from a drawn character passes her own body.
bool IsSurfacePassed( Surface surface, float3 origin, float3 direction, float distance, bool useDeterministicAlphaCoverage ) {
    if ( IsSurfaceOpen( surface, origin, direction, distance, useDeterministicAlphaCoverage ) ) {
        return true;
    }

    return kPathDrawn && surface.mModel == SurfaceModelAnime && PassesDrawnSurface( surface, distance );
}

// Closest usable hit along a ray: candidate hits are filtered by alpha coverage
// (stochastic or deterministic) and, on request, translucent surfaces are skipped.
// Whether a blended surface was met since the caller cleared it: with another random number the same ray
// may end elsewhere, so what it found belongs to that number alone.
static bool gHasPassedTranslucency = false;

bool IntersectSurface( float3 origin, float3 direction, float maximum, inout PathSampler random, out Surface surface, out Hit hit,
    bool shouldSkipTranslucentSurfaces = false, bool isVisibilityQuery = false, bool useDeterministicAlphaCoverage = false ) {
    RayDesc ray = { origin, 0.0, direction, maximum };
    surface = ( Surface )0;
    hit = ( Hit )0;
    uint instances = isVisibilityQuery ? RAY_ALL_INSTANCES : RAY_VISIBLE_INSTANCES;

    // Engine adapter: retry nearest hits to implement glTF sidedness and coverage
    // on opaque BLASes. Advancing one representable t avoids skipping thin layers.
    static const uint kMaxAlphaCoverageLayers = 128u;
    for ( uint layer = 0; layer < kMaxAlphaCoverageLayers; ++layer ) {
        hit.mDistance = RAY_MISS_DISTANCE;
#if defined( MKT_INLINE_RAY_QUERIES )
        if ( isVisibilityQuery ) {
            TraceInlineRay( ray, kSurfaceRayFlags, instances, hit );
        }
        else {
            TraceSurfaceRay( ray, instances, hit );
        }
#else
        TraceSurfaceRay( ray, instances, hit );
#endif
        if ( hit.mDistance < 0.0 ) {
            return false;
        }

        surface = EvaluateSurface( hit.mInstance, hit.mTriangle, hit.mBarycentrics, isVisibilityQuery, -direction );
        bool isBackFace = dot( surface.mGeometricNormal, direction ) > 0.0;
        surface.mIsFrontFace = !isBackFace;
        bool isTranslucentSurface = surface.mAlphaMode == kAlphaModeBlend && surface.mAlpha < 1.0 - kAlphaOpaqueTolerance;
        bool shouldRejectIntersection = ( shouldSkipTranslucentSurfaces && isTranslucentSurface ) ||
                                        IsSurfacePassed( surface, origin, direction, hit.mDistance, useDeterministicAlphaCoverage );
        gHasPassedTranslucency = gHasPassedTranslucency || isTranslucentSurface;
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

// What a shadow ray finds between its ends.
struct RayObstacles {
    bool mIsBlocked;     // by a surface light does not pass
    bool mCrossesVolume; // a glass or skin body's boundary, which blocks unless its interior matches the outside
    float mDistance;     // to one of them, not always the nearest
};

// Shadow rays need any obstacle, not the nearest: the search ends at the first solid triangle, and only
// surfaces with holes, blending or an interior are looked at.
RayObstacles FindObstacles( float3 origin, float3 direction, float maximum, inout PathSampler random ) {
    RayObstacles obstacles = { false, false, maximum };
#if defined( MKT_INLINE_RAY_QUERIES )
    RayDesc ray = { origin, 0.0, direction, maximum };
    RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> query;

    // Solid triangles end the search unseen, but a drawn character has to be told from a wall.
    uint flags = kSurfaceRayFlags | ( kPathDrawn && gDrawnReach > 0.0 ? RAY_FLAG_FORCE_NON_OPAQUE : RAY_FLAG_NONE );
    query.TraceRayInline( OpenRayScene( Parameters.mScene ), flags, RAY_ALL_INSTANCES, ray );

    while ( query.Proceed() ) {
        if ( query.CandidateType() != CANDIDATE_NON_OPAQUE_TRIANGLE ) {
            continue;
        }

        uint instance = query.CandidateInstanceIndex();
#if defined( MKT_CLUSTER_RAYS )
        uint triangle = GetHitTriangle( LoadInstanceRecord( instance ), query.CandidatePrimitiveIndex(), query.CandidateClusterID() );
#else
        uint triangle = GetHitTriangle( LoadInstanceRecord( instance ), query.CandidatePrimitiveIndex(), 0 );
#endif
        Surface surface = EvaluateSurface( instance, triangle, query.CandidateTriangleBarycentrics(), true, -direction );
        if ( IsSurfacePassed( surface, origin, direction, query.CandidateTriangleRayT(), false ) ) {
            continue;
        }

        if ( surface.mIsSolidVolume ) {
            obstacles.mCrossesVolume = true;
            obstacles.mDistance = query.CandidateTriangleRayT();
        }
        else {
            query.CommitNonOpaqueTriangleHit();
        }
    }

    obstacles.mIsBlocked = query.CommittedStatus() != COMMITTED_NOTHING;
    obstacles.mDistance = obstacles.mIsBlocked ? query.CommittedRayT() : obstacles.mDistance;
#else
    for ( uint crossing = 0; crossing < kPathBoundaryCrossingLimit; ++crossing ) {
        Surface surface;
        Hit hit;
        if ( !IntersectSurface( origin, direction, maximum, random, surface, hit, false, true ) ) {
            break;
        }
        obstacles.mDistance = hit.mDistance;
        if ( !surface.mIsSolidVolume ) {
            obstacles.mIsBlocked = true;
            break;
        }

        obstacles.mCrossesVolume = true;
        float3 next = GetOffsetRayOrigin( surface, direction );
        maximum -= dot( next - origin, direction );
        origin = next;
        if ( maximum <= 0.0 ) {
            break;
        }
    }
#endif
    return obstacles;
}

bool IsRayClear( float3 origin, float3 direction, float maximum, inout PathSampler random ) {
    RayObstacles obstacles = FindObstacles( origin, direction, maximum, random );
    return !obstacles.mIsBlocked && !obstacles.mCrossesVolume;
}

// The endpoints and origin offset use the same geometry convention as transport continuation.
bool IsDirectionVisible( Surface surface, float3 direction, float maximum, inout PathSampler random ) {
    return IsRayClear( GetOffsetRayOrigin( surface, direction ), direction, maximum, random );
}

bool IsSurfaceConnectionVisible( Surface surface, float3 target, inout PathSampler random ) {
    float3 origin = GetOffsetRayOrigin( surface, target - surface.mPosition );
    float3 delta = target - origin;
    float distance = length( delta );
    if ( distance <= 0.0 ) {
        return false;
    }

    return IsRayClear( origin, delta / distance, NextFloat( distance, false ), random );
}

bool IsSurfaceConnectionVisible( Surface surface, Surface light, inout PathSampler random ) {
    // PBRT's SpawnRayTo offsets both ends before constructing a connection ray.
    // https://pbr-book.org/4ed/Shapes/Managing_Rounding_Error
    return IsSurfaceConnectionVisible( surface, GetOffsetRayOrigin( light, surface.mPosition - light.mPosition ), random );
}
