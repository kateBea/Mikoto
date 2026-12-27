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

// Vertex pulling for terrain patches: each instance is one patch the LOD walk selected, each
// vertex one corner of its fixed 16 x 16 quad grid, placed on the landscape's heightfield grid, or
// between its points where the layers' height maps raise the ground.

#pragma once

#include "Camera_Helpers.slang"
#include "TerrainLighting_Helpers.slang"
#include "TerrainLod_Helpers.slang"
#include "TerrainMaterial_Helpers.slang"
#include "TerrainRender_Helpers.slang"
#include "TerrainSurface_Helpers.slang"

struct TerrainVaryings {
    // Match the fragment registers before appending the rasterizer position.
    // https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-signatures
    float mHeight : TEXCOORD0;
    float2 mGrid : TEXCOORD1;
    float3 mWorld : TEXCOORD2;
    float3 mNormal : TEXCOORD3;
    float2 mUv : TEXCOORD4;
    float4 mPosition : SV_Position;
};

// Corner offsets of the two triangles of a quad, in the original grid's winding:
// ( a, c, a + 1 ) and ( a + 1, c, c + 1 ), with c the vertex one row further.
static const uint2 kTerrainQuadCorners[6] = { uint2( 0, 0 ), uint2( 0, 1 ), uint2( 1, 0 ), uint2( 1, 0 ), uint2( 0, 1 ), uint2( 1, 1 ) };

// Coordinates of a patch vertex. A patch at level L steps 2^L of the finest level's quads per vertex.
// Along an edge whose neighbour is one level coarser, odd vertices move onto the even one
// below them, so both sides share the same edge and no cracks open ( FC5 stitching ).
// Geomorphing ( Strugar 2009, "Continuous Distance-Dependent Level of Detail for Rendering
// Heightmaps", section 2.3 ), driven by Far Cry 5's screen-size metric ( TerrainShouldSplit ).
// A patch of level L is drawn while its node projects to at most the target size; its parent
// is drawn once the parent projects under the target, i.e. once this level's vertices project
// under half of it. With t = target / pixels_L( vertex ), every odd grid point blends toward the
// coarser surface over t in [ kTerrainMorphStart, 2 ]:
//
//   h' = lerp( h, ( h_a + h_b ) / 2, saturate( ( t - kTerrainMorphStart ) / ( 2 - kTerrainMorphStart ) ) ),
//
// with a and b the two even neighbours on the coarse triangle edge through the point. At the
// switch every vertex has fully morphed, so the parent replaces the patch without a pop. Grid
// positions are regular, so only heights move.
static const float kTerrainMorphStart = 1.5;

struct TerrainPatchPoint {
    uint2 mFine;  // The vertex in steps of the finest level: 2^kTerrainDetailLevels to a grid point.
    uint2 mLocal; // Coordinates inside the patch, 0 to kTerrainPatchQuads.
    uint2 mNode;
    uint mLevel;
    uint mEdges;
};

TerrainPatchPoint GetTerrainPatchPoint( TerrainGrid terrain, uint vertexID, uint instanceID ) {
    uint2 patch = LoadBufferValue<uint2>( parameters.mPatches, instanceID * sizeof( uint2 ) );
    uint2 node = uint2( patch.x & 0xffffu, patch.x >> 16 );
    uint level = patch.y & 0xffu;
    uint edges = patch.y >> 8;

    uint quad = vertexID / 6u;
    uint2 local = uint2( quad % kTerrainPatchQuads, quad / kTerrainPatchQuads ) + kTerrainQuadCorners[vertexID % 6u];

    if ( ( local.x == 0 && ( edges & kTerrainEdgeLeft ) != 0 ) || ( local.x == kTerrainPatchQuads && ( edges & kTerrainEdgeRight ) != 0 ) ) {
        local.y &= ~1u;
    }

    if ( ( local.y == 0 && ( edges & kTerrainEdgeBack ) != 0 ) || ( local.y == kTerrainPatchQuads && ( edges & kTerrainEdgeFront ) != 0 ) ) {
        local.x &= ~1u;
    }

    uint2 fine = ( node * kTerrainPatchQuads + local ) << level;

    TerrainPatchPoint point;
    point.mFine = min( fine, uint2( GetTerrainLastPoint( terrain ) ) << kTerrainDetailLevels );
    point.mLocal = local;
    point.mNode = node;
    point.mLevel = level;
    point.mEdges = edges;
    return point;
}

// Layer height maps for vertices, at the level whose texels are as large as the finest quads.
// Every patch uses the same one, so the shared vertices of two patches agree.
struct TerrainVertexSampler : ITerrainTextureSampler {
    uint mSampler;
    float mMetres;// per vertex of the finest level

    float4 Sample( uint texture, float2 coordinates, float2 dx, float2 dy ) {
        uint width;
        uint height;
        uint levels;
        terrainTextures[NonUniformResourceIndex( texture )].GetDimensions( 0, width, height, levels );
        float lod = max( log2( float( width ) * dx.x ), 0 );
        return terrainTextures[NonUniformResourceIndex( texture )].SampleLevel( terrainSamplers[NonUniformResourceIndex( mSampler )], coordinates, lod );
    }
};

// Unit normal at a grid point, in world space, from central differences ( one-sided at the edges ):
// n = normalize( ( p_front - p_back ) x ( p_right - p_left ) ).
float3 GetTerrainPointNormal( TerrainGrid terrain, int2 grid ) {
    float3 along = LoadTerrainPoint( terrain, grid + int2( 1, 0 ) ).xyz - LoadTerrainPoint( terrain, grid - int2( 1, 0 ) ).xyz;
    float3 across = LoadTerrainPoint( terrain, grid + int2( 0, 1 ) ).xyz - LoadTerrainPoint( terrain, grid - int2( 0, 1 ) ).xyz;
    float3 tangent = mul( terrain.mWorld, float4( along, 0 ) ).xyz;
    float3 bitangent = mul( terrain.mWorld, float4( across, 0 ) ).xyz;
    return normalize( cross( bitangent, tangent ) );
}

float3 GetTerrainFineNormal( TerrainGrid terrain, uint2 fine ) {
    float2 position = float2( fine ) / float( 1u << kTerrainDetailLevels );
    int2 low = int2( floor( position ) );
    float2 f = position - float2( low );

    if ( all( f == 0 ) ) {
        return GetTerrainPointNormal( terrain, low );
    }

    return normalize( lerp( lerp( GetTerrainPointNormal( terrain, low ), GetTerrainPointNormal( terrain, low + int2( 1, 0 ) ), f.x ),
        lerp( GetTerrainPointNormal( terrain, low + int2( 0, 1 ) ), GetTerrainPointNormal( terrain, low + int2( 1, 1 ) ), f.x ), f.y ) );
}

// A vertex between the grid's points: its world position, and its height in units in w. It lies on
// the grid's own triangles, raised along the normal n by its layers' height maps h near the camera:
//
//   p' = p + n sum( w_i a_i h_i ) ( 1 - smoothstep( R / 4, R / 2, d ) )
//
// with the layer weights w, the layers' relief a in metres, the detail range R and the distance d.
// The relief is gone well before the range ends, where the patches of the plain grid begin.
float4 GetTerrainFinePoint( TerrainGrid terrain, TerrainSurfaceData surface, uint2 fine, CameraInfo camera ) {
    fine = min( fine, uint2( GetTerrainLastPoint( terrain ) ) << kTerrainDetailLevels );
    float2 position = float2( fine ) / float( 1u << kTerrainDetailLevels );
    float3 tangent;
    float3 bitangent;
    float4 point = SampleTerrainTriangle( terrain, position, tangent, bitangent );
    float3 world = mul( terrain.mWorld, float4( point.xyz, 1 ) ).xyz;
    float share = 1 - smoothstep( .25 * surface.mRelief.x, .5 * surface.mRelief.x, length( world - camera.mViewPosition.xyz ) );

    if ( share <= 0 ) {
        return float4( world, point.w );
    }

    float3 normal = GetTerrainFineNormal( terrain, fine );
    TerrainWeights weights = GetTerrainWeights( surface, position / float2( GetTerrainLastPoint( terrain ) ), point.w, normal.y );
    TerrainVertexSampler textures = { surface.mControls.x, surface.mRelief.y };
    float raised = 0;

    for ( uint layer = 0; layer < kTerrainMaterialLayerCount; ++layer ) {
        TerrainLayerData material = surface.mLayers[layer];

        if ( weights.mLayers[layer] > kTerrainSmallestWeight && material.mHeightRange.w > 0 && material.mTextures.z != 0xffffffffu ) {
            float3 step = float3( surface.mRelief.y );
            raised += weights.mLayers[layer] * material.mHeightRange.w *
                TerrainTriplanar( textures, material.mTextures.z, world, step, step, normal, material.mUVNormalSlope.xy ).r;
        }
    }

    return float4( world + normal * raised * share, point.w );
}

// The neighbours an odd vertex lies between on the coarser level's triangles, which split their
// quads along ( 1, 0 )-( 0, 1 ) ( kTerrainQuadCorners ).
int2 GetTerrainMorphOffset( uint2 odd, int step ) {
    return odd.x != 0 && odd.y != 0 ? int2( step, -step ) : odd.x != 0 ? int2( step, 0 ) : int2( 0, step );
}

// A vertex of the finer levels, morphed toward the next coarser one as it nears the distance at
// which that one takes over.
float4 GetTerrainDetailVertex( TerrainGrid terrain, TerrainSurfaceData surface, TerrainPatchPoint point, CameraInfo camera ) {
    float4 vertex = GetTerrainFinePoint( terrain, surface, point.mFine, camera );
    uint2 odd = point.mLocal & 1u;

    if ( all( odd == 0 ) ) {
        return vertex;
    }

    float takeover = surface.mRelief.x * exp2( float( point.mLevel + 1 ) - float( kTerrainDetailLevels ) );
    float morph = smoothstep( .75, 1, length( vertex.xyz - camera.mViewPosition.xyz ) / takeover );

    if ( morph <= 0 ) {
        return vertex;
    }

    int2 offset = GetTerrainMorphOffset( odd, int( 1u << point.mLevel ) );
    float4 coarse = .5 * ( GetTerrainFinePoint( terrain, surface, uint2( int2( point.mFine ) - offset ), camera ) +
                           GetTerrainFinePoint( terrain, surface, uint2( int2( point.mFine ) + offset ), camera ) );
    return lerp( vertex, coarse, morph );
}

// The patch's vertex in world space, morphed toward the next coarser level ( see above ), and its
// height in units in w.
float4 LoadMorphedTerrainVertex( TerrainGrid terrain, TerrainPatchPoint point, CameraInfo camera ) {
    if ( point.mLevel < kTerrainDetailLevels ) {
        return GetTerrainDetailVertex( terrain, LoadBufferValue<TerrainSurfaceData>( parameters.mSurface, 0 ), point, camera );
    }

    int2 grid = int2( point.mFine >> kTerrainDetailLevels );
    float4 vertex = LoadTerrainPoint( terrain, grid );
    float3 world = mul( terrain.mWorld, float4( vertex.xyz, 1 ) ).xyz;
    uint2 odd = point.mLocal & 1u;

    if ( all( odd == 0 ) || ( point.mEdges & kTerrainPatchTopLevel ) != 0 ) {
        return float4( world, vertex.w );
    }

    int2 offset = GetTerrainMorphOffset( odd, int( 1u << ( point.mLevel - kTerrainDetailLevels ) ) );
    float2 coarse = float2( LoadTerrainUnits( terrain, grid - offset ), LoadTerrainUnits( terrain, grid + offset ) );

    // Projected size of this level's node at the vertex, as TerrainShouldSplit measures nodes.
    float2 low = GetTerrainPlace( terrain, GetTerrainNodePoint( terrain, point.mLevel, point.mNode ) );
    float2 high = GetTerrainPlace( terrain, GetTerrainNodePoint( terrain, point.mLevel, point.mNode + 1u ) );
    float3 extent = mul( terrain.mWorld, float4( high.x - low.x, 0, high.y - low.y, 0 ) ).xyz;
    float size = max( abs( extent.x ), abs( extent.z ) );
    float distance = max( length( world - camera.mViewPosition.xyz ), kTerrainMinLodDistance );
    float pixels = size * 0.5 * camera.mScreenDimensions.y * camera.mProjection[1][1] / distance;

    float ratio = kTerrainTargetPatchPixels / max( pixels, 1e-5 );
    float morph = saturate( ( ratio - kTerrainMorphStart ) / ( 2 - kTerrainMorphStart ) );

    vertex.w = lerp( vertex.w, 0.5 * ( coarse.x + coarse.y ), morph );
    vertex.y = GetTerrainElevation( terrain, vertex.w );
    return float4( mul( terrain.mWorld, float4( vertex.xyz, 1 ) ).xyz, vertex.w );
}

TerrainVaryings GetTerrainVertex( uint vertexID, uint instanceID ) {
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    TerrainGrid terrain = GetDrawnTerrain();
    TerrainPatchPoint point = GetTerrainPatchPoint( terrain, vertexID, instanceID );
    float4 vertex = LoadMorphedTerrainVertex( terrain, point, camera );

    TerrainVaryings output;
    output.mPosition = CameraClipPosition( float4( vertex.xyz, 1 ), camera );
    output.mHeight = vertex.w;
    output.mWorld = vertex.xyz;
    output.mNormal = GetTerrainFineNormal( terrain, point.mFine );

    // Integer coordinates mark actual grid vertices even after height displacement.
    output.mGrid = float2( point.mFine ) / float( 1u << kTerrainDetailLevels );
    output.mUv = output.mGrid / float2( GetTerrainLastPoint( terrain ) );

    return output;
}

// Position only, for depth passes, and the UV their holes are looked up at.
float3 GetTerrainWorldPosition( uint vertexID, uint instanceID, out float2 uv ) {
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    TerrainGrid terrain = GetDrawnTerrain();
    TerrainPatchPoint point = GetTerrainPatchPoint( terrain, vertexID, instanceID );
    uv = float2( point.mFine ) / float( 1u << kTerrainDetailLevels ) / float2( GetTerrainLastPoint( terrain ) );
    return LoadMorphedTerrainVertex( terrain, point, camera ).xyz;
}

float4 GetTerrainClipPosition( uint vertexID, uint instanceID, out float2 uv ) {
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    return CameraClipPosition( float4( GetTerrainWorldPosition( vertexID, instanceID, uv ), 1 ), camera );
}
