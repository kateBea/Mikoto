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

// What the buffer of a toy includes ( ShaderToy's Buffer A ). Its mainImage runs once a frame, before the picture, and what it
// writes is kept: iChannel0 is what it wrote the last time.

#define TOY_BUFFER
#include "ToyInputs.slang"

[shader( "compute" )]
[numthreads( 8, 8, 1 )]
void FillBuffer( uint3 id : SV_DispatchThreadID ) {
    const uint2 size = uint2( iResolution.xy );

    if ( any( id.xy >= size ) ) {
        return;
    }

    float4 color = float4( 0 );
    mainImage( color, float2( id.x + 0.5, size.y - id.y - 0.5 ) );
    toy.result[id.xy] = color;
}
