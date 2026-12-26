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

// Hair depth ( HairModule ), after the order-independent accumulation ( Hair_Frag ). The
// accumulated L = sum -ln( 1 - alpha ) gives the hair's total opacity 1 - exp( -L ) at the
// pixel; where that reaches kDepthOpacity, the strands write depth and the depth test keeps the
// nearest. Fog, depth of field and outlines then see a full head of hair as a surface, while
// thin wisps stay out of the depth buffer.

#include "base/HairRaster_Helpers.slang"

MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) hairTextures;

// Opacity above which the hair writes depth.
static const float kDepthOpacity = 0.5;
static const float kCardOpacity = 0.25;// of a card's texel, too

[shader( "fragment" )]
void main( HairVaryings input ) {
    float sum = hairTextures[parameters.mTransmittance].Load( int3( int2( input.mPosition.xy ), 0 ) ).r;

    if ( 1.0 - exp( -sum ) < kDepthOpacity || ( parameters.mCards != 0 && GetHairFragment( input ).mCoverage < kCardOpacity ) ) {
        discard;
    }
}
