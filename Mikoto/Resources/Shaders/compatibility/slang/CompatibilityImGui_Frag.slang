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

#include "base/CompatibilityImGui.slang"
#include "../../slang/base/NormalMap_Helpers.slang"
#include "../../slang/base/Srgb_Helpers.slang"

[[vk::binding( 1, 0 )]] Texture2D picture : register( t1 );
[[vk::binding( 2, 0 )]] SamplerState pictureSampler : register( s2 );

// ImageChannels: one channel alone, or the colour without its opacity.
static const uint kFirstSingleChannel = 1;
static const uint kLastSingleChannel = 4;
static const uint kOpaqueColor = 5;

// ImageEncoding.
static const uint kLinearColor = 1;
static const uint kNormalMap = 2;
static const uint kSingleChannel = 3;

// The texel as the window's image stores colours: encoded, and all three channels in use.
float4 GetPictureTexel( float2 uv ) {
    float4 texel = picture.Sample( pictureSampler, uv );

    switch ( parameters.mEncoding ) {
        case kLinearColor:
            return float4( EncodeSrgb( texel.rgb ), texel.a );

        case kNormalMap:
            return float4( UnpackNormal( texel.xy ) * 0.5 + 0.5, 1.0 );

        case kSingleChannel:
            return float4( texel.rrr, 1.0 );

        default:
            return texel;
    }
}

[shader( "fragment" )]
float4 main( ImGuiVaryings input ) : SV_Target0 {
    float4 texel = GetPictureTexel( input.mUv );
    uint channels = parameters.mChannels;

    if ( channels >= kFirstSingleChannel && channels <= kLastSingleChannel ) {
        texel = float4( float3( texel[channels - kFirstSingleChannel] ), 1.0 );
    }
    else if ( channels == kOpaqueColor ) {
        texel.a = 1.0;
    }

    return input.mColor * texel;
}
