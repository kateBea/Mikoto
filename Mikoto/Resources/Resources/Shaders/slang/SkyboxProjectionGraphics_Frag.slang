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

// Project the source environment into a cubemap face through the graphics path. The face
// direction selects the source environment sample.

#pragma once

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/MaterialGraph_Helpers.slang"

struct DrawParams {
    uint mSamplerID;
    uint mTextureID;
    uint mDimension;
    uint mFace;
    uint64_t mGraph;
};

MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;
MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );

[shader( "fragment" )]
float4 main( float2 unusedUV : TEXCOORD0, float4 position : SV_Position ) : SV_Target0 {
    // Framebuffer coordinates give top-left UVs regardless of the backend's
    // clip-space Y convention. The input is already a cube face, not a panorama.
    float2 uv = position.xy / float( parameters.mDimension );
    float2 p = uv * 2 - 1;
    float3 direction;
    switch ( parameters.mFace ) {
        case 0: direction = float3( 1, -p.y, -p.x ); break;
        case 1: direction = float3( -1, -p.y, p.x ); break;
        case 2: direction = float3( p.x, 1, p.y ); break;
        case 3: direction = float3( p.x, -1, -p.y ); break;
        case 4: direction = float3( p.x, -p.y, 1 ); break;
        default: direction = float3( -p.x, -p.y, -1 ); break;
    }
    direction = normalize( direction );
    float4 color = float4( textures[parameters.mTextureID].SampleLevel( samplers[parameters.mSamplerID], uv, 0.0 ).rgb, 1 );
    MaterialGraphInputs graphInput = GetMaterialGraphInputs( uv, direction, direction, color );
    graphInput.mNormalDx = ddx( direction );
    graphInput.mNormalDy = ddy( direction );
    graphInput.mUvDx = ddx( uv );
    graphInput.mUvDy = ddy( uv );
    return ApplyMaterialGraphColor( color, EvaluateMaterialGraph(
        LoadBufferValue<MaterialGraphBinding>( parameters.mGraph, 0 ), graphInput, samplers[parameters.mSamplerID] ) );
}
