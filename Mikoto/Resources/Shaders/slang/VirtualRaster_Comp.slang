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

// Draws small clusters: a group each. Graphics cards shade triangles in blocks of 2 x 2 pixels and set each one up on its
// own, which costs more than walking the few pixels under a triangle of about a pixel's size.
//
// Corners snap to 1/256 pixel and edges follow the top-left rule, as the graphics card does it, so both kinds of clusters
// meet without gaps. Karis and others, "Nanite: A Deep Dive", 2021.
// https://advances.realtimerendering.com/s2021/Karis_Nanite_SIGGRAPH_Advances_2021_final.pdf

#include "base/Animation_Helpers.slang"
#include "base/Camera_Helpers.slang"
#include "base/Material_Helpers.slang"
#include "base/VirtualDraw.slang"
#include "base/VirtualRaster.slang"
#include "base/VisibilityBufferRaster_Helpers.slang"

struct Parameters {
    uint64_t mScene;
    uint64_t mClusters;
    uint64_t mHead;
    uint64_t mCamera;
    uint64_t mTarget;
    uint mFirstEntry;// of this list among all of them
    uint mCapacity;
    uint mWidth;
    uint mHeight;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

static const int kSubpixelBits = 8;
static const int kSubpixels = 1 << kSubpixelBits;

groupshared float3 gWorlds[kVirtualMaxVertices];
groupshared float3 gPlaces[kVirtualMaxVertices];// in pixels, and depth; a depth below 0 is in front of the picture

int Cross( int2 a, int2 b ) {
    return a.x * b.y - a.y * b.x;
}

// What an edge function must reach. A pixel on an edge belongs to the triangle right of or below it.
int GetEdgeLimit( int2 edge ) {
    return edge.y < 0 || ( edge.y == 0 && edge.x > 0 ) ? 0 : 1;
}

void DrawTriangle( uint3 corners, uint entry, uint triangle ) {
    float3 places[3] = { gPlaces[corners.x], gPlaces[corners.y], gPlaces[corners.z] };
    if ( min( places[0].z, min( places[1].z, places[2].z ) ) < 0.0 ) {
        return;
    }

    int2 a = int2( round( places[0].xy * float( kSubpixels ) ) );
    int2 b = int2( round( places[1].xy * float( kSubpixels ) ) );
    int2 c = int2( round( places[2].xy * float( kSubpixels ) ) );
    int area = Cross( b - a, c - a );
    if ( area == 0 ) {
        return;
    }

    float3 depths = float3( places[0].z, places[1].z, places[2].z );
    if ( area < 0 ) {
        int2 other = b;
        b = c;
        c = other;
        depths = depths.xzy;
        area = -area;
    }

    // Pixels whose centers can lie inside.
    int2 first = max( ( min( a, min( b, c ) ) + kSubpixels / 2 - 1 ) >> kSubpixelBits, int2( 0 ) );
    int2 last = min( ( max( a, max( b, c ) ) - kSubpixels / 2 ) >> kSubpixelBits, int2( parameters.mWidth, parameters.mHeight ) - 1 );
    int2 center = ( first << kSubpixelBits ) + kSubpixels / 2;

    // Each edge function is the weight of the corner across from it.
    int3 row = int3( Cross( c - b, center - b ), Cross( a - c, center - c ), Cross( b - a, center - a ) );
    int3 stepX = -int3( c.y - b.y, a.y - c.y, b.y - a.y ) * kSubpixels;
    int3 stepY = int3( c.x - b.x, a.x - c.x, b.x - a.x ) * kSubpixels;
    int3 limits = int3( GetEdgeLimit( c - b ), GetEdgeLimit( a - c ), GetEdgeLimit( b - a ) );

    for ( int y = first.y; y <= last.y; ++y ) {
        int3 weights = row;
        for ( int x = first.x; x <= last.x; ++x ) {
            if ( all( weights >= limits ) ) {
                float depth = saturate( dot( float3( weights ), depths ) / float( area ) );
                InterlockedMinBufferUint64( parameters.mTarget, ( uint( y ) * parameters.mWidth + uint( x ) ) * sizeof( uint64_t ), PackVirtualRaster( depth, entry, triangle ) );
            }

            weights += stepX;
        }

        row += stepY;
    }
}

[shader( "compute" )]
[numthreads( kVirtualDrawThreads, 1, 1 )]
void main( uint thread : SV_GroupIndex, uint3 group : SV_GroupID ) {
    uint2 entry;
    if ( !LoadVirtualDraw( parameters.mClusters, parameters.mHead, parameters.mCapacity, group, entry ) ) {
        return;
    }

    GeometryInstance instance = LoadVirtualDrawInstance( LoadGeometryScene( parameters.mScene ), entry );
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    uint vertexCount = instance.mVirtual.mCluster.GetVertexCount();
    uint triangleCount = instance.mVirtual.mCluster.GetTriangleCount();

    for ( uint vertex = thread; vertex < vertexCount; vertex += kVirtualDrawThreads ) {
        float4 world = ApplySkinningPosition( PullPositionVertex( instance, vertex ), instance );
        float4 clip = CameraClipPosition( world, camera );
        float2 place = clip.xy / clip.w * float2( 0.5, -0.5 ) + 0.5;
        gWorlds[vertex] = world.xyz;
        gPlaces[vertex] = clip.w > 0.0 ? float3( place * float2( parameters.mWidth, parameters.mHeight ), clip.z / clip.w ) : float3( -1.0 );
    }

    GroupMemoryBarrierWithGroupSync();

    uint index = parameters.mFirstEntry + group.y * kVirtualDrawRow + group.x;
    for ( uint triangle = thread; triangle < triangleCount; triangle += kVirtualDrawThreads ) {
        uint3 corners = LoadVirtualTriangle( instance.mVirtual, triangle );
        if ( !IsVisibilityBackfaceCulled( instance.mFaceFlags, gWorlds[corners.x], gWorlds[corners.y], gWorlds[corners.z], camera.mViewPosition.xyz ) ) {
            DrawTriangle( corners, index, triangle );
        }
    }
}
