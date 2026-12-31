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

// Generate a fullscreen triangle from SV_VertexID and pass its sampling coordinates onward. The
// paired fragment stage performs the image operation using the pipeline viewport convention.

#pragma once

#include "base/Base.slang"

// Direct3D 12 matches stages by register: a fragment stage names both, in this order, even if it only needs one.
struct VSOutput {
    float2 mUV : TEXCOORD0;
    float4 mPosition : SV_Position;
};

[shader( "vertex" )]
VSOutput main( uint vertexID : SV_VertexID ) {
    VSOutput o;

    float2 uv = float2( ( vertexID << 1 ) & 2, ( vertexID ) & 2 );

    o.mUV = uv;
    o.mPosition = float4( uv * 2.0f - 1.0f, 0.0f, 1.0f );

#if defined( MKT_SUPPORT_VULKAN ) || defined( MKT_SUPPORT_D3D12 )
    o.mPosition.y *= -1.0f;
#endif
    return o;
}