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

// Hair opacity shadow ( base/HairOpacityShadow_Helpers ): each strand fragment adds its optical
// depth -ln( 1 - c ), with c its coverage of the texel-wide quad, to the cascade's opacity map.

#include "base/HairShadow_Helpers.slang"

static const float kHairOpacityMaximumCoverage = 0.999;

[shader( "fragment" )]
float4 main( HairShadowVaryings input ) : SV_Target0 {
    return float4( -log( 1.0 - min( input.mCoverage, kHairOpacityMaximumCoverage ) ), 0, 0, 0 );
}
