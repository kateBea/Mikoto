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

// Textures whose pixels keep hard edges.

#pragma once

// The middle of the texel that uv lies in. The sampler finds nothing to blend there, so edges stay hard.
float2 SnapToTexel( Texture2D<float4> texture, float2 uv ) {
    uint width;
    uint height;
    texture.GetDimensions( width, height );
    float2 size = float2( width, height );
    return ( floor( uv * size ) + 0.5 ) / size;
}

// Pixel art: flat inside each of the image's pixels, and blended across one pixel of the screen where two of them meet, so edges
// are hard at every size and don't flicker while the picture moves. It stays inside the sprite's own rectangle, or its
// neighbors on the sheet would show at its border.
float4 SampleCanvasPixels( Texture2D image, SamplerState sampler, float2 uv, float4 rectangle ) {
    uint width;
    uint height;
    image.GetDimensions( width, height );
    float2 size = float2( width, height );
    float2 place = uv * size;
    float2 step = clamp( fwidth( place ), 0.0001, 1.0 );
    float2 edge = floor( place + 0.5 );
    place = edge + clamp( ( place - edge ) / step, -0.5, 0.5 );

    float2 first = min( rectangle.xy, rectangle.zw ) * size + 0.5;
    float2 last = max( rectangle.xy, rectangle.zw ) * size - 0.5;
    return image.SampleLevel( sampler, clamp( place, first, max( first, last ) ) / size, 0 );
}

// The pixel that a pixel of a picture in large pixels shows: every block takes the color at its middle. The blocks start at the
// picture's centre, where the camera looks, so they stay with the sprites at every size of the window.
int2 GetPixelArtSource( float2 position, float2 size, float block ) {
    float2 centre = size * 0.5;
    float2 index = floor( ( position - centre ) / block );
    int2 source = int2( floor( centre + ( index + 0.5 ) * block ) );
    return clamp( source, int2( 0, 0 ), int2( size ) - 1 );
}
