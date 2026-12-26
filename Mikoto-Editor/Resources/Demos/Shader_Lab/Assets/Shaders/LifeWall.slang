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

// The Game of Life on its wall: living cells shine, and the light of dead ones fades.

#include "Mikoto.slang"
#include "Board.slang"

struct Wall {
    Texture cells;
    float3 center;
    float3 right;
    float3 up;
    [Color] float3 alive = float3( 1, 0.75, 0.3 );
    [Color] float3 trail = float3( 0.05, 0.3, 0.9 );
    [Range( 0, 4 )] float brightness = 1.4;
};
MKT_SHADER_PARAMETERS( Wall, wall );

[shader( "vertex" )]
BoardCorner PlaceCorner( uint vertex : SV_VertexID ) {
    return GetBoardCorner( vertex, wall.center, wall.right, wall.up );
}

[shader( "pixel" )]
float4 Shade( BoardCorner corner ) : SV_Target {
    const float2 size = float2( wall.cells.GetSize() );
    const float2 cell = wall.cells.Sample( corner.uv, Sampling::PointClamp ).rg;

    // A thin gap between the cells, as wide as a pixel at least, so that it doesn't flicker far away.
    const float2 place = abs( frac( corner.uv * size ) - 0.5 );
    const float2 width = fwidth( corner.uv * size );
    const float2 inside = smoothstep( 0.5, 0.5 - max( width, 0.06 ), place );
    const float shape = lerp( inside.x * inside.y, 0.8, saturate( max( width.x, width.y ) * 2 - 0.5 ) );

    const float3 color = cell.r > 0.5 ? wall.alive : wall.trail * cell.g * cell.g;
    return float4( float3( 0.006 ) + color * shape * wall.brightness, 1 );
}
