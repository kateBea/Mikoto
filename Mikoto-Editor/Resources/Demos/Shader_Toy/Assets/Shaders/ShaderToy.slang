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

// What a toy includes: it then only has to write mainImage. ToyInputs.slang has everything it can use.

#include "ToyInputs.slang"

[shader( "vertex" )]
FullScreenVertex CoverView( uint vertex : SV_VertexID ) {
    return GetFullScreenVertex( vertex );
}

[shader( "pixel" )]
float4 DrawToy( FullScreenVertex input ) : SV_Target {
    float4 color = float4( 0, 0, 0, 1 );
    mainImage( color, float2( input.uv.x, 1 - input.uv.y ) * iResolution.xy );
    return float4( color.rgb, 1 );
}
