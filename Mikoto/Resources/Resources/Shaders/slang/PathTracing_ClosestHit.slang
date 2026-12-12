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

// Reconstruct the hit triangle from its instance's object-space BLAS positions. The
// payload carries the instance, the global triangle id and the error-bounded world
// position back to the integrator, which shades the hit from those.

#include "PathTracing_Common.slang"

[shader( "closesthit" )]
void main( inout Hit payload, BuiltInTriangleIntersectionAttributes attributes ) {
    payload.mDistance = RayTCurrent();

    // Each BLAS has local primitive ids; the instance's record holds its first global triangle
    // ( 32 bits: the TLAS InstanceID's 24 overflowed past 16.7M triangles and sent hits to the
    // wrong vertices ) and selects the shape's index range.
    uint instance = InstanceIndex();
    InstanceRecord record = LoadInstanceRecord( instance );
    uint triangle = record.mTriangleOffset + PrimitiveIndex();
    float2 barycentrics = attributes.barycentrics;
    uint3 indices = LoadInstanceTriangle( record, triangle );

    float3 a = LoadInstancePosition( record, indices.x );
    float3 b = LoadInstancePosition( record, indices.y );
    float3 c = LoadInstancePosition( record, indices.z );

    // Slang lowers these out arguments through inout temporaries. Reconstruct
    // locally so DXC never reads payload fields that closest hit only writes.
    // https://microsoft.github.io/DirectX-Specs/d3d/Raytracing.html#payload-access-qualifiers
    float3 position = 0.0;
    float3 positionError = 0.0;
    float3 geometricNormal = 0.0;

    ReconstructHit( a, b, c, barycentrics, ObjectToWorld3x4(), WorldToObject3x4(),
        position, positionError, geometricNormal );

    payload.mTriangle = triangle;
    payload.mInstance = instance;
    payload.mBarycentrics = barycentrics;
    payload.mPosition = position;
    payload.mPositionError = positionError;
    payload.mGeometricNormal = geometricNormal;
}
