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

// Tangent-space normal maps. Red and green hold the X and Y of a unit vector; the third channel is
// never read, so maps compressed to two channels ( BC5 ) and full ones look the same.

#pragma once

/** The normal of a texel: Z = sqrt( 1 - X² - Y² ), pointing out of the surface. */
float3 UnpackNormal( float2 texel ) {
    float2 xy = texel * 2.0 - 1.0;
    return float3( xy, sqrt( saturate( 1.0 - dot( xy, xy ) ) ) );
}
