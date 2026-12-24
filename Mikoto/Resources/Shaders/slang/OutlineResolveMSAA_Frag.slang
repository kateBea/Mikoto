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

// Turns the outline's multisampled actor mask into its silhouette: the top group among a pixel's
// samples, with the share of samples it covers.

#include "base/OutlineResolve_Helpers.slang"

MKT_DECLARE_TEXTURE_SRV( Texture2DMS<uint> ) masks;

[shader( "fragment" )]
float4 main( float2 unusedUV : TEXCOORD0, float4 position : SV_Position ) : SV_Target0 {
    int2 pixel = int2( position.xy );
    uint width;
    uint height;
    uint sampleCount;
    masks[parameters.mMask].GetDimensions( width, height, sampleCount );

    OutlineMask top = OutlineMask( 0.0f, 0u, 0u );
    uint covered = 0;

    for ( uint index = 0; index < sampleCount; ++index ) {
        OutlineMask mask = UnpackOutlineActor( masks[parameters.mMask].Load( pixel, index ) );
        if ( mask.mGroup == 0u || mask.mGroup < top.mGroup ) {
            continue;
        }

        covered = mask.mGroup > top.mGroup ? 1u : covered + 1u;
        top = mask;
    }

    top.mCoverage = float( covered ) / float( sampleCount );
    top.mDistance = FindVisibleDistance( pixel, top.mGroup );
    return EncodeOutlineMask( top );
}
