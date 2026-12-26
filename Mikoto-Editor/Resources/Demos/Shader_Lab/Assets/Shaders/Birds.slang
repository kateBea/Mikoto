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

// Draws a bird out of four triangles, without a mesh: two for the body, two for the wings. The corners come from the vertex's
// number, the place from the buffer that Flock.slang writes.

#include "Mikoto.slang"
#include "Bird.slang"

struct Look {
    Buffer<Bird> birds;
    [Color] float3 color = float3( 0.045, 0.05, 0.06 );
    [Color] float3 belly = float3( 0.3, 0.28, 0.25 );
    float3 toSun = float3( 0.35, 0.75, 0.55 );
};
MKT_SHADER_PARAMETERS( Look, look );

struct Corner {
    float4 position : SV_Position;
    float3 color : COLOR;
};

// x to the right, y up, z ahead, for a bird of one metre.
static const float3 kCorners[12] = {
    float3( 0, 0.05, 0.5 ), float3( 0.09, 0, 0 ), float3( 0, 0.02, -0.5 ),
    float3( 0, 0.05, 0.5 ), float3( 0, 0.02, -0.5 ), float3( -0.09, 0, 0 ),
    float3( 0.05, 0.02, 0.2 ), float3( 0.75, 0, -0.05 ), float3( 0.05, 0.02, -0.15 ),
    float3( -0.05, 0.02, 0.2 ), float3( -0.05, 0.02, -0.15 ), float3( -0.75, 0, -0.05 ),
};

[shader( "vertex" )]
Corner PlaceCorner( uint vertex : SV_VertexID, uint instance : SV_InstanceID ) {
    const Bird bird = look.birds[instance];
    const uint first = vertex / 3 * 3;

    const float3 ahead = normalize( bird.velocity + float3( 0, 0, 0.0001 ) );
    const float3 right = normalize( cross( float3( 0, 1, 0 ), ahead ) );
    const float3 up = cross( ahead, right );

    float3 corners[3];

    for ( uint index = 0; index < 3; ++index ) {
        float3 corner = kCorners[first + index];

        // The tips of the wings go up and down.
        corner.y += abs( corner.x ) * sin( bird.beat ) * 0.75 * ( abs( corner.x ) > 0.5 ? 1 : 0 );
        corners[index] = bird.position + ( right * corner.x + up * corner.y + ahead * corner.z ) * bird.size;
    }

    float3 normal = normalize( cross( corners[1] - corners[0], corners[2] - corners[0] ) );
    normal *= normal.y < 0 ? -1 : 1;

    const bool fromBelow = dot( GetCameraPosition() - bird.position, normal ) < 0;
    const float light = fromBelow ? 0.28 : 0.3 + 0.7 * saturate( dot( normal, normalize( look.toSun ) ) );

    Corner result;
    result.position = ToScreen( corners[vertex - first] );
    result.color = ( fromBelow ? look.belly : look.color ) * light;
    return result;
}

[shader( "pixel" )]
float4 Shade( Corner corner ) : SV_Target {
    return float4( corner.color, 1 );
}
