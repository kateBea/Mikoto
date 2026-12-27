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

// How much of a reflection the surroundings leave open. Occlusion measured for diffuse light would darken
// reflections wrongly: a mirror in a corner shows the room, it doesn't turn black.
//
// The open directions are a cone around the bent normal ( the mean open direction ), the reflection is a
// cone around the mirrored view, and what they share is what gets through:
// J. Jimenez and others, "Practical Realtime Strategies for Accurate Indirect Occlusion", 2016
// https://www.activision.com/cdn/research/Practical_Real_Time_Strategies_for_Accurate_Indirect_Occlusion_NEW%20VERSION_COLOR.pdf
//
// Without a bent normal: S. Lagarde, C. de Rousiers, "Moving Frostbite to Physically Based Rendering", 2014.

#pragma once

// The solid angle that two cones share, by the cosines of their half angles and of the angle between them.
float GetSharedSolidAngle( float cosFirst, float cosSecond, float cosBetween ) {
    float first = acos( clamp( cosFirst, -1.0, 1.0 ) );
    float second = acos( clamp( cosSecond, -1.0, 1.0 ) );
    float between = acos( clamp( cosBetween, -1.0, 1.0 ) );
    float difference = abs( first - second );

    // Wholly inside when they are closer than the difference, apart when farther than the sum.
    float share = 1.0 - saturate( ( between - difference ) / max( first + second - difference, 1e-4 ) );
    return smoothstep( 0.0, 1.0, share ) * ( 1.0 - max( cosFirst, cosSecond ) );
}

float GetSpecularOcclusion( float3 openDirection, float visibility, float3 reflection, float roughness ) {
    // A cone around the normal with this half angle sees this part of a cosine-weighted hemisphere.
    float cosOpen = sqrt( 1.0 - saturate( visibility ) );

    // Where a GGX lobe falls to about a tenth, fitted.
    float cosLobe = exp2( -3.32193 * roughness * roughness );
    float shared = GetSharedSolidAngle( cosOpen, cosLobe, dot( openDirection, reflection ) ) / max( 1.0 - cosLobe, 1e-4 );

    // A mirror's lobe is a line, which has no solid angle to compare; and nothing is wholly closed off.
    return lerp( visibility, 1.0, saturate( shared ) );
}

float GetSpecularOcclusion( float NdotV, float visibility, float roughness ) {
    return saturate( pow( NdotV + visibility, exp2( -16.0 * roughness - 1.0 ) ) - 1.0 + visibility );
}
