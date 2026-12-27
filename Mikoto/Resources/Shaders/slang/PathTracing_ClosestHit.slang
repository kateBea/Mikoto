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

// Name the hit for the integrator: its instance, global triangle id and barycentrics. Ray
// generation rebuilds the triangle's error-bounded world position from those while it shades
// the hit ( EvaluateSurface ), so nothing here loads a vertex.

#include "PathTracing_Common.slang"

[shader( "closesthit" )]
void main( inout Hit payload, BuiltInTriangleIntersectionAttributes attributes ) {
    payload.mDistance = RayTCurrent();

    // Each BLAS has local primitive ids; the instance's record holds its first global triangle
    // ( 32 bits: the TLAS InstanceID's 24 overflowed past 16.7M triangles and sent hits to the
    // wrong vertices ) and selects the shape's index range.
    uint instance = InstanceIndex();
    InstanceRecord record = LoadInstanceRecord( instance );

#if defined( MKT_CLUSTER_RAYS )
    payload.mTriangle = GetHitTriangle( record, PrimitiveIndex(), GetClusterID() );
#else
    payload.mTriangle = GetHitTriangle( record, PrimitiveIndex(), 0 );
#endif
    payload.mInstance = instance;
    payload.mBarycentrics = attributes.barycentrics;

    if ( IsTubeInstance( record ) ) {
        payload.mBarycentrics = GetTubeCoordinates( record, payload.mTriangle, WorldRayOrigin(), WorldRayDirection(), RayTCurrent() );
    }
}
