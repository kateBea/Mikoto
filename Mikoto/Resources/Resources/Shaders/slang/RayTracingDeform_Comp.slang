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

// Poses one ray-traced instance from the raster scene, so traversal sees exactly the surface
// the geometry passes draw: the same vertex pulling, deformation cache ( skinning, displacement )
// and foliage wind, through Material_Helpers and Animation_Helpers.
//
// Raster passes produce world positions p_w = M p ( then wind ); the BLAS wants the instance's
// object space, so with M = [ A | t ]
//
//   p = A^-1 ( p_w - t ),   n = normalize( A^T n_w )
//
// ( normals transform by A^-T, so returning takes its inverse, A^T ). The region holds float4
// rows [ positions ][ normals ][ previous positions ]: the previous rows take the old position
// before it is overwritten, which is what motion history reprojects from.

#include "base/Animation_Helpers.slang"
#include "base/Geometry_Helpers.slang"
#include "base/Material_Helpers.slang"
#include "base/Memory_Helpers.slang"

static const uint kDeformGroupSize = 64;
static const uint kResetHistoryBit = 1u << 0;

struct DeformParameters {
    uint64_t mScene;
    uint64_t mDeformed;
    uint mSlot;
    uint mRegion;     // first float4 of the region
    uint mVertexCount;
    uint mFlags;      // kResetHistoryBit: the region is new, previous = current
};
MKT_DECLARE_PUSH_CONSTANT( DeformParameters, parameters );

// Inverse of a 3x3 through its adjugate: A^-1 = adj( A ) / det( A ), with the rows of adj( A )^T
// being cross products of A's columns.
float3x3 InverseLinear( float3x3 m ) {
    float3 c0 = float3( m[0][0], m[1][0], m[2][0] );
    float3 c1 = float3( m[0][1], m[1][1], m[2][1] );
    float3 c2 = float3( m[0][2], m[1][2], m[2][2] );

    float3 r0 = cross( c1, c2 );
    float3 r1 = cross( c2, c0 );
    float3 r2 = cross( c0, c1 );

    // A collapsed ( zero-scale ) instance keeps its points where they are.
    float determinant = dot( c0, r0 );

    if ( abs( determinant ) < 1e-20 ) {
        return float3x3( 1, 0, 0, 0, 1, 0, 0, 0, 1 );
    }

    return float3x3( r0, r1, r2 ) / determinant;
}

[shader( "compute" )]
[numthreads( kDeformGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint vertexIndex = thread.x;

    if ( vertexIndex >= parameters.mVertexCount ) {
        return;
    }

    GeometryInstance mesh = LoadGeometryInstance( LoadGeometryScene( parameters.mScene ), parameters.mSlot );

    // Exactly the raster vertex path: cache-aware pulling, skinning, then wind.
    VertexDescription vertex = PullShadingVertex( mesh, vertexIndex );
    SkinningResult world = ApplySkinning( vertex, mesh );

    float3x3 linear = ( float3x3 )mesh.mTransform;
    float3 translation = float3( mesh.mTransform[0][3], mesh.mTransform[1][3], mesh.mTransform[2][3] );

    float3 position = mul( InverseLinear( linear ), world.mPosition.xyz - translation );
    float3 normal = mul( transpose( linear ), world.mNormal );

    // Same guard as ApplySkinning: a collapsed normal must not become NaN.
    float magnitude = max( abs( normal.x ), max( abs( normal.y ), abs( normal.z ) ) );
    normal = magnitude > 0.0 ? normalize( normal / magnitude ) : float3( 0.0, 1.0, 0.0 );

    RWBufferReference<float4> rows = ( RWBufferReference<float4> )parameters.mDeformed;
    uint current = parameters.mRegion + vertexIndex;
    uint previous = parameters.mRegion + 2 * parameters.mVertexCount + vertexIndex;

    // The previous rows take the pose this frame replaces ( or this pose, for a new region ).
    rows[previous] = ( parameters.mFlags & kResetHistoryBit ) != 0 ? float4( position, 1.0 ) : rows[current];
    rows[current] = float4( position, 1.0 );
    rows[parameters.mRegion + parameters.mVertexCount + vertexIndex] = float4( normal, 0.0 );
}
