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

// The color of things that glow because they are hot.

#pragma once

// Chromaticity on the Planckian locus, a cubic fit for 1667 K to 25000 K by Kim and others ( US patent 7024034 ),
// as collected at https://en.wikipedia.org/wiki/Planckian_locus#Approximation
float2 GetPlanckianChromaticity( float kelvin ) {
    float t = clamp( kelvin, 1667.0, 25000.0 );
    float r = 1000.0 / t;
    float x = t <= 4000.0 ? ( ( -0.2661239 * r - 0.2343589 ) * r + 0.8776956 ) * r + 0.179910
                          : ( ( -3.0258469 * r + 2.1070379 ) * r + 0.2226347 ) * r + 0.240390;
    float y = t <= 2222.0 ? ( ( -1.1063814 * x - 1.34811020 ) * x + 2.18555832 ) * x - 0.20219683
            : t <= 4000.0 ? ( ( -0.9549476 * x - 1.37418593 ) * x + 2.09137015 ) * x - 0.16748867
                          : ( ( 3.0817580 * x - 5.87338670 ) * x + 3.75112997 ) * x - 0.37001483;
    return float2( x, y );
}

/** The linear color of a black body, its brightest channel at 1. Below 1667 K it stays the deepest red of the fit. */
float3 GetBlackBodyColor( float kelvin ) {
    float2 xy = GetPlanckianChromaticity( kelvin );
    float3 xyz = float3( xy.x / xy.y, 1.0, ( 1.0 - xy.x - xy.y ) / xy.y );
    float3 rgb = float3( dot( float3( 3.2404542, -1.5371385, -0.4985314 ), xyz ), dot( float3( -0.9692660, 1.8760108, 0.0415560 ), xyz ),
        dot( float3( 0.0556434, -0.2040259, 1.0572252 ), xyz ) );
    rgb = max( rgb, 0.0 );
    return rgb / max( rgb.r, max( rgb.g, rgb.b ) );
}
