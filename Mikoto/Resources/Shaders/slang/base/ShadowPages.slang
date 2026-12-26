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

// Virtual shadow maps of the sun ( ShadowPages in Passes/ShadowPages.hh ): twelve maps around the camera, each twice as wide
// as the last and 16,384 texels across, of which only the pages that the picture needs exist. A page is 128 x 128 texels and
// is drawn again only when something in it changed.
//
//   the light's plane   x = right . p,  y = down . p,  depth = forward . p, in meters
//   a level's texel     t = finest * 2^level
//   a page              floor( ( x, y ) / ( 128 t ) ), counted from the world's origin
//
// Each level keeps a window of 128 x 128 pages around the camera. Its table is a ring: a page keeps its place in it while
// the window moves on.
//
// https://dev.epicgames.com/documentation/unreal-engine/virtual-shadow-maps-in-unreal-engine
// Stephano, "Sparse Virtual Shadow Maps": https://ktstephano.github.io/rendering/stratusgfx/svsm

#pragma once

#include "BufferReference.slang"

static const uint kShadowPageMaxLevels = 16;
static const uint kShadowPageBits = 7;
static const uint kShadowPageSide = 1u << kShadowPageBits;// texels
static const uint kShadowPageTexels = kShadowPageSide * kShadowPageSide;
static const uint kShadowWindowSide = 128;// pages
static const uint kShadowWindowPages = kShadowWindowSide * kShadowWindowSide;

// Things that aren't in the depth buffer, such as fog and glass, find their shadows in the middle of these levels.
static const uint kShadowCoarseLevel = 8;
static const uint kShadowCoarsePages = 8;

// An entry of the table: a page of the pool, and
static const uint kShadowPageHereBit = 1u << 31;
static const uint kShadowPageDrawnBit = 1u << 30;// it is drawn this frame
static const uint kShadowPagePlaceMask = 0xffffu;

// ShadowPagesFrame::mFlags
static const uint kShadowPagesResetBit = 1u << 0;// nothing in the tables counts yet
static const uint kShadowPagesStaleBit = 1u << 1;// every page has to be drawn again
static const uint kShadowPagesOrthographicBit = 1u << 2;// the camera has no perspective

// Numbers that the passes count, 4 bytes each.
static const uint kShadowCountFree = 0;
static const uint kShadowCountSpare = 1;
static const uint kShadowCountTaken = 2;
static const uint kShadowCountDrawn = 3;
static const uint kShadowCountWanted = 4;
static const uint kShadowCounts = 8;

// Marks, a bit per page, then per 2 x 2 pages and so on up to one for the whole window.
static const uint kShadowMarkLevels = 8;
static const uint kShadowMarkWords = 685;

struct ShadowPagesFrame {
    float4 mRight;  // and the finest level's texel in meters
    float4 mDown;   // and where the depth begins along the light
    float4 mForward;// and how far it goes on
    float4 mEye;    // and a pixel's width at distance 1, or anywhere without perspective

    uint64_t mTable; // an entry per level and page
    uint64_t mPool;  // depth of the pages, one after another
    uint64_t mWanted;// per table entry: the picture needs it
    uint64_t mOwners;// per page of the pool: its table entry + 1, then its page's x and y
    uint64_t mLists; // pages of the pool, three lists: free, not wanted, to be drawn
    uint64_t mCounts;
    uint64_t mStale; // marks where casters changed
    uint64_t mDrawn; // marks of the pages drawn this frame, then for each level a rectangle around them

    uint mLevels;
    uint mPoolPages;
    float mBias;// levels coarser than the picture's pixels
    uint mFlags;

    uint mFrame;
    uint mNoise;// changes each frame when something averages over frames
    uint mRays; // toward the sun's disk
    float mSunRadius;// tangent of its angle

    int4 mOrigins[kShadowPageMaxLevels];// each window's first page
};

// Without the windows, which are loaded one at a time.
struct ShadowPagesHead {
    float4 mRight;
    float4 mDown;
    float4 mForward;
    float4 mEye;

    uint64_t mTable;
    uint64_t mPool;
    uint64_t mWanted;
    uint64_t mOwners;
    uint64_t mLists;
    uint64_t mCounts;
    uint64_t mStale;
    uint64_t mDrawn;

    uint mLevels;
    uint mPoolPages;
    float mBias;
    uint mFlags;

    uint mFrame;
    uint mNoise;
    uint mRays;
    float mSunRadius;
};

ShadowPagesHead LoadShadowPages( uint64_t frame ) {
    return LoadBufferValue<ShadowPagesHead>( frame, 0 );
}

int2 LoadShadowWindow( uint64_t frame, uint level ) {
    return LoadBufferValue<int2>( frame, sizeof( ShadowPagesHead ) + level * sizeof( int4 ) );
}

float GetShadowTexel( ShadowPagesHead head, uint level ) {
    return head.mRight.w * float( 1u << level );
}

float2 GetShadowPlane( ShadowPagesHead head, float3 world ) {
    return float2( dot( head.mRight.xyz, world ), dot( head.mDown.xyz, world ) );
}

bool IsInShadowWindow( int2 page, int2 window ) {
    return all( page >= window ) && all( page < window + int( kShadowWindowSide ) );
}

uint GetShadowTableIndex( uint level, int2 page ) {
    uint2 place = uint2( page ) & ( kShadowWindowSide - 1 );
    return level * kShadowWindowPages + place.y * kShadowWindowSide + place.x;
}

uint GetShadowTexelOffset( uint place, uint2 texel ) {
    return ( place * kShadowPageTexels + texel.y * kShadowPageSide + texel.x ) * sizeof( uint );
}

/** The level whose texels are about as large as a pixel at a point, and whose window reaches it. */
uint GetShadowLevel( ShadowPagesHead head, float3 world ) {
    float distance = ( head.mFlags & kShadowPagesOrthographicBit ) != 0 ? 1.0 : length( world - head.mEye.xyz );
    float2 away = abs( GetShadowPlane( head, world - head.mEye.xyz ) );

    // Two pages less than half a window: the camera isn't at its center exactly.
    float reach = float( ( kShadowWindowSide / 2 - 2 ) * kShadowPageSide );
    float wanted = max( distance * head.mEye.w * exp2( head.mBias ), max( away.x, away.y ) / reach );
    return uint( clamp( ceil( log2( max( wanted / head.mRight.w, 1.0 ) ) ), 0.0, float( head.mLevels - 1 ) ) );
}

// ---------------------------------------------------------------------------------------------------------------------
// Marks
// ---------------------------------------------------------------------------------------------------------------------

uint GetShadowMarkStart( uint mark ) {
    static const uint kStarts[kShadowMarkLevels] = { 0, 512, 640, 672, 680, 682, 683, 684 };
    return kStarts[mark];
}

uint2 GetShadowMark( uint level, uint mark, uint2 place ) {
    uint bit = place.y * ( kShadowWindowSide >> mark ) + place.x;
    return uint2( ( level * kShadowMarkWords + GetShadowMarkStart( mark ) + bit / 32 ) * sizeof( uint ), 1u << ( bit % 32 ) );
}

bool IsShadowMarked( uint64_t marks, uint level, uint mark, uint2 place ) {
    uint2 bit = GetShadowMark( level, mark, place );
    return ( LoadBufferValue<uint>( marks, bit.x ) & bit.y ) != 0;
}

// Where a level's rectangle lies, behind the marks: first and last page of the window.
uint GetShadowRectangleOffset( uint levels, uint level ) {
    return ( ( levels * kShadowMarkWords + 3 ) / 4 * 4 + level * 4 ) * sizeof( uint );
}

struct ShadowPageRectangle {
    int2 mFirst;// in the window
    int2 mLast;
    bool mIsEmpty;
};

/** The pages of a window that a box throws its shadow on. */
ShadowPageRectangle GetShadowRectangle( ShadowPagesHead head, uint64_t frame, uint level, float3 center, float3 extent ) {
    float side = GetShadowTexel( head, level ) * float( kShadowPageSide );
    float2 middle = GetShadowPlane( head, center );
    float2 reach = float2( dot( abs( head.mRight.xyz ), extent ), dot( abs( head.mDown.xyz ), extent ) );
    int2 window = LoadShadowWindow( frame, level );

    // Far beyond the window numbers would not fit an integer.
    float2 first = clamp( floor( ( middle - reach ) / side ) - float2( window ), -1.0, float( kShadowWindowSide ) );
    float2 last = clamp( floor( ( middle + reach ) / side ) - float2( window ), -1.0, float( kShadowWindowSide ) );

    ShadowPageRectangle rectangle;
    rectangle.mIsEmpty = any( last < 0.0 ) || any( first >= float( kShadowWindowSide ) );
    rectangle.mFirst = max( int2( first ), 0 );
    rectangle.mLast = min( int2( last ), int( kShadowWindowSide ) - 1 );
    return rectangle;
}

/** Whether a box throws a shadow on any page that is drawn this frame. */
bool TouchesDrawnShadowPage( uint64_t frame, uint level, float3 center, float3 extent ) {
    ShadowPagesHead head = LoadShadowPages( frame );
    ShadowPageRectangle rectangle = GetShadowRectangle( head, frame, level, center, extent );
    if ( rectangle.mIsEmpty ) {
        return false;
    }

    // The marks that cover it with 2 x 2 at most.
    int2 size = rectangle.mLast - rectangle.mFirst;
    uint mark = 0;
    while ( mark + 1 < kShadowMarkLevels && any( ( rectangle.mLast >> mark ) - ( rectangle.mFirst >> mark ) > 1 ) ) {
        ++mark;
    }

    uint2 first = uint2( rectangle.mFirst ) >> mark;
    uint2 last = uint2( rectangle.mLast ) >> mark;
    return IsShadowMarked( head.mDrawn, level, mark, first ) || IsShadowMarked( head.mDrawn, level, mark, last ) ||
        IsShadowMarked( head.mDrawn, level, mark, uint2( first.x, last.y ) ) || IsShadowMarked( head.mDrawn, level, mark, uint2( last.x, first.y ) );
}
