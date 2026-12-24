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

// Mikoto's side of CORTAO ( Circular Occluder Ray-Traced Ambient Occlusion, Daniel Isheden;
// Carbon Engine implementation v1.0.0, MIT, vendored unmodified under vendor/CORTAO ).
// It supplies the inputs the upstream headers ask for through callbacks:
//
//   - view-space normals from the G-buffer's world normals ( n_view = R_view n_world );
//   - linear depth from the G-buffer's view position ( d = -z_view, 0 for sky );
//   - the per-pass constants, derived from the camera on the GPU ( PopulateMainPassParameters
//     in the upstream CORTAOParameters.h, ported below ).
//
// Every texture read is an integer Load, emulating the nearest / border-zero SampleLevel and
// Gather the upstream recommends; that keeps all backends free of the SM 6.7 requirement.

#pragma once

#include "Camera_Helpers.slang"
#include "Memory_Helpers.slang"

#define CORTAO_PACKED_NORMAL_BITS 10

static const uint kCortaoMaxMips = 8;
static const uint kCortaoGroupSize = 8;
static const uint kCortaoMainGroupSize = 16;

// User settings, after the upstream CORTAOConfigurationParameters.
struct CortaoSettings {
    float mMaxScreenRadius;   // Largest sampled radius as a fraction of the screen height.
    float mMipBias;
    float mMaxSlopeCompensation;
    float mBackfaceThreshold;
    float mBackfaceBoost;
    float mFilterDepthSensitivity;
    float mFilterNormalSensitivity;
    uint mRandomSeed;
};

// World-space normal stored as n 0.5 + 0.5 in the G-buffer, rotated into view space.
float3 CortaoViewNormal( Texture2D<float4> normals, int2 pixel, CameraInfo camera ) {
    float3 world = normals.Load( int3( pixel, 0 ) ).xyz * 2.0 - 1.0;

    return normalize( mul( ( float3x3 )camera.mViewMatrix, world ) );
}

// Nearest texel of uv in a level of size `size`, or none outside it ( border clamping ).
bool CortaoTexel( float2 uv, uint2 size, out int2 texel ) {
    texel = int2( floor( uv * float2( size ) ) );

    return all( texel >= 0 ) && all( texel < int2( size ) );
}
