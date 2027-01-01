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

#include "base/CompatibilityGameUiFilter.slang"

[[vk::binding( 1, 0 )]] Texture2D source : register( t1 );
[[vk::binding( 2, 0 )]] SamplerState sourceSampler : register( s2 );
[[vk::binding( 3, 0 )]] Texture2D second : register( t3 );// the mask image, or the clip mask when compositing

[shader( "fragment" )]
float4 main( float4 target : SV_Position ) : SV_Target0 {
    GameUiFilterStep step;
    step.mBounds = parameters.mBounds;
    step.mScale = parameters.mScale;
    step.mOffset = parameters.mOffset;
    step.mDirection = parameters.mDirection;
    step.mSigma = parameters.mSigma;
    step.mMode = parameters.mMode;
    step.mClipLevel = parameters.mClipLevel;
    step.mHasFilter = parameters.mHasFilter != 0;
    step.mFilter = parameters.mFilter;
    return ApplyGameUiFilter( step, source, second, sourceSampler, target.xy );
}
