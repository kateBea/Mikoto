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

// Turns the outline's actor mask into its silhouette, one sample a pixel.

#include "base/OutlineResolve_Helpers.slang"

MKT_DECLARE_TEXTURE_SRV( Texture2D<uint> ) masks;

[shader( "fragment" )]
float4 main( float2 unusedUV : TEXCOORD0, float4 position : SV_Position ) : SV_Target0 {
    OutlineMask mask = UnpackOutlineActor( masks[parameters.mMask].Load( int3( int2( position.xy ), 0 ) ) );
    mask.mCoverage = mask.mGroup == 0u ? 0.0f : 1.0f;
    mask.mDistance = FindVisibleDistance( int2( position.xy ), mask.mGroup );
    return EncodeOutlineMask( mask );
}
