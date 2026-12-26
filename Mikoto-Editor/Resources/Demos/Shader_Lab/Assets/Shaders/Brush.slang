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

// Paints into a texture, as far as the brush came since the last time.

#include "Mikoto.slang"

struct Brush {
    RWTexture canvas;
    float2 from;// in pixels
    float2 to;
    float3 color;
    [Range( 2, 80 )] float radius = 22;
    [Range( 0, 1 )] float flow = 0.7;
};
MKT_SHADER_PARAMETERS( Brush, brush );

static const float3 kPaper = float3( 0.72, 0.7, 0.65 );

float GetBristle( float across ) {
    const float hair = floor( across * 0.9 );
    return 0.55 + 0.45 * frac( sin( hair * 12.9898 ) * 43758.547 );
}

[shader( "compute" )]
[numthreads( 8, 8, 1 )]
void Clear( uint3 id : SV_DispatchThreadID ) {
    brush.canvas[id.xy] = float4( kPaper, 1 );
}

[shader( "compute" )]
[numthreads( 8, 8, 1 )]
void Paint( uint3 id : SV_DispatchThreadID ) {
    const float2 pixel = float2( id.xy ) + 0.5;
    const float2 way = brush.to - brush.from;
    const float along = saturate( dot( pixel - brush.from, way ) / max( dot( way, way ), 0.0001 ) );
    const float2 offset = pixel - ( brush.from + way * along );
    const float distance = length( offset );

    if ( distance >= brush.radius ) {
        return;
    }

    // The bristles draw lines along the stroke.
    const float2 side = length( way ) > 0.5 ? normalize( float2( -way.y, way.x ) ) : float2( 1, 0 );
    const float edge = 1 - smoothstep( 0.6, 1.0, distance / brush.radius );
    const float cover = edge * brush.flow * GetBristle( dot( offset, side ) + brush.radius );

    const float4 paint = brush.canvas[id.xy];
    brush.canvas[id.xy] = float4( lerp( paint.rgb, brush.color, cover ), 1 );
}
