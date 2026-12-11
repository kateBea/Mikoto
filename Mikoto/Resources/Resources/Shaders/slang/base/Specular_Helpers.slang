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

// KHR_materials_specular modifies the dielectric interface, before mixing in
// metal and before applying clearcoat/sheen. Strength also weights F90; merely
// tinting F0 leaves unwanted reflections when strength is zero.
// https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_specular#implementation
float3 GetSpecularInterfaceF0( float3 interfaceF0, float3 color ) {
    // HDR colour factors are legal. Clamp the interface product before strength.
    return saturate( interfaceF0 * color );
}

// IEC 61966-2-1 sRGB decoding of the specular colour texture.
float3 GetSpecularLinearColor( float3 color ) {
    return select( color <= 0.04045, color / 12.92, pow( ( color + 0.055 ) / 1.055, 2.4 ) );
}

// Schlick with an explicit grazing value: F = F0 + ( F90 - F0 ) ( 1 - |cos| )^5.
float3 GetSpecularFresnel( float3 f0, float f90, float cosine ) {
    return f0 + ( f90 - f0 ) * pow( 1.0 - saturate( abs( cosine ) ), 5.0 );
}

// Energy left for the diffuse base below the dielectric specular layer:
//
//   scale = 1 - max_rgb( F( F0 * strength, strength, cos ) )
//
// One scalar preserves the diffuse hue beneath coloured reflection.
float GetSpecularDiffuseScale( float3 dielectricF0, float strength, float cosine ) {
    float3 reflection = GetSpecularFresnel( dielectricF0 * strength, strength, cosine );

    return 1.0 - max( reflection.r, max( reflection.g, reflection.b ) );
}
