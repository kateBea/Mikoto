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

// Filters and composites a UI layer ( base/GameUiFilterStep.slang ).

#include "base/GameUiFilter_Helpers.slang"

MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;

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
    step.mHasFilter = parameters.mFilter != kGameUiNoFilter;

    if ( step.mHasFilter ) {
        step.mFilter = ( ( BufferReference<GameUiFilter> )parameters.mFilters )[parameters.mFilter];
    }

    return ApplyGameUiFilter( step, textures[parameters.mSource], textures[parameters.mSecond], samplers[parameters.mSamplerID], target.xy );
}
