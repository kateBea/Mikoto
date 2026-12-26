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

// Marks the pages on which a caster's shadow changed: where it was and where it is now, and every frame those of casters
// whose vertices move.

#include "base/Geometry_Helpers.slang"
#include "base/Geometry_Types.slang"
#include "base/Memory_Helpers.slang"
#include "base/ShadowPages.slang"

struct Parameters {
    uint64_t mFrame;
    uint64_t mBoxes;// center and extent of each change; 0: the world's instances
    uint64_t mScene;
    uint mCount;
    uint mPadding;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

static const uint kMostMarks = 8;// across, for one box: more than that and larger marks do

// How much a skeleton may reach beyond the bounds of its mesh.
static const float kPosedReach = 2.0;

// Wind that moves a caster by less than this many texels leaves the page as it is; pages are drawn again now and then anyway.
static const float kSteadyTexels = 2.0;

[shader( "compute" )]
[numthreads( 64, 1, 1 )]
void main( uint thread : SV_DispatchThreadID ) {
    if ( thread >= parameters.mCount ) {
        return;
    }

    float3 center;
    float3 extent;
    float sway = 0.0;// of what only wind moves
    if ( parameters.mBoxes != 0 ) {
        center = LoadBufferValue<float4>( parameters.mBoxes, thread * 2 * sizeof( float4 ) ).xyz;
        extent = LoadBufferValue<float4>( parameters.mBoxes, ( thread * 2 + 1 ) * sizeof( float4 ) ).xyz;
    }
    else {
        GeometrySceneRecord scene = LoadGeometryScene( parameters.mScene );
        GeometryInstanceRecord record = LoadGeometryInstanceRecord( scene, thread );
        bool moves = ( record.mFlags & kGeometryWindBit ) != 0 || record.mPalette != 0 || record.mDeformation != 0;
        if ( ( record.mFlags & kGeometryLiveBit ) == 0 || ( record.mFlags & kGeometryDecalMeshBit ) != 0 || !moves ) {
            return;
        }

        center = record.mCenter;
        extent = record.mExtent;
        sway = record.mPalette == 0 && record.mDeformation == 0 ? GetGeometrySway( scene, record ) : 0.0;
        if ( ( record.mFlags & kGeometryCullableBit ) == 0 ) {
            extent = float3( length( extent ) * kPosedReach );
        }
    }

    ShadowPagesHead head = LoadShadowPages( parameters.mFrame );
    for ( uint level = 0; level < head.mLevels; ++level ) {
        if ( sway > 0.0 && sway < GetShadowTexel( head, level ) * kSteadyTexels ) {
            break;
        }

        ShadowPageRectangle rectangle = GetShadowRectangle( head, parameters.mFrame, level, center, extent );
        if ( rectangle.mIsEmpty ) {
            continue;
        }

        uint mark = 0;
        while ( mark + 1 < kShadowMarkLevels && any( ( rectangle.mLast >> mark ) - ( rectangle.mFirst >> mark ) >= int( kMostMarks ) ) ) {
            ++mark;
        }

        for ( int y = rectangle.mFirst.y >> mark; y <= rectangle.mLast.y >> mark; ++y ) {
            for ( int x = rectangle.mFirst.x >> mark; x <= rectangle.mLast.x >> mark; ++x ) {
                uint2 bit = GetShadowMark( level, mark, uint2( int2( x, y ) ) );
                InterlockedOrBufferUint( head.mStale, bit.x, bit.y );
            }
        }
    }
}
