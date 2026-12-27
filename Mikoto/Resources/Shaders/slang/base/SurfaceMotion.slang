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


// How far the mesh under a pixel has moved since the last frame, from the visibility buffer: an instance's last
// transform, last wind and, for skinned and simulated meshes, last vertices ( TemporalMotion_Comp, SunShadowAccumulate_Comp ).

#pragma once

#include "Animation_Helpers.slang"
#include "Camera_Helpers.slang"
#include "Geometry_Helpers.slang"
#include "Material_Helpers.slang"
#include "Memory_Helpers.slang"
#include "Temporal_Helpers.slang"
#include "VisibilityBuffer_Helpers.slang"

// How far the picture's depth may be off a mesh's distance and still be that mesh: a share of the
// distance, and steps of the depth buffer.
static const float kMeshDistanceTolerance = 1e-3;
static const float kDepthSteps = 4.0;
static const float kDepthEpsilon = 5.97e-8;
static const float kSmallestArea = 1e-20;

/** Whether what a pixel shows at @p distance is the mesh that the G-buffer has at @p meshDistance. */
bool IsMeshInFront( CameraInfo camera, float distance, float meshDistance ) {
    float nearPlane = camera.mPlanes.x;
    float farPlane = camera.mPlanes.y;
    float tolerance = distance * kMeshDistanceTolerance +
        distance * distance * ( farPlane - nearPlane ) / ( nearPlane * farPlane ) * kDepthEpsilon * kDepthSteps;
    return meshDistance > 0.0 && abs( meshDistance - distance ) <= tolerance;
}

float4x4 LoadPreviousTransform( TemporalFrame frame, uint slot ) {
    uint64_t rows = frame.mPreviousTransforms + uint64_t( slot ) * 3 * sizeof( float4 );
    return float4x4( LoadBufferValue<float4>( rows, 0 ), LoadBufferValue<float4>( rows, sizeof( float4 ) ),
        LoadBufferValue<float4>( rows, 2 * sizeof( float4 ) ), float4( 0.0, 0.0, 0.0, 1.0 ) );
}

// Barycentrics of a point in a triangle's plane.
float3 GetBarycentrics( float3 a, float3 b, float3 c, float3 p ) {
    float3 normal = cross( b - a, c - a );
    float area = dot( normal, normal );
    if ( area < kSmallestArea ) {
        return float3( 1.0, 0.0, 0.0 );
    }

    float v = dot( cross( p - a, c - a ), normal ) / area;
    float w = dot( cross( b - a, p - a ), normal ) / area;
    return float3( 1.0 - v - w, v, w );
}

// How far the mesh under the pixel moved this point since the last frame, less the move back.
float3 GetMeshStep( TemporalFrame frame, VisibilitySample visible, float3 world ) {
    GeometrySceneRecord scene = LoadGeometryScene( frame.mScene );
    GeometryInstance current = LoadVisibleInstance( scene, visible.mSlot, visible.mTriangle );
    GeometryInstance previous = current;
    previous.mTransform = LoadPreviousTransform( frame, visible.mSlot );

    GeometryInstanceRecord record = LoadGeometryInstanceRecord( scene, visible.mSlot );
    bool isBending = current.mFoliageMotion.x > 0.0;
    if ( isBending ) {
        previous.mFoliageWind = LoadBufferValue<float4>( scene.mWind, ( frame.mWindCount + record.mWind - 1 ) * sizeof( float4 ) );
    }

    // The deformation cache keeps the last positions behind the positions and normals.
    bool isDeformed = current.mSkinnedPositions != 0;
    if ( isDeformed ) {
        previous.mSkinnedPositions = current.mSkinnedPositions + uint64_t( current.mVertexCount ) * 2 * sizeof( float4 );
    }

    float4x4 step = previous.mTransform - current.mTransform;
    bool isMoved = any( step[0] != 0.0 ) || any( step[1] != 0.0 ) || any( step[2] != 0.0 );
    if ( !isMoved && !isBending && !isDeformed ) {
        return float3( 0.0 );
    }

    uint3 corners = LoadGeometryTriangle( current, visible.mTriangle );
    float3 now[3];
    float3 before[3];
    for ( uint corner = 0; corner < 3; ++corner ) {
        now[corner] = ApplySkinningPosition( PullDepthVertex( current, corners[corner] ), current ).xyz;
        before[corner] = ApplySkinningPosition( PullDepthVertex( previous, corners[corner] ), previous ).xyz;
    }

    float3 weights = GetBarycentrics( now[0], now[1], now[2], world );
    return weights.x * ( before[0] - now[0] ) + weights.y * ( before[1] - now[1] ) + weights.z * ( before[2] - now[2] );
}
