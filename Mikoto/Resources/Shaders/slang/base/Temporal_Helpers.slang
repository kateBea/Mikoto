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

// What the passes of temporal anti-aliasing share ( renderer/TemporalModule ).

#pragma once

#include "Base.slang"
#include "Memory_Helpers.slang"

// Mirrors TemporalFrame in TemporalModule.cc.
struct TemporalFrame {
    // Without the film shift, and turned but not moved: positions are relative to the camera, which
    // keeps motion exact far from the world's origin.
    float4x4 mPreviousTurnedViewProjection;
    float4 mCameraStep;// where the camera is, less where it was

    float2 mFilmShift;// of this frame's picture, in pixels, down positive
    float mExposure;  // to what the eye sees; only to weigh colors against each other
    float mSharpness;

    uint2 mSize;       // of the picture
    uint2 mHistorySize;// of the kept one
    uint mHasHistory;
    uint mHasOpaqueColor;

    // Motion of meshes.
    uint64_t mScene;
    uint64_t mPreviousTransforms;// three rows per instance
    uint mWindCount;             // the last frame's wind follows this many samples of the current one
    uint mPadding;
};

// The sky's distance, which 0 stands for in the depth buffer's place.
static const float kTemporalSkyDistance = 65000.0;

// Fits a half.
static const float kBrightestColor = 65000.0;

/** A distance to compare: the sky is behind everything. */
float GetTemporalDistance( float distance ) {
    return distance > 0.0 ? distance : kTemporalSkyDistance;
}

float GetLargestChannel( float3 color ) {
    return max( color.r, max( color.g, color.b ) );
}

// Colors are compared and mixed as they look, so that one lamp doesn't outweigh its neighbors:
//   t = e c / ( 1 + max( e c ) ),   c = t / ( e ( 1 - max( t ) ) )
float3 CompressColor( float3 color, float exposure ) {
    float3 seen = max( color, 0.0 ) * exposure;
    return seen / ( 1.0 + GetLargestChannel( seen ) );
}

float3 ExpandColor( float3 compressed, float exposure ) {
    compressed = max( compressed, 0.0 );
    return min( compressed / ( max( 1.0 - GetLargestChannel( compressed ), 1e-6 ) * exposure ), kBrightestColor );
}

float3 ToYCoCg( float3 color ) {
    return float3( dot( color, float3( 0.25, 0.5, 0.25 ) ), dot( color, float3( 0.5, 0.0, -0.5 ) ), dot( color, float3( -0.25, 0.5, -0.25 ) ) );
}

float3 FromYCoCg( float3 color ) {
    float base = color.x - color.z;
    return float3( base + color.y, color.x + color.z, base - color.y );
}
