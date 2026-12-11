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

// Direction through a texel of a cubemap face, for previews and face-by-face convolution.

#pragma once

// Inverse of the standard cubemap face lookup ( +X, -X, +Y, -Y, +Z, -Z ), with top-left
// render-target UVs mapped to p = 2 uv - 1.
float3 PreviewCubeDirection( float2 uv, uint face ) {
    float2 p = uv * 2.0 - 1.0;

    if ( face == 0 ) {
        return normalize( float3( 1, -p.y, -p.x ) );
    }

    if ( face == 1 ) {
        return normalize( float3( -1, -p.y, p.x ) );
    }

    if ( face == 2 ) {
        return normalize( float3( p.x, 1, p.y ) );
    }

    if ( face == 3 ) {
        return normalize( float3( p.x, -1, -p.y ) );
    }

    if ( face == 4 ) {
        return normalize( float3( p.x, -p.y, 1 ) );
    }

    return normalize( float3( -p.x, -p.y, -1 ) );
}

