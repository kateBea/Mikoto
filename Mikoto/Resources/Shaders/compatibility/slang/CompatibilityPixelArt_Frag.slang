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

// Turns the finished image into one of large pixels, as PixelArt_Frag.slang.

#include "../../slang/base/PixelArt_Helpers.slang"

struct PixelArtParameters {
    float2 Size;
    float Block; // a large pixel's side, in the image's pixels
};

[[vk::binding( 0, 0 )]] ConstantBuffer<PixelArtParameters> parameters : register( b0 );
[[vk::binding( 1, 0 )]] Texture2D<float4> image : register( t1 );

[shader( "fragment" )]
float4 main( float4 position : SV_Position ) : SV_Target0 {
    return image.Load( int3( GetPixelArtSource( position.xy, parameters.Size, parameters.Block ), 0 ) );
}
