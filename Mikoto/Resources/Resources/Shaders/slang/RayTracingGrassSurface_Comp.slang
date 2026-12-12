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

// Writes the ray-traced grass of one terrain ( RayTracingModule::WriteSurfaces, RaySurfaceKind::eGrass )
// into its region of the deformed buffer, laid out like every surface ( RayTracingSurface_Comp ):
//
//   [ position ][ normal ][ previous position ][ colour ]
//
// Slot b of the region holds blade b of this frame's near ( LOD 0 ) list, as the low 7-vertex
// strip ( kGrassLowBladeVertexCount ) bent along the same flow curve as Grass_Vert:
//
//   p( t, s ) = root + C( t ) + right( t ) s width / 2 ( 1 - t )
//
// without the camera-facing widening, since every view and ray sees the traced blades. Slots past
// the generated count ( or the trace budget ) get NaN positions, which makes their triangles
// inactive. Blades are regenerated in a new order every frame, so the previous rows repeat the
// current ones: traced grass carries no motion history.

#include "base/Grass_Shared.slang"
#include "base/Memory_Helpers.slang"

static const uint kGrassSurfaceGroupSize = 256;
static const uint kNearLod = 0;
static const uint kTracedBladeLod = 1;// the low strip

struct GrassSurfaceParameters {
    uint64_t mDescriptions;// GrassModuleInfo::mGrassDescriptions
    uint64_t mBlades;      // GrassModuleInfo::mGrassBlades
    uint64_t mArguments;   // GrassModuleInfo::mGrassArguments: kGrassLodCount draws per terrain
    uint64_t mDeformed;
    uint mRegion;          // first float4 of the region
    uint mRecord;          // this terrain's GrassDescription
    uint mBladeVertices;   // kGrassLowBladeVertexCount
    uint mBladeBudget;     // slots in the region
};
MKT_DECLARE_PUSH_CONSTANT( GrassSurfaceParameters, parameters );

// DrawIndirectCommand: vertex count, instance ( blade ) count, first vertex, first instance.
static const uint kDrawCommandWords = 4;
static const uint kInstanceCountWord = 1;

[shader( "compute" )]
[numthreads( kGrassSurfaceGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint vertexCount = parameters.mBladeVertices * parameters.mBladeBudget;
    uint vertex = thread.x;

    if ( vertex >= vertexCount ) {
        return;
    }

    RWBufferReference<float4> rows = ( RWBufferReference<float4> )parameters.mDeformed;
    uint current = parameters.mRegion + vertex;
    uint normalRow = parameters.mRegion + vertexCount + vertex;
    uint previous = parameters.mRegion + 2 * vertexCount + vertex;
    uint colorRow = parameters.mRegion + 3 * vertexCount + vertex;

    uint slot = vertex / parameters.mBladeVertices;
    uint stripVertex = vertex % parameters.mBladeVertices;

    GrassDescription source = LoadBufferValue<GrassDescription>( parameters.mDescriptions, parameters.mRecord * sizeof( GrassDescription ) );
    uint draw = ( source.mRanges.z + kNearLod ) * kDrawCommandWords + kInstanceCountWord;
    uint generated = LoadBufferValue<uint>( parameters.mArguments, draw * sizeof( uint ) );

    if ( slot >= generated ) {
        float4 inactive = float4( asfloat( 0x7fc00000u ), 0.0, 0.0, 1.0 );
        rows[current] = inactive;
        rows[previous] = inactive;
        rows[normalRow] = float4( 0.0, 1.0, 0.0, 0.0 );
        rows[colorRow] = float4( 0.0 );
        return;
    }

    GrassBlade blade = LoadBufferValue<GrassBlade>( parameters.mBlades, ( source.mRanges.x + kNearLod * source.mRanges.y + slot ) * sizeof( GrassBlade ) );

    float t;
    float side;
    GrassBladeCoordinates( stripVertex, kTracedBladeLod, 0.0, t, side );

    float3 up = normalize( lerp( float3( 0, 1, 0 ), blade.mNormalColor.xyz, .3 ) );
    float3 facing = float3( blade.mFacingWidthBend.x, 0, blade.mFacingWidthBend.y );
    float3 wind = float3( blade.mWind.x, 0, blade.mWind.y ) * blade.mWind.z;
    float3 center;
    float3 tangent;
    GrassFlowCurve( t, blade.mRootHeight.w, blade.mFacingWidthBend.w, up, facing, wind, blade.mWind.w, center, tangent );
    float3 right = GrassFlowNormalize( cross( tangent, facing ), float3( 1, 0, 0 ) );
    float3 normal = normalize( cross( right, tangent ) );

    float taper = max( .001, 1 - t );
    float3 position = blade.mRootHeight.xyz + center + right * side * blade.mFacingWidthBend.z * .5 * taper;
    float3 albedo = GrassFlowColor( t, blade.mNormalColor.w, source.mRootColor.rgb, source.mMidColor.rgb, source.mTipColor.rgb,
        source.mDryColor.rgb, source.mMidColor.a, source.mDryColor.a );

    rows[current] = float4( position, 0.0 );
    rows[previous] = float4( position, 0.0 );
    rows[normalRow] = float4( normal, 0.0 );
    rows[colorRow] = float4( albedo, 1.0 );
}
