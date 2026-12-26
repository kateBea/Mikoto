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

// How far light spreads under a surface: Burley's normalized diffusion, one curve per channel.
//
//   R( r ) = A s ( e^( -s r ) + e^( -s r / 3 ) ) / ( 8 pi r ),   s = ( 1.85 - A + 7 | A - 0.8 |^3 ) / l
//
// with A the color the light comes back in and l the mean free path.
// Christensen and Burley, "Approximate Reflectance Profiles for Efficient Subsurface Scattering", 2015.
// https://graphics.pixar.com/library/ApproxBSSRDF/
// Golubev, "Efficient Screen-Space Subsurface Scattering Using Burley's Normalized Diffusion in Real-Time", 2018.
// https://advances.realtimerendering.com/s2018/Efficient%20screen%20space%20subsurface%20scattering%20Siggraph%202018.pdf

#pragma once

static const float kProfilePi = 3.14159265;
static const float kShortestMeanFreePath = 1e-6;

/** s, in one over metres. */
float3 GetSubsurfaceRate( float3 albedo, float3 meanFreePath ) {
    float3 away = abs( albedo - 0.8 );
    return ( 1.85 - albedo + 7.0 * away * away * away ) / max( meanFreePath, kShortestMeanFreePath );
}

/** R( r ) without its color; it integrates to 1 over the plane. */
float3 GetSubsurfaceProfile( float3 rate, float radius ) {
    float3 decay = exp( -rate * radius / 3.0 );
    return rate * ( decay * decay * decay + decay ) / ( 8.0 * kProfilePi * max( radius, 1e-7 ) );
}

/** The radius that a share u of the light doesn't get past, times s: the inverse of 1 - e^( -x ) / 4 - 3 e^( -x / 3 ) / 4. */
float SampleSubsurfaceRadius( float u ) {
    float left = max( 1.0 - u, 1e-6 );
    float g = 1.0 + 4.0 * left * ( 2.0 * left + sqrt( 1.0 + 4.0 * left * left ) );
    float n = pow( g, -1.0 / 3.0 );
    float p = g * n * n;
    return 3.0 * log( ( 1.0 + p + n ) / ( 4.0 * left ) );
}

/** The light left behind a slab of this thickness, in metres. */
float3 GetSubsurfaceTransmittance( float3 rate, float thickness ) {
    float3 decay = exp( -rate * thickness / 3.0 );
    return 0.25 * ( decay * decay * decay + 3.0 * decay );
}
