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

#include "base/TerrainVertex_Helpers.slang"

[shader( "vertex" )]
TerrainVaryings main( uint vertexID : SV_VertexID ) {
    TerrainSurfaceData surface = LoadBufferValue<TerrainSurfaceData>( parameters.mSurface, 0 );
    if ( ( surface.mGraph.mConnectedMask & GraphOpacity ) != 0 ) {
        return GetTerrainVertex( vertexID );
    }
    uint local = LoadBufferValue<uint>( parameters.mIndices, ( parameters.mFirstIndex + vertexID ) * sizeof( uint ) );
    float3 point = LoadBufferValue<float4>( parameters.mVertices, ( parameters.mFirstVertex + local ) * sizeof( float4 ) ).xyz;
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    TerrainVaryings output = {};
    output.mPosition = CameraClipPosition( mul( parameters.mWorld, float4( point, 1 ) ), camera );
    return output;
}
