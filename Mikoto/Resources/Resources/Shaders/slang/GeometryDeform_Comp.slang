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

// One deformation job: every unique vertex of a mesh, simulated, displaced and/or skinned once
// into the deformation cache, which every later pass reads instead of repeating the work:
//
//   p = s_v,   n = normalize( sum_{t ∋ v} ( s_b - s_a ) x ( s_c - s_a ) )     ( simulation )
//   p' = p + n ( h( uv ) - midlevel ) scale                              ( displacement, mesh space )
//   p'' = sum_i w_i B_i p' / sum_i w_i,   n'' = sum_i w_i B_i n / sum_i w_i   ( skinning )
//
// Simulated surfaces ( soft bodies, cloth ) upload positions s only. The unnormalized cross
// product is twice the triangle's area, so the sum weights each face normal by its area
// ( Max, "Weights for Computing Vertex Normals from Facet Normals", JGT 1999 ). Each thread
// gathers its own triangles through a vertex -> triangle adjacency of the rest topology, so the
// pass needs neither atomics nor a second dispatch.
//
// Positions land at cache[ offset + v ], normals at cache[ offset + vertexCount + v ].
// Displacement: GPU Gems 2, chapter 18, "Using Vertex Texture Displacement for Realistic Water Rendering".

#include "base/Geometry_Types.slang"
#include "base/MaterialParameters.slang"
#include "base/Memory_Helpers.slang"

static const uint kDeformGroupSize = 128;
static const uint kDisplacementMode = 3;
static const float kDegenerateNormalSquared = 1e-16;// below this the gathered normal has no direction

struct DeformParameters {
    uint64_t mScene;
    uint64_t mSimulation;// [ positions: float4 x V ][ offsets: uint x V + 1 ][ triangles: uint ], 0 = none
    uint mMesh;
    uint mPalette; // first palette matrix + 1, 0 = none
    uint mMaterial;// slot + 1, 0 = no displacement
    uint mOffset;
    uint mVertexCount;
    uint mSampler;
};
MKT_DECLARE_PUSH_CONSTANT( DeformParameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;
MKT_DECLARE_SAMPLERS samplers;

float3 LoadSimulatedPosition( uint vertex ) {
    return LoadBufferValue<float4>( parameters.mSimulation, vertex * sizeof( float4 ) ).xyz;
}

// Area-weighted normal of a simulated vertex from the triangles around it.
float3 GatherSimulatedNormal( GeometrySceneRecord scene, GeometryMeshRecord mesh, uint vertex, float3 restNormal ) {
    uint64_t offsets = parameters.mSimulation + uint64_t( mesh.mVertexCount ) * sizeof( float4 );
    uint64_t triangles = offsets + uint64_t( mesh.mVertexCount + 1 ) * sizeof( uint );

    uint first = LoadBufferValue<uint>( offsets, vertex * sizeof( uint ) );
    uint last = LoadBufferValue<uint>( offsets, ( vertex + 1 ) * sizeof( uint ) );

    float3 normal = 0.0;

    for ( uint entry = first; entry < last; ++entry ) {
        uint triangle = LoadBufferValue<uint>( triangles, entry * sizeof( uint ) );
        uint3 corners = LoadBufferValue<uint3>( scene.mIndices, ( mesh.mFirstIndex + triangle * 3 ) * sizeof( uint ) );

        float3 a = LoadSimulatedPosition( corners.x );
        normal += cross( LoadSimulatedPosition( corners.y ) - a, LoadSimulatedPosition( corners.z ) - a );
    }

    // A fully collapsed fan keeps the authored direction instead of an arbitrary one.
    return dot( normal, normal ) > kDegenerateNormalSquared ? normalize( normal ) : restNormal;
}

[shader( "compute" )]
[numthreads( kDeformGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint vertex = thread.x;

    if ( vertex >= parameters.mVertexCount ) {
        return;
    }

    GeometrySceneRecord scene = LoadGeometryScene( parameters.mScene );
    GeometryMeshRecord mesh = LoadGeometryMeshRecord( scene, parameters.mMesh );

    float3 position = LoadBufferFloat3( scene.mAttributes + mesh.mPositionOffset, vertex * sizeof( float3 ) );
    float3 normal = LoadBufferFloat3( scene.mAttributes + mesh.mNormalOffset, vertex * sizeof( float3 ) );

    if ( parameters.mSimulation != 0 ) {
        position = LoadSimulatedPosition( vertex );
        normal = GatherSimulatedNormal( scene, mesh, vertex, normal );
    }

    if ( parameters.mMaterial != 0 ) {
        MaterialParameters material = LoadMaterial( scene.mMaterials, parameters.mMaterial - 1 );

        int heightTexture = GetMaterialTexture( material, MaterialMapHeight );
        float4 heightMapping = heightTexture >= 0 ? LoadMaterialSurfaceDetail( material ).mHeightMapping : float4( 0.0 );
        if ( heightTexture >= 0 && uint( heightMapping.z ) == kDisplacementMode ) {
            uint uvOffset = GetMaterialUvSet( material, MaterialMapHeight ) == 0 ? mesh.mUv0Offset : mesh.mUv1Offset;
            float2 uv = LoadBufferValue<float2>( scene.mAttributes + uvOffset, vertex * sizeof( float2 ) );
            uv = uv * material.mUvTransform.xy + material.mUvTransform.zw;

            float height = textures[NonUniformResourceIndex( heightTexture )].SampleLevel( samplers[parameters.mSampler], uv, 0 ).r;
            position += normalize( normal ) * ( height - heightMapping.y ) * heightMapping.x;
        }
    }

    if ( parameters.mPalette != 0 && mesh.mJoints0Offset != 0 ) {
        uint4 joints0 = LoadBufferValue<uint4>( scene.mAttributes + mesh.mJoints0Offset, vertex * sizeof( uint4 ) );
        float4 weights0 = LoadBufferValue<float4>( scene.mAttributes + mesh.mWeights0Offset, vertex * sizeof( float4 ) );
        uint4 joints1 = LoadBufferValue<uint4>( scene.mAttributes + mesh.mJoints1Offset, vertex * sizeof( uint4 ) );
        float4 weights1 = LoadBufferValue<float4>( scene.mAttributes + mesh.mWeights1Offset, vertex * sizeof( float4 ) );
        uint64_t palette = scene.mPalettes + ( parameters.mPalette - 1 ) * sizeof( float4x4 );

        float4 skinnedPosition = 0.0;
        float3 skinnedNormal = 0.0;
        float total = 0.0;

        for ( uint influence = 0; influence < 8; ++influence ) {
            uint joint = influence < 4 ? joints0[influence] : joints1[influence - 4];
            float weight = influence < 4 ? weights0[influence] : weights1[influence - 4];

            // Joint ids stay below the skin's joint count, the palette's length ( importers ).
            if ( weight > 0.0 ) {
                float4x4 bone = LoadBufferValue<float4x4>( palette, joint * sizeof( float4x4 ) );
                skinnedPosition += weight * mul( bone, float4( position, 1.0 ) );
                skinnedNormal += weight * mul( ( float3x3 )bone, normal );
                total += weight;
            }
        }

        if ( total > 0.000001 ) {
            position = skinnedPosition.xyz / total;
            normal = skinnedNormal / total;
        }
    }

    RWBufferReference<float4> cache = ( RWBufferReference<float4> )scene.mDeformation;
    cache[parameters.mOffset + vertex] = float4( position, 1.0 );
    cache[parameters.mOffset + parameters.mVertexCount + vertex] = float4( normal, 0.0 );
}
