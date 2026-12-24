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

// Generate world-anchored grass roots from the tiles of GrassTiles_Comp, select geometry detail and append
// indirect instances. The finalization dispatch clamps reserved draw counts to their allocated
// capacities.

#include "base/Grass_Helpers.slang"

MKT_DECLARE_STRUCTURED_UAV grassBuffers;

static const float kGrassMinWindSpeed = 0.001;
static const float kGrassWindFadeStart = 0.8;   // Wind fades over the last fifth of its range.
static const float kGrassMinStiffness = 0.85;
static const float kGrassMaxStiffness = 1.15;
static const float kGrassBendPerSpeed = 0.25;   // Bend per m/s of wind.
static const float kGrassMaxBend = 2.0;
static const float kGrassMinFlutterRate = 7.0;  // rad/s
static const float kGrassMaxFlutterRate = 10.0;
static const float kGrassFlutterPerSpeed = 0.2;

[shader( "compute" )]
[numthreads( kGrassGenerateGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    // One description represents a terrain/mesh choice and owns two geometry LOD
    // draws. Each 16-byte indirect command stores its instance count at +4.
    GrassDescription source = LoadBufferValue<GrassDescription>( parameters.mDescriptions, parameters.mTerrain * sizeof( GrassDescription ) );
    RWByteAddressBuffer arguments = grassBuffers[parameters.mArguments];
    uint argument = source.mRanges.z * kGrassDrawCommandStride;

    // A second dispatch finalizes counts after placement finishes. Reservation
    // counters may exceed capacity, but neither storage nor draw counts may do so.
    if ( parameters.mFinalize != 0 ) {
        if ( thread.x < kGrassLodCount ) {
            uint offset = argument + thread.x * kGrassDrawCommandStride + kGrassInstanceCountOffset;
            arguments.Store( offset, min( arguments.Load( offset ), source.mRanges.y ) );
        }
        return;
    }

    // One row of groups per tile ( GrassArguments_Comp ).
    GrassTile tile = LoadBufferValue<GrassTile>( source.mTiles, thread.y * sizeof( GrassTile ) );
    uint2 cell = uint2( thread.x % kGrassTileSide, thread.x / kGrassTileSide );

    // Reconstruct a canonical fine-grid coordinate at every stride. Shared roots
    // retain identical seeds, jitter and clump offsets when the stride changes.
    float fineSpacing = source.mTiling.x;
    int2 rootCell = GrassAlignCell( tile.mFirst, tile.mStride ) + int2( cell * tile.mStride );
    if ( any( rootCell >= tile.mEnd ) ) {
        return;
    }
    float2 local = float2( rootCell ) * fineSpacing;
    uint seed = GrassCellHash( rootCell, source.mRanges.w );

    // Palette intervals are disjoint: each root chooses exactly one mesh from
    // the weighted mix, rather than spawning every model on the same root.
    float choice = GrassRandom( seed + 17 ) * source.mPalette.z;
    if ( choice < source.mPalette.x || choice >= source.mPalette.y ) {
        return;
    }

    // Stable fine-cell jitter hides rows. Low-frequency offsets gather roots
    // into clumps; every tile level uses the same offsets for a shared root.
    local += float2( GrassRandom( seed ), GrassRandom( seed + 1 ) ) * fineSpacing;
    float2 clump = local / source.mShape.w;
    local += ( float2( GrassFlowNoise( clump ), GrassFlowNoise( clump + 100 ) ) * 2 - 1 ) * source.mLimits.z;

    // Sample the terrain's own triangles, so blades stand on the drawn ground.
    TerrainGrid terrain = LoadTerrainGrid( parameters.mGrids, source.mGrid.z );
    float2 grid = ( local - terrain.mOrigin ) / terrain.mSpacing;
    if ( any( grid < 0 ) || any( grid >= float2( GetTerrainLastPoint( terrain ) ) ) || IsTerrainHole( terrain, int2( grid ) ) ) {
        return;
    }

    float3 localTangent;
    float3 localBitangent;
    float4 point = SampleTerrainTriangle( terrain, grid, localTangent, localBitangent );
    float3 tangent = mul( source.mWorld, float4( localTangent, 0 ) ).xyz;
    float3 bitangent = mul( source.mWorld, float4( localBitangent, 0 ) ).xyz;
    float3 normal = normalize( cross( bitangent, tangent ) );
    float3 world = mul( source.mWorld, float4( point.xyz, 1 ) ).xyz;

    // Elevation/slope limits reject unsuitable ground. Painted/procedural layer
    // weights then thin the roots so grass follows the selected surface layer.
    if ( normal.y < source.mLimits.w || world.y < source.mLimits.x || world.y > source.mLimits.y ) {
        return;
    }

    TerrainSurfaceData surface = LoadBufferValue<TerrainSurfaceData>( source.mSurface, 0 );
    TerrainWeights weights = GetTerrainWeights( surface, grid / float2( GetTerrainLastPoint( terrain ) ), point.w, normal.y );
    if ( GrassRandom( seed + 2 ) > weights.mLayers[source.mControl.x] ) {
        return;
    }

    // All tiers evaluate distance at the identical reconstructed root. The view
    // distance is a hard upper bound; the final 15% fades out below that bound.
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float distance = length( world - camera.mViewPosition.xyz );
    if ( distance >= source.mView.x ) {
        return;
    }

    // A smooth density target is independent of tile boundaries. Hierarchical
    // ranks ensure a larger stride visits every root that could pass this test;
    // stride changes cannot introduce holes or a new ring of surviving roots.
    float ratio = source.mDetail.y / max( distance, source.mDetail.y );
    float fade = 1 - smoothstep( source.mView.x * .85, source.mView.x, distance );
    float thinning = lerp( 1, source.mDetail.x, smoothstep( source.mView.y, source.mView.x, distance ) );
    float density = ratio * ratio * thinning * LoadBufferValue<GrassCounter>( source.mCounter, 0 ).mBudget;
    if ( GrassRootRank( rootCell, seed ) >= fade * density ) {
        return;
    }

    // Geometry changes only after the high strip has collapsed to the low
    // strip's shape. Both draws use exactly the same roots and density budget.
    float lodEnd = max( source.mView.z, source.mView.y + .001 );
    uint lod = distance < lodEnd ? 0 : 1;

    // Clump-scale height variation preserves patches of similar height while a
    // smaller per-root variation avoids identical silhouettes within each patch.
    float scale = length( mul( source.mWorld, float4( 0, 1, 0, 0 ) ).xyz );
    float heightVariation = lerp( source.mBudgets.w, 1, saturate( GrassFlowFbm( local / max( source.mShape.w * 3, .1 ) ) * .5 + .5 ) );
    float height = source.mShape.x * scale * lerp( .8, 1.2, GrassRandom( seed + 5 ) ) * heightVariation;

    // Cull a conservative bound covering height, bend and width compensation.
    // Current-frame Hi-Z contains terrain/opaque geometry, never grass itself.
    float radius = max( height * 1.6, source.mShape.y * scale * 4 );
    float4 clip = CameraClipPosition( float4( world, 1 ), camera );
    float margin = radius * 3 + .05 * abs( clip.w );
    if ( clip.w < -margin || abs( clip.x ) > clip.w + margin || abs( clip.y ) > clip.w + margin || clip.z < -margin || clip.z > clip.w + margin ) {
        return;
    }
    if ( source.mControl.z != 0 && GrassOccluded( camera, world, radius ) ) {
        return;
    }

    // Compact survivors into this LOD's fixed buffer slice. Overflow reservations
    // skip the write; the finalize dispatch clamps the indirect instance count.
    uint slot;
    arguments.InterlockedAdd( argument + lod * kGrassDrawCommandStride + kGrassInstanceCountOffset, 1, slot );
    if ( slot >= source.mRanges.y ) {
        return;
    }

    float facing = GrassRandom( seed + 4 ) * 6.2831853;
    // Width follows the continuous fine-grid density target, independently of
    // the tile stride and selected geometry draw.
    float compensation = lerp( 1, min( 4, rcp( max( density, .01 ) ) ), source.mLighting.w );

    // Vertex shading consumes this compact record: world root/height, facing,
    // compensated width, bend, surface normal, colour variation and wind.
    GrassBlade blade;
    blade.mRootHeight = float4( world - normal * .015 * scale, height );
    blade.mFacingWidthBend = float4( cos( facing ), sin( facing ), source.mShape.y * scale * compensation, source.mShape.z );
    blade.mNormalColor = float4( normal, GrassFlowHash21( world.xz * .3 ) );

    // Ghost of Tsushima ( Rockenbeck and Wohllaib, GDC 2021 ): blades bend with the world wind
    // field, whose gusts already travel downwind ( base/Wind_Helpers.slang ), plus the
    // component's own prevailing breeze. With v that velocity and k a per-blade stiffness,
    //
    //   bend    = min( 0.25 |v|, 2 ) a_wind fade / k
    //   flutter = a_flutter min( 0.2 |v|, 1 ) fade sin( w t + phi ),   w in [ 7, 10 ] rad/s
    //
    // The vertex shader applies the bend with zero displacement at the root.
    float3 field = SampleWindField( source.mWindField, world );
    float2 velocity = field.xz + source.mWind.xy * source.mWind.z;
    float speed = length( velocity );
    float2 flowDirection = speed > kGrassMinWindSpeed ? velocity / speed : blade.mFacingWidthBend.xy;

    float windDistance = asfloat( source.mControl.w );
    float windFade = 1 - smoothstep( windDistance * kGrassWindFadeStart, windDistance, distance );
    float stiffness = lerp( kGrassMinStiffness, kGrassMaxStiffness, GrassRandom( seed + 10 ) );
    float impact = min( speed * kGrassBendPerSpeed, kGrassMaxBend ) * source.mWind.w * windFade / stiffness;

    float flutterRate = lerp( kGrassMinFlutterRate, kGrassMaxFlutterRate, GrassRandom( seed + 11 ) );
    float flutter = sin( source.mView.w * flutterRate + GrassRandom( seed + 9 ) * 6.2831853 ) *
        source.mDetail.w * min( speed * kGrassFlutterPerSpeed, 1 ) * windFade;
    blade.mWind = float4( flowDirection, impact, flutter );

    // Each mesh description owns two capacity-sized slices. Its matching draw
    // reads exactly the compacted records written for this LOD.
    StoreBufferValue<GrassBlade>( parameters.mBlades, ( source.mRanges.x + lod * source.mRanges.y + slot ) * sizeof( GrassBlade ), blade );
}
