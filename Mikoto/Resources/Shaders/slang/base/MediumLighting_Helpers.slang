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

// Test scene geometry visibility along a medium-lighting ray.

#pragma once

#include "ShadowLookup.slang"

struct MediumShadowMaps : IShadowMaps {
    uint64_t mRecords;

    ShadowMetadata LoadRecord( uint index ) {
        return LoadBufferValue<ShadowMetadata>( mRecords, index * sizeof( ShadowRecord ) + ShadowMetadataOffset );
    }

    float4x4 LoadMatrix( uint index, uint face ) {
        return LoadBufferValue<float4x4>( mRecords, index * sizeof( ShadowRecord ) + face * sizeof( float4x4 ) );
    }

    Texture2D<float4> GetMap( uint texture ) {
        return textures[NonUniformResourceIndex( texture )];
    }
};

// Shadow-map visibility of a light at a point inside a medium.
float MediumGeometryVisibility( LightInfo light, float3 position, CameraInfo camera, uint64_t shadows, uint shadowCount ) {
    MediumShadowMaps maps;
    maps.mRecords = shadows;
    ShadowMetadata record;
    if ( !FindShadowRecord( maps, light, shadowCount, record ) ) {
        return 1.0;
    }

    float viewDepth = abs( mul( camera.mViewMatrix, float4( position, 1.0 ) ).z );
    return SampleShadowInAir( maps, light, record, position, viewDepth );
}

// The same on a surface inside the medium. Looked up as a point in the air it would shadow itself in stripes.
float MediumSurfaceVisibility( LightInfo light, float3 position, float3 normal, CameraInfo camera, uint64_t shadows, uint shadowCount ) {
    MediumShadowMaps maps;
    maps.mRecords = shadows;
    ShadowMetadata record;
    if ( !FindShadowRecord( maps, light, shadowCount, record ) ) {
        return 1.0;
    }

    float viewDepth = abs( mul( camera.mViewMatrix, float4( position, 1.0 ) ).z );
    return SampleShadow( maps, light, record, position, normal, viewDepth );
}
