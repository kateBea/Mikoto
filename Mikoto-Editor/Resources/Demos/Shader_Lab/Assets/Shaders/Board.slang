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

// A flat board in the world, six corners without a mesh.

#include "Mikoto.slang"

struct BoardCorner {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;// 0 to 1 from the top left
};

// right and up reach from the middle to the edge.
BoardCorner GetBoardCorner( uint vertex, float3 center, float3 right, float3 up ) {
    static const float2 kPlaces[6] = { float2( 0, 0 ), float2( 1, 0 ), float2( 0, 1 ), float2( 1, 0 ), float2( 1, 1 ), float2( 0, 1 ) };
    const float2 place = kPlaces[vertex];

    BoardCorner result;
    result.uv = place;
    result.position = ToScreen( center + right * ( place.x * 2 - 1 ) + up * ( 1 - place.y * 2 ) );
    return result;
}
