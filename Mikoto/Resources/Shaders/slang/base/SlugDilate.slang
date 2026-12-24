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

// Slug shader code Copyright 2017 by Eric Lengyel.
// SPDX-License-Identifier: MIT OR Apache-2.0
// From EricLengyel/Slug at https://github.com/EricLengyel/Slug.git.
// Integration change: extracted the function from the vertex entry point. The originals, license
// and NOTICE are in ../Vendor/Slug.

// Grows a glyph's quad by half a pixel on screen, under any projection, so that the antialiased
// edge of a letter that touches its bounds isn't cut off.

#pragma once

float2 SlugDilate( float4 pos, float4 tex, float4 jac, float4 m0, float4 m1, float4 m3, float2 dim, out float2 vpos ) {
    float2 n = normalize( pos.zw );
    float s = dot( m3.xy, pos.xy ) + m3.w;
    float t = dot( m3.xy, n );

    float u = ( s * dot( m0.xy, n ) - t * ( dot( m0.xy, pos.xy ) + m0.w ) ) * dim.x;
    float v = ( s * dot( m1.xy, n ) - t * ( dot( m1.xy, pos.xy ) + m1.w ) ) * dim.y;

    float s2 = s * s;
    float st = s * t;
    float uv = u * u + v * v;
    float2 d = pos.zw * ( s2 * ( st + sqrt( uv ) ) / ( uv - st * st ) );

    vpos = pos.xy + d;
    return ( float2( tex.x + dot( d, jac.xy ), tex.y + dot( d, jac.zw ) ) );
}

// Mikoto: the same for a quad given by three corners in clip space ( origin, right, down ), its size in
// its own units and its em rectangle. The quad's plane is the matrix that takes those units to clip
// space: clip positions are linear in them, under a perspective too. local runs from 0 to 1.
void GrowGlyphQuad( float4 origin, float4 rightCorner, float4 downCorner, float2 size, float4 emRectangle, float2 targetSize, float2 local,
                    out float4 position, out float2 em ) {
    float4 right = ( rightCorner - origin ) / size.x;
    float4 down = ( downCorner - origin ) / size.y;
    float2 emPerUnit = ( emRectangle.zw - emRectangle.xy ) / size;
    float2 point = local * size;

    em = SlugDilate( float4( point, local * 2.0 - 1.0 ), float4( lerp( emRectangle.xy, emRectangle.zw, local ), 0.0, 0.0 ), float4( emPerUnit.x, 0.0, 0.0, emPerUnit.y ),
                     float4( right.x, down.x, 0.0, origin.x ), float4( right.y, down.y, 0.0, origin.y ), float4( right.w, down.w, 0.0, origin.w ),
                     targetSize, point );
    position = origin + point.x * right + point.y * down;
}
