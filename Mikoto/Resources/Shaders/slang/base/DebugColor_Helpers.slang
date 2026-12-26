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

// Colors for debug views that tell numbers apart.

#pragma once

static const float kDebugColorMinimum = 0.2;

// Spreads the bits of a number, so that neighbors have nothing in common.
uint HashDebugId( uint id ) {
    id ^= id >> 16;
    id *= 0x7feb352du;
    id ^= id >> 15;
    id *= 0x846ca68bu;
    id ^= id >> 16;
    return id;
}

// A color for a number: always the same one, whatever the camera or the frame, and never near black.
float3 GetDebugColor( uint id ) {
    uint hash = HashDebugId( id );
    float3 color = float3( hash & 255u, ( hash >> 8 ) & 255u, ( hash >> 16 ) & 255u ) / 255.0;
    return kDebugColorMinimum + ( 1.0 - kDebugColorMinimum ) * color;
}

// Level 0 is grey: only what is simplified stands out, from green to violet as it gets coarser.
static const uint kLodColorCount = 8;
static const float3 kLodColors[kLodColorCount] = {
    float3( 0.62, 0.62, 0.62 ), float3( 0.25, 0.75, 0.35 ), float3( 0.70, 0.82, 0.20 ), float3( 0.98, 0.76, 0.18 ),
    float3( 0.95, 0.48, 0.15 ), float3( 0.87, 0.22, 0.22 ), float3( 0.78, 0.25, 0.62 ), float3( 0.48, 0.32, 0.86 )
};

float3 GetLodColor( uint level ) {
    return kLodColors[min( level, kLodColorCount - 1 )];
}
