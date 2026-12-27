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

// Writes a groom's traced strands ( RayTracingModule::WriteSurfaces, RaySurfaceKind::eHair ) into
// its region of the deformed buffer, laid out like every surface ( RayTracingSurface_Comp ):
//
//   [ position ][ tangent ][ previous position ][ colour ]
//
// Each traced strand is two crossed strips ( DOTS, "disjoint orthogonal triangle strips", from
// NVIDIA RTX Character Rendering ), so a ray from any side meets one of them nearly face-on. Strip
// vertex k of a strand's P points sits at point k / 2 on side s = -1, +1 ( k odd ), the tip alone at
// s = 0, as RayTracingModule::AppendBladeStrips lays the topology out:
//
//   x = p + s r w d,     d_0 = normalize( T x n_0 ),   d_1 = normalize( T x d_0 )
//
// with r the point's radius, w the width scale of a traced subset, T the tangent and n_0 a normal
// fixed per strand from its root, so the strips do not twist with the camera. The normal rows hold
// T: the hair BSDF works in the fibre's frame ( EvaluateHairSurface ), and the strip's UV across it
// gives h.
//
// As tubes ( kRayInstanceTubeBit ) a strand is a row of its points alone, each with its radius r w.

#include "base/Hair_Types.slang"
#include "base/Memory_Helpers.slang"

static const uint kHairSurfaceGroupSize = 256;
static const uint kStripsPerStrand = 2;

struct HairSurfaceParameters {
    uint64_t mPositions;// HairStorage::ePositions
    uint64_t mDeformed;
    uint mRegion;       // first float4 of the region
    uint mFirstPoint;   // the groom's first point
    uint mStrandCount;
    uint mPointsPerStrand;
    uint mColumns;      // 2 ( P - 1 ) + 1 strip vertices
    uint mRows;         // strips: two per traced strand
    uint mStride;       // spreads a traced subset over the groom ( GetHairStrandStride )
    float mWidthScale;  // strands / traced strands
    uint64_t mPrevious; // HairStorage::ePreviousFrame
    uint64_t mLooks;    // HairStorage::eLooks, or 0 without a material of its own
    uint mIsReset;      // it starts anew, so it has no motion
    uint mIsTubes;      // P points per row and a row per traced strand
};
MKT_DECLARE_PUSH_CONSTANT( HairSurfaceParameters, parameters );

float3 LoadPoint( uint first, uint point ) {
    return LoadBufferValue<float4>( parameters.mPositions, ( first + point ) * sizeof( float4 ) ).xyz;
}

[shader( "compute" )]
[numthreads( kHairSurfaceGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint vertexCount = parameters.mColumns * parameters.mRows;
    uint vertex = thread.x;

    if ( vertex >= vertexCount ) {
        return;
    }

    RWBufferReference<float4> rows = ( RWBufferReference<float4> )parameters.mDeformed;
    uint current = parameters.mRegion + vertex;
    uint tangentRow = parameters.mRegion + vertexCount + vertex;
    uint previous = parameters.mRegion + 2 * vertexCount + vertex;
    uint colorRow = parameters.mRegion + 3 * vertexCount + vertex;

    uint strip = vertex / parameters.mColumns;
    uint stripVertex = vertex % parameters.mColumns;
    bool isTubes = parameters.mIsTubes != 0;
    uint slot = isTubes ? strip : strip / kStripsPerStrand;
    uint crossed = strip % kStripsPerStrand;

    uint strand = uint( ( uint64_t( slot ) * parameters.mStride ) % uint64_t( parameters.mStrandCount ) );
    uint points = parameters.mPointsPerStrand;
    uint first = parameters.mFirstPoint + strand * points;

    uint pairs = ( parameters.mColumns - 1 ) / 2;
    bool tip = stripVertex == pairs * 2;
    uint point = isTubes ? stripVertex : tip ? points - 1 : stripVertex / 2;
    float side = tip || isTubes ? 0.0 : ( ( stripVertex & 1 ) != 0 ? 1.0 : -1.0 );

    float4 centre = LoadBufferValue<float4>( parameters.mPositions, ( first + point ) * sizeof( float4 ) );
    float3 before = LoadPoint( first, point > 0 ? point - 1 : 0 );
    float3 after = LoadPoint( first, min( point + 1, points - 1 ) );
    float3 tangent = normalize( after - before + 1e-9 );

    // The strand's own normal, from its root segment and the axis least aligned with it.
    float3 root = normalize( LoadPoint( first, 1 ) - LoadPoint( first, 0 ) + 1e-9 );
    float3 reference = abs( root.y ) < 0.9 ? float3( 0, 1, 0 ) : float3( 1, 0, 0 );
    float3 normal = normalize( cross( root, reference ) );

    float3 across = cross( tangent, normal );
    across = dot( across, across ) > 1e-8 ? normalize( across ) : normalize( cross( tangent, reference ) );

    if ( crossed == 1 ) {
        across = normalize( cross( tangent, across ) );
    }

    float radius = centre.w * parameters.mWidthScale;
    float3 position = centre.xyz + across * ( side * radius );

    rows[current] = float4( position, radius );
    // Moved with its point; a turn of the strip is too small to matter.
    float3 step = parameters.mIsReset != 0 ? float3( 0.0 ) : LoadBufferValue<float4>( parameters.mPrevious, ( first + point ) * sizeof( float4 ) ).xyz - centre.xyz;
    rows[previous] = float4( position + step, 0.0 );
    rows[tangentRow] = float4( tangent, 0.0 );

    // Square roots mix better between points, and roughness goes along in w ( EvaluateHairSurface ).
    float4 look = float4( 1.0 );

    if ( parameters.mLooks != 0 ) {
        HairLook own = UnpackHairLook( LoadBufferValue<uint2>( parameters.mLooks, ( first + point ) * sizeof( uint2 ) ) );
        look = float4( sqrt( own.mColor ), own.mLongitudinalRoughness );
    }

    rows[colorRow] = look;
}
