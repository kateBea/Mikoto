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

// One highlight's disk: its light spread evenly over the aperture's shape. Added to a gathered layer.

#include "DepthOfFieldSprite.slang"

// How far past the visible blur's mean CoC, in deviations, a sprite still belongs to it, and over
// what share of its CoC it then disappears behind.
static const float kOcclusionDeviations = 1.0;
static const float kOcclusionFade = 0.25;

[shader( "pixel" )]
float4 main( DofSpriteVaryings input ) : SV_Target0 {
    DofFrame frame = LoadBufferValue<DofFrame>( parameters.mFrame, 0 );
    float coc = input.mCenter.z;
    float radius = abs( coc );

    // From the image, y down, to the lens seen from behind the camera, y up. The image of the
    // aperture is upright behind the focus plane and upside down in front of it.
    float2 offset = input.mPosition.xy - input.mCenter.xy;
    float2 lens = float2( offset.x, -offset.y ) * ( coc < 0.0 ? -1.0 : 1.0 );
    float edge = radius * GetApertureRadius( atan2( lens.y, lens.x ), GetAperture( frame ) );
    float coverage = saturate( edge - length( offset ) + 0.5 );

    if ( parameters.mLayer == kDofBackground ) {
        // Nearer surfaces that already cover this pixel hide the sprite.
        float3 visible = DofLoad( parameters.mOcclusion, int2( input.mPosition.xy ) ).xyz;
        float behind = coc - ( visible.x + kOcclusionDeviations * visible.y );
        coverage *= 1.0 - visible.z * saturate( behind / max( kOcclusionFade * coc, 1.0 ) );
    }

    return float4( input.mColor * coverage / ( kAperturePi * radius * radius * frame.mApertureArea ), 0.0 );
}
