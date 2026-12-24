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

// The two triangles of a filter step's rectangle, in the target's pixels.

#include "base/GameUiFilter_Helpers.slang"

static const uint kCornerCount = 6;
static const float2 kCorners[kCornerCount] = { float2( 0, 0 ), float2( 1, 0 ), float2( 1, 1 ), float2( 0, 0 ), float2( 1, 1 ), float2( 0, 1 ) };

[shader( "vertex" )]
float4 main( uint vertexID : SV_VertexID ) : SV_Position {
    float2 pixel = lerp( parameters.mRectangle.xy, parameters.mRectangle.zw, kCorners[vertexID] );

    return float4( pixel / parameters.mTargetSize * float2( 2, -2 ) + float2( -1, 1 ), 0, 1 );
}
