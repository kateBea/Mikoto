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

// Shapes and colours of canvas quads.

#pragma once

// The part of the pixel inside a rounded rectangle of this size, or on its border when stroke is
// above zero. local runs from 0 to 1 over the quad.
float GetCanvasShapeCoverage( float2 size, float rounding, float stroke, float2 local ) {
    float radius = clamp( rounding, 0.0, min( size.x, size.y ) * 0.5 );
    float2 corner = abs( ( local - 0.5 ) * size ) - size * 0.5 + radius;
    float distance = length( max( corner, float2( 0.0 ) ) ) + min( max( corner.x, corner.y ), 0.0 ) - radius;
    float edge = max( fwidth( distance ), 0.001 );
    float coverage = 1.0 - smoothstep( -edge, 0.0, distance );
    return stroke > 0.0 ? coverage * smoothstep( -stroke - edge, -stroke, distance ) : coverage;
}

float4 UnpackCanvasColor( uint packed ) {
    return float4( packed & 0xFFu, ( packed >> 8 ) & 0xFFu, ( packed >> 16 ) & 0xFFu, packed >> 24 ) / 255.0;
}

// What is added to a sprite, as much as its alpha says: white for a moment when it is hit.
float3 UnpackCanvasFlash( uint packed ) {
    float4 flash = UnpackCanvasColor( packed );
    return flash.rgb * flash.a;
}
