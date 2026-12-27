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

// Bumps smaller than a pixel make a glossy surface sparkle: each picture catches another of their
// glints. Seen from afar they are roughness, so a surface gets rougher by how much its normal turns
// within a pixel:
//
//   alpha'^2 = alpha^2 + min( 2 s^2 ( |dN/dx|^2 + |dN/dy|^2 ), k )
//
// Tokuyoshi and Kaplanyan, "Improved Geometric Specular Antialiasing", I3D 2019.

#pragma once

static const float kPixelFilterVariance = 0.15915494;// s^2 = 1 / ( 2 pi )
static const float kMostAddedRoughness = 0.18;       // k

/** @p roughness is perceptual: alpha is its square. @p dx, @p dy: how the shaded normal changes over a pixel. */
float SoftenGlints( float roughness, float3 dx, float3 dy ) {
    float variance = kPixelFilterVariance * ( dot( dx, dx ) + dot( dy, dy ) );
    float alpha = roughness * roughness;
    return sqrt( sqrt( saturate( alpha * alpha + min( 2.0 * variance, kMostAddedRoughness ) ) ) );
}
