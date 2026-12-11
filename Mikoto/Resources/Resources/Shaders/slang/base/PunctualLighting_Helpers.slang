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

#pragma once

#include "LightInfo.slang"

// Squared cosine-space falloff from KHR_lights_punctual. Share this between
// surfaces, volumes and traced lights so a cone keeps the same profile in each.
// https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_lights_punctual#inner-and-outer-cone-angles
static const float MinimumSpotCosineWidth = 0.001;

// a = saturate( ( cos - cos_outer ) / ( cos_inner - cos_outer ) )^2
float GetSpotConeAttenuation( float cosine, float innerCosine, float outerCosine ) {
    // The editor and legacy scenes also allow equal angles for a hard edge.
    if ( innerCosine <= outerCosine ) {
        return cosine >= outerCosine ? 1.0 : 0.0;
    }

    float scale = 1.0 / max( MinimumSpotCosineWidth, innerCosine - outerCosine );
    float attenuation = saturate( ( cosine - outerCosine ) * scale );

    return attenuation * attenuation;
}

// Match the exact zero-support regions of the surface point/spot attenuation.
// Cluster bounds are conservative; reject these pixels before BRDF and shadow work,
// including when a dense cluster contains many lights whose bounds overlap its AABB.
bool IsPunctualLightContributing( LightInfo light, float3 worldPosition ) {
    if ( light.mActiveLightType != LIGHT_TYPE_POINT && light.mActiveLightType != LIGHT_TYPE_SPOT ) {
        return true;
    }

    float3 toLight = light.mPosition.xyz - worldPosition;
    float distanceSquared = dot( toLight, toLight );
    if ( distanceSquared >= light.mRadius * light.mRadius ) {
        return false;
    }

    if ( light.mActiveLightType == LIGHT_TYPE_SPOT ) {
        float3 incoming = toLight / max( sqrt( distanceSquared ), 1e-5 );
        float cosine = dot( normalize( -light.mDirection.xyz ), incoming );
        return GetSpotConeAttenuation( cosine, light.mCutOff, light.mOuterCutOff ) > 0.0;
    }

    return true;
}
