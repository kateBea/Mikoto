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
// Three quarters of the region's slots go to this frame's near ( LOD 0 ) blades and the rest to the
// far ones; what one list doesn't need goes to the other. A list with n blades for m < n slots is
// walked in steps of n / m, and its blades are that much wider, so the field covers as much ground.
// Beyond the blades the terrain takes their colour ( ApplyFarGrass ). Each blade is the low 7-vertex
// strip ( kGrassLowBladeVertexCount ) bent along the same flow curve as Grass_Vert:
//
//   p( t, s ) = root + C( t ) + right( t ) s width / 2 ( 1 - t )
//
// without the camera-facing widening, since every view and ray sees the traced blades. Slots past
// the generated count get NaN positions, which makes their triangles inactive. Blades are regenerated in a new order every frame, so the previous rows repeat the
// current ones: traced grass carries no motion history.

#include "base/Grass_Shared.slang"
#include "base/Memory_Helpers.slang"

static const uint kGrassSurfaceGroupSize = 256;
static const float kNearShare = 0.75;
static const float kWidestBlade = 4.0;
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

uint LoadBladeCount( GrassDescription source, uint list ) {
    return LoadBufferValue<uint>( parameters.mArguments, ( ( source.mRanges.z + list ) * kDrawCommandWords + kInstanceCountWord ) * sizeof( uint ) );
}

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
    uint nearCount = LoadBladeCount( source, 0 );
    uint farCount = LoadBladeCount( source, 1 );
    uint nearSlots = min( nearCount, max( uint( float( parameters.mBladeBudget ) * kNearShare ), parameters.mBladeBudget - min( farCount, parameters.mBladeBudget ) ) );
    uint farSlots = min( farCount, parameters.mBladeBudget - nearSlots );

    if ( slot >= nearSlots + farSlots ) {
        float4 inactive = float4( asfloat( 0x7fc00000u ), 0.0, 0.0, 1.0 );
        rows[current] = inactive;
        rows[previous] = inactive;
        rows[normalRow] = float4( 0.0, 1.0, 0.0, 0.0 );
        rows[colorRow] = float4( 0.0 );
        return;
    }

    uint list = slot < nearSlots ? 0 : 1;
    float step = list == 0 ? float( nearCount ) / float( nearSlots ) : float( farCount ) / float( farSlots );
    uint index = min( uint( ( float( list == 0 ? slot : slot - nearSlots ) + .5 ) * step ), ( list == 0 ? nearCount : farCount ) - 1 );

    GrassBlade blade = LoadBufferValue<GrassBlade>( parameters.mBlades, ( source.mRanges.x + list * source.mRanges.y + index ) * sizeof( GrassBlade ) );
    blade.mFacingWidthBend.z *= min( step, kWidestBlade );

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
