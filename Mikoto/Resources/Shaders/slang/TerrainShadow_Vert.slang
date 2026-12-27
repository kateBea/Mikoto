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


// The ground in a cascade of the sun ( TerrainShadowPatches_Comp ). The auxiliary pointer holds the shadow records here, and
// the actor's place the record and the cascade.

#include "base/ShadowMap_Helpers.slang"
#include "base/TerrainVertex_Helpers.slang"

[shader( "vertex" )]
TerrainVaryings main( uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID ) {
    TerrainSurfaceData surface = LoadBufferValue<TerrainSurfaceData>( parameters.mSurface, 0 );
    TerrainVaryings output = {};

    // A graph opacity mask needs the full surface inputs; plain depth only the position.
    if ( ( surface.mGraph.mConnectedMask & GraphOpacity ) != 0 ) {
        output = GetTerrainVertex( vertexID, instanceID );
    }
    else {
        output.mWorld = GetTerrainWorldPosition( vertexID, instanceID, output.mUv );
    }

    uint record = parameters.mActor & 0xffffu;
    uint cascade = parameters.mActor >> 16;
    float4x4 matrix = LoadBufferValue<float4x4>( parameters.mElevationColors.address, record * sizeof( ShadowRecord ) + cascade * sizeof( float4x4 ) );
    output.mPosition = mul( matrix, float4( output.mWorld, 1.0 ) );
    return output;
}
