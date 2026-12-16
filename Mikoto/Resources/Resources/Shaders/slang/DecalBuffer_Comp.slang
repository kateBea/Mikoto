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

// The DBuffer pass ( base/DecalBuffer_Helpers ): one lane per pixel of the depth prepass. The pixel's
// position comes back from depth, its geometric normal and footprint from its neighbours, its decal
// layers from the prepass colour's alpha. The material decals binned into its cluster are evaluated
// in sort order: each decal's surface material runs with the decal's UVs as its UV sets, the box as
// its object space and the receiver's normal, and the result composes into the pixel's entry.
//
// A DBuffer mesh decal over the pixel ( base/DecalMeshId_Helpers ) composes last. Its triangle comes
// back as the visibility-buffer resolve rebuilds one: the corners skinned, the pixel's barycentrics
// with their screen derivatives from the three clip positions, the attributes interpolated with them
// ( Burns and Hunt, "The Visibility Buffer", JCGT 2013 ). It changes the surface only where it lies on
// it: a mesh decal hovering in front of the surface beneath changes nothing.
//
// Decal materials read the metallic-roughness workflow: base colour, normal, metallic-roughness,
// occlusion and emissive maps with their factors, and the material graph, whose outputs replace them.

#pragma once

#include "base/Animation_Helpers.slang"
#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/ClusteringLights_Helpers.slang"
#include "base/DecalBuffer_Helpers.slang"
#include "base/DecalMeshId_Helpers.slang"
#include "base/Geometry_Helpers.slang"
#include "base/Material_Helpers.slang"
#include "base/MaterialGraph_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "base/ShaderConstants.slang"
#include "base/VisibilityBuffer_Helpers.slang"

struct DecalBufferParams {
    uint64_t mFrame;
    uint64_t mCamera;
    uint64_t mScene;    // the geometry scene: DBuffer mesh decals
    uint mDepth;        // the prepass depth
    uint mReceivers;    // the prepass colour: decal layers in alpha
    uint mMeshDecalIds; // the DBuffer mesh decal over each pixel
    uint mSampler;
};

MKT_DECLARE_PUSH_CONSTANT( DecalBufferParams, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures2D;
MKT_DECLARE_TEXTURE_SRV( Texture2D<uint2> ) meshDecalIds;
MKT_DECLARE_SAMPLERS samplers;

// How far a mesh decal may lie from the surface it changes: 5 mm, plus 0.5% of the view distance
// for the depth buffer's precision, which falls with distance.
static const float kMeshDecalSurfaceGap = 5e-3;
static const float kMeshDecalRelativeGap = 5e-3;

// Where a decal material is evaluated: its UV sets with their screen footprints, and the surface.
struct DecalMaterialPoint {
    DecalUv mUv0;
    DecalUv mUv1;
    float3 mPosition;
    float3 mPositionDx;
    float3 mPositionDy;
    float3 mNormal;// what the graph sees and the normal map perturbs
    float4 mVertexColor;
};

// A decal material's values at a point.
struct DecalMaterialSample {
    float4 mBaseColor;// rgb, a the opacity
    float3 mNormal;   // world space with mWorldNormal, tangent space otherwise
    bool mWorldNormal;// the graph wrote the normal
    float mRoughness;
    float mMetallic;
    float mOcclusion;
    float3 mEmission;
};

DecalUv SelectDecalUv( DecalMaterialPoint point, int set ) {
    return set == 0 ? point.mUv0 : point.mUv1;
}

float4 SampleDecalMaterialMap( MaterialParameters material, int index, uint map, DecalUv coordinates, SamplerState sampler ) {
    return textures2D[NonUniformResourceIndex( index )].SampleGrad( sampler, GetMaterialTextureUV( material, map, coordinates.mUv ),
        GetMaterialTextureGradient( material, map, coordinates.mDx ), GetMaterialTextureGradient( material, map, coordinates.mDy ) );
}

MaterialGraphInputs GetDecalGraphInputs( DecalMaterialPoint point ) {
    MaterialGraphInputs input = GetSurfaceGraphInputsGrad( point.mUv0.mUv, point.mPosition, point.mNormal, point.mVertexColor,
        point.mUv0.mDx, point.mUv0.mDy, point.mPositionDx, point.mPositionDy, float3( 0.0 ), float3( 0.0 ) );
    input.mUV1 = point.mUv1.mUv;
    return input;
}

// The graph runs on graphInput, whose object space the caller has set.
DecalMaterialSample EvaluateDecalMaterial( MaterialParameters material, DecalMaterialPoint point, MaterialGraphInputs graphInput,
    SamplerState sampler ) {
    MaterialGraphResult graph = EvaluateMaterialGraph( material.mGraph, graphInput, sampler );
    ApplySurfaceGraphFactors( material, graph );
    graph.mMask &= material.mGraph.mConnectedMask;

    DecalMaterialSample result;
    result.mBaseColor = material.mBaseColorFactor;
    if ( material.mAlbedoIndex != INVALID_TEXTURE_INDEX ) {
        result.mBaseColor *= SRGBtoLINEAR( SampleDecalMaterialMap( material, material.mAlbedoIndex, MaterialMapBaseColor,
            SelectDecalUv( point, material.mBaseColorTextureSet ), sampler ) );
    }

    result.mBaseColor = ApplyMaterialGraphColor( result.mBaseColor, graph );
    if ( ( graph.mMask & GraphOpacity ) != 0 ) {
        result.mBaseColor.a = graph.mColorOpacity.a;
    }

    result.mRoughness = material.mRoughnessFactor;
    result.mMetallic = material.mMetallicFactor;
    if ( material.mMetallicRoughnessIndex != INVALID_TEXTURE_INDEX ) {
        float4 metallicRoughness = SampleDecalMaterialMap( material, material.mMetallicRoughnessIndex, MaterialMapMetallicRoughness,
            SelectDecalUv( point, material.mMetallicRoughnessTextureSet ), sampler );
        result.mRoughness *= ( graph.mMask & GraphRoughness ) != 0 ? 1.0 : metallicRoughness.g;
        result.mMetallic *= ( graph.mMask & GraphMetallic ) != 0 ? 1.0 : metallicRoughness.b;
    }

    result.mOcclusion = material.mAoIndex != INVALID_TEXTURE_INDEX
        ? SampleDecalMaterialMap( material, material.mAoIndex, MaterialMapOcclusion, SelectDecalUv( point, material.mOcclusionTextureSet ), sampler ).r
        : 1.0;

    result.mEmission = material.mEmissiveFactor.rgb * material.mEmissiveStrength;
    if ( material.mEmissiveIndex != INVALID_TEXTURE_INDEX ) {
        result.mEmission *= SRGBtoLINEAR( SampleDecalMaterialMap( material, material.mEmissiveIndex, MaterialMapEmissive,
            SelectDecalUv( point, material.mEmissiveTextureSet ), sampler ) ).rgb;
    }

    // A graph normal is in world space already; a normal map is tangent space, for the caller's frame.
    result.mWorldNormal = ( graph.mMask & GraphNormal ) != 0;
    if ( result.mWorldNormal ) {
        result.mNormal = normalize( graph.mNormal.xyz );
        return result;
    }

    result.mNormal = float3( 0.0, 0.0, 1.0 );
    if ( material.mNormalIndex != INVALID_TEXTURE_INDEX ) {
        result.mNormal = SampleDecalMaterialMap( material, material.mNormalIndex, MaterialMapNormal,
            SelectDecalUv( point, material.mNormalTextureSet ), sampler ).xyz * 2.0 - 1.0;
        result.mNormal.xy *= material.mNormalScale;
    }

    return result;
}

// Composes one decal into the pixel's entry: the channels it writes, at its weight. Colour takes
// its own weight, which carries the decal's colour factor.
void ComposeDecalSample( inout DecalBufferEntry entry, uint writes, DecalMaterialSample sample, float3 color, float3 normal,
    float weight, float colorWeight ) {
    if ( ( writes & kDecalChannelColor ) != 0 ) {
        entry.mColor = ComposeDecalLayer( entry.mColor, color, colorWeight );
    }

    if ( ( writes & kDecalChannelNormal ) != 0 ) {
        entry.mNormal = ComposeDecalLayer( entry.mNormal, normal, weight );
    }

    if ( ( writes & kDecalChannelRoughness ) != 0 ) {
        entry.mSurface.xy = ComposeDecalLayer( entry.mSurface.xy, sample.mRoughness, weight );
    }

    if ( ( writes & kDecalChannelMetallic ) != 0 ) {
        entry.mSurface.zw = ComposeDecalLayer( entry.mSurface.zw, sample.mMetallic, weight );
    }

    if ( ( writes & kDecalChannelOcclusion ) != 0 ) {
        entry.mOcclusion *= lerp( 1.0, sample.mOcclusion, weight );
    }

    if ( ( writes & kDecalChannelEmission ) != 0 ) {
        entry.mEmission += sample.mEmission * weight;
    }
}

void ApplyBoxDecal( inout DecalBufferEntry entry, DecalFrame frame, DecalRecord decal, DecalReceiver receiver, SamplerState sampler ) {
    float3 p = DecalTransformPoint( decal, receiver.mPosition );
    if ( any( abs( p ) > 0.5 ) ) {
        return;
    }

    float weight = GetDecalWeight( decal, receiver, p );
    if ( weight < kDecalMinWeight ) {
        return;
    }

    // Both UV sets are the decal's; the box is the object space ( unit coordinates from -1/2 to 1/2 ).
    DecalMaterialPoint point;
    point.mUv0 = GetDecalUv( decal, receiver, p );
    point.mUv1 = point.mUv0;
    point.mPosition = receiver.mPosition;
    point.mPositionDx = receiver.mPositionDx;
    point.mPositionDy = receiver.mPositionDy;
    point.mNormal = receiver.mGeometricNormal;
    point.mVertexColor = float4( 1.0 );

    MaterialParameters material = ( ( BufferReference<MaterialParameters> )frame.mMaterials )[decal.mMaterial];
    MaterialGraphInputs graphInput = GetDecalGraphInputs( point );

    if ( MaterialGraphReadsObjectSpace( material.mGraph ) ) {
        float3 axisX = decal.mHalfAxes[0].xyz * 2.0;
        float3 axisY = decal.mHalfAxes[1].xyz * 2.0;
        float3 axisZ = decal.mHalfAxes[2].xyz * 2.0;
        SetMaterialGraphObjectToWorld( graphInput, float4x4( float4( axisX.x, axisY.x, axisZ.x, decal.mCenter.x ),
            float4( axisX.y, axisY.y, axisZ.y, decal.mCenter.y ), float4( axisX.z, axisY.z, axisZ.z, decal.mCenter.z ), float4( 0.0, 0.0, 0.0, 1.0 ) ) );
    }

    DecalMaterialSample sample = EvaluateDecalMaterial( material, point, graphInput, sampler );

    weight *= saturate( sample.mBaseColor.a );
    if ( weight < kDecalMinWeight ) {
        return;
    }

    // A normal map is tangent space in the decal's frame.
    float3 normal = sample.mWorldNormal ? sample.mNormal : ProjectDecalNormal( decal, receiver.mGeometricNormal, sample.mNormal );
    ComposeDecalSample( entry, decal.mFlags, sample, sample.mBaseColor.rgb * decal.mTint.rgb, normal, weight, weight * decal.mFactors.x );
}

// A UV set under the material's UV transform ( scale, offset ), with its screen derivatives.
DecalUv GetMeshDecalUv( VisibilityFloat2 uv, float4 transform ) {
    DecalUv result;
    result.mUv = uv.mValue * transform.xy + transform.zw;
    result.mDx = uv.mDdx * transform.xy;
    result.mDy = uv.mDdy * transform.xy;
    return result;
}

// A tangent-space normal in the cotangent frame of the mesh's UVs ( Schüler, "Normal Mapping Without
// Precomputed Tangents", ShaderX5 2006 ); degenerate UVs keep the normal.
float3 PerturbMeshDecalNormal( float3 normal, float3 detail, DecalUv uv, float3 positionDx, float3 positionDy ) {
    float3 tangent = positionDx * uv.mDy.y - positionDy * uv.mDx.y;
    if ( dot( tangent, tangent ) <= 0.0 ) {
        return normal;
    }

    tangent = normalize( tangent );
    float3 bitangent = -normalize( cross( normal, tangent ) );
    return normalize( detail.x * tangent + detail.y * bitangent + detail.z * normal );
}

void ApplyMeshDecal( inout DecalBufferEntry entry, uint slot, uint triangle, DecalReceiver receiver, CameraInfo camera, uint2 pixel,
    float2 dimensions, SamplerState sampler ) {
    GeometrySceneRecord scene = LoadGeometryScene( parameters.mScene );
    GeometryInstance mesh = LoadGeometryInstance( scene, slot );
    uint3 corners = LoadGeometryTriangle( mesh, triangle );

    float3 worlds[3];
    float3 normals[3];
    float2 uv0s[3];
    float2 uv1s[3];
    float4 colors[3];
    float4 clips[3];

    for ( uint corner = 0; corner < 3; ++corner ) {
        VertexDescription vertex = PullShadingVertex( mesh, corners[corner] );
        SkinningResult skinned = ApplySkinning( vertex, mesh );

        worlds[corner] = skinned.mPosition.xyz;
        normals[corner] = skinned.mNormal;
        uv0s[corner] = vertex.mUv0;
        uv1s[corner] = vertex.mUv1;
        colors[corner] = vertex.mColor;
        // The clip position DecalMeshId_Vert rasterized, so the barycentrics match its triangle.
        clips[corner] = CameraClipPositionTowardEye( skinned.mPosition, camera, kMeshDecalRelativePull, kMeshDecalMinimumPull );
    }

    float2 pixelNdc = ( float2( pixel ) + 0.5 ) / dimensions * float2( 2.0, -2.0 ) + float2( -1.0, 1.0 );
    VisibilityBarycentrics barycentrics = GetVisibilityBarycentrics( clips[0], clips[1], clips[2], pixelNdc, dimensions );
    VisibilityFloat3 world = InterpolateVisibility( barycentrics, worlds[0], worlds[1], worlds[2] );

    float gap = distance( world.mValue, receiver.mPosition );
    if ( gap > kMeshDecalSurfaceGap + kMeshDecalRelativeGap * distance( receiver.mViewPosition, receiver.mPosition ) ) {
        return;
    }

    MaterialParameters material = ( ( BufferReference<MaterialParameters> )scene.mMaterials )[mesh.mMaterialIndex];
    bool front = MaterialFrontFacing( mesh.mFaceFlags, IsVisibilityFrontFacing( worlds[0], worlds[1], worlds[2], receiver.mViewPosition ) );
    float3 normal = normalize( InterpolateVisibility( barycentrics, normals[0], normals[1], normals[2] ).mValue );

    DecalMaterialPoint point;
    point.mUv0 = GetMeshDecalUv( InterpolateVisibility( barycentrics, uv0s[0], uv0s[1], uv0s[2] ), material.mUvTransform );
    point.mUv1 = GetMeshDecalUv( InterpolateVisibility( barycentrics, uv1s[0], uv1s[1], uv1s[2] ), material.mUvTransform );
    point.mPosition = world.mValue;
    point.mPositionDx = world.mDdx;
    point.mPositionDy = world.mDdy;
    point.mNormal = front ? normal : -normal;
    point.mVertexColor = InterpolateVisibility( barycentrics, colors[0], colors[1], colors[2] ).mValue;

    MaterialGraphInputs graphInput = GetDecalGraphInputs( point );
    SetSurfaceGraphPlacement( graphInput, material.mGraph, parameters.mScene, slot );
    DecalMaterialSample sample = EvaluateDecalMaterial( material, point, graphInput, sampler );

    // Vertex colour tints and fades the decal, as it does the blended mesh decal.
    float weight = saturate( sample.mBaseColor.a * point.mVertexColor.a );
    if ( weight < kDecalMinWeight ) {
        return;
    }

    float3 decalNormal = sample.mWorldNormal ? sample.mNormal
        : PerturbMeshDecalNormal( point.mNormal, sample.mNormal, SelectDecalUv( point, material.mNormalTextureSet ), world.mDdx, world.mDdy );
    ComposeDecalSample( entry, GetGeometryDecalMeshChannels( mesh.mFlags ), sample, sample.mBaseColor.rgb * point.mVertexColor.rgb,
        decalNormal, weight, weight );
}

// The world position at a pixel: NDC from the pixel centre and the ordinary-Z depth.
float3 GetPixelWorldPosition( CameraInfo camera, int2 pixel, float depth, float2 dimensions ) {
    float2 uv = ( float2( pixel ) + 0.5 ) / dimensions;
    float2 ndc = uv * float2( 2.0, -2.0 ) + float2( -1.0, 1.0 );
    float4 world = mul( camera.mInverseViewProjection, float4( ndc, depth, 1.0 ) );
    return world.xyz / world.w;
}

// The neighbour on the side whose depth is closer, so the footprint does not span a silhouette.
float3 GetNeighbourStep( CameraInfo camera, int2 pixel, int2 step, float depth, float3 position, float2 dimensions ) {
    int2 limit = int2( dimensions ) - 1;
    int2 ahead = clamp( pixel + step, int2( 0 ), limit );
    int2 behind = clamp( pixel - step, int2( 0 ), limit );
    float depthAhead = textures2D[parameters.mDepth].Load( int3( ahead, 0 ) ).r;
    float depthBehind = textures2D[parameters.mDepth].Load( int3( behind, 0 ) ).r;

    if ( abs( depthAhead - depth ) <= abs( depthBehind - depth ) && depthAhead < 1.0 ) {
        return GetPixelWorldPosition( camera, ahead, depthAhead, dimensions ) - position;
    }

    return position - GetPixelWorldPosition( camera, behind, depthBehind, dimensions );
}

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    DecalFrame frame = LoadDecalFrame( parameters.mFrame );
    uint2 pixel = thread.xy;

    if ( any( pixel >= uint2( frame.mBufferWidth, frame.mBufferHeight ) ) || frame.mDecalBuffer == 0 ) {
        return;
    }

    DecalBufferEntry entry = MakeEmptyDecalBufferEntry();
    float depth = textures2D[parameters.mDepth].Load( int3( pixel, 0 ) ).r;

    if ( depth >= 1.0 ) {
        StoreDecalBufferEntry( frame, pixel, entry );
        return;
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float2 dimensions = float2( frame.mBufferWidth, frame.mBufferHeight );
    float3 position = GetPixelWorldPosition( camera, int2( pixel ), depth, dimensions );
    float3 dx = GetNeighbourStep( camera, int2( pixel ), int2( 1, 0 ), depth, position, dimensions );
    float3 dy = GetNeighbourStep( camera, int2( pixel ), int2( 0, 1 ), depth, position, dimensions );

    float3 normal = cross( dy, dx );
    normal = dot( normal, normal ) > 0.0 ? normalize( normal ) : float3( 0.0, 1.0, 0.0 );
    normal = dot( normal, camera.mViewPosition.xyz - position ) < 0.0 ? -normal : normal;

    DecalReceiver receiver;
    receiver.mPosition = position;
    receiver.mPositionDx = dx;
    receiver.mPositionDy = dy;
    receiver.mGeometricNormal = normal;
    receiver.mViewPosition = camera.mViewPosition.xyz;
    receiver.mLayers = DecodeDecalReceiverLayers( textures2D[parameters.mReceivers].Load( int3( pixel, 0 ) ).a );
    receiver.mTransparent = false;
    SamplerState sampler = samplers[parameters.mSampler];

    if ( frame.mClusters != 0 ) {
        float3 viewPosition = mul( camera.mViewMatrix, float4( position, 1.0 ) ).xyz;
        uint cluster = ComputeTileIndex( viewPosition, frame.mGridSize.xyz, camera.mPlanes.xy, float4( float2( pixel ) + 0.5, 0.0, 1.0 ),
            camera.mScreenDimensions.xy );

        uint count = cluster < frame.mClusterCount ? LoadClusterItemCount( frame.mClusters, kDecalMaxPerCluster, cluster ) : 0;
        for ( uint slot = 0; slot < count; ++slot ) {
            uint index = LoadClusterItem( frame.mClusters, kDecalMaxPerCluster, cluster, slot );
            if ( index >= frame.mCount ) {
                continue;
            }

            DecalRecord decal = LoadDecalRecord( frame, index );
            if ( ( decal.mFlags & kDecalMaterialBit ) != 0 && ( decal.mLayers & receiver.mLayers ) != 0 ) {
                ApplyBoxDecal( entry, frame, decal, receiver, sampler );
            }
        }
    }

    // The mesh decal lies over every projected decal: it is the surface's own trim.
    if ( frame.mMeshDecals != 0 ) {
        uint2 id = meshDecalIds[parameters.mMeshDecalIds].Load( int3( pixel, 0 ) );
        if ( HasDecalMeshId( id ) ) {
            uint2 meshTriangle = UnpackDecalMeshId( id );
            ApplyMeshDecal( entry, meshTriangle.x, meshTriangle.y, receiver, camera, pixel, dimensions, sampler );
        }
    }

    StoreDecalBufferEntry( frame, pixel, entry );
}
