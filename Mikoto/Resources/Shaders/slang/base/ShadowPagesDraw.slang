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

// Draws casters into the pages of the sun's virtual shadow map ( base/ShadowPages.slang ). A level is one picture of
// 16,384 x 16,384 pixels that exists nowhere: the pixel shader looks up the page each pixel lies on and keeps the depth
// there if the page is drawn this frame. Clip planes cut away what lies outside the rectangle around such pages.

#pragma once

#include "ShadowPages.slang"

float4 GetShadowPagesClip( uint64_t frame, uint level, float4 position ) {
    ShadowPagesHead head = LoadShadowPages( frame );
    uint4 rectangle = LoadBufferValue<uint4>( head.mDrawn, GetShadowRectangleOffset( head.mLevels, level ) );
    float2 page = float2( position.x * 0.5 + 0.5, 0.5 - position.y * 0.5 ) * float( kShadowWindowSide );
    return float4( page - float2( rectangle.xy ), float2( rectangle.zw + 1 ) - page );
}

void StoreShadowPage( uint64_t frame, uint level, float4 position ) {
    ShadowPagesHead head = LoadShadowPages( frame );
    int2 texel = int2( position.xy );
    int2 page = LoadShadowWindow( frame, level ) + ( texel >> kShadowPageBits );
    uint entry = LoadBufferValue<uint>( head.mTable, GetShadowTableIndex( level, page ) * sizeof( uint ) );

    if ( ( entry & kShadowPageDrawnBit ) != 0 ) {
        uint offset = GetShadowTexelOffset( entry & kShadowPagePlaceMask, uint2( texel ) & ( kShadowPageSide - 1 ) );
        InterlockedMinBufferUint( head.mPool, offset, asuint( saturate( position.z ) ) );// orders positive floats, too
    }
}
