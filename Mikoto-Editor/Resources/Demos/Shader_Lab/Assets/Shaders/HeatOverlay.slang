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

// Lays the heat over the picture, in the colors thermal cameras use.

#include "Mikoto.slang"

struct Overlay {
    Texture heat;
    [Range( 0, 1 )] float strength = 0.92;
};
MKT_SHADER_PARAMETERS( Overlay, overlay );

[shader( "vertex" )]
FullScreenVertex Cover( uint vertex : SV_VertexID ) {
    return GetFullScreenVertex( vertex );
}

float3 GetHeatColor( float heat ) {
    static const float3 kColors[5] = { float3( 0.01, 0, 0.08 ), float3( 0.32, 0, 0.55 ), float3( 0.9, 0.12, 0.25 ), float3( 1, 0.62, 0.05 ), float3( 1, 1, 0.85 ) };
    const float place = saturate( heat ) * 4;
    const int color = min( int( place ), 3 );

    return lerp( kColors[color], kColors[color + 1], place - color );
}

[shader( "pixel" )]
float4 Show( FullScreenVertex corner ) : SV_Target {
    return float4( GetHeatColor( overlay.heat.Sample( corner.uv ).r ), overlay.strength );
}
