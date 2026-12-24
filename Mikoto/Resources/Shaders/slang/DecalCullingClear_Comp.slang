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

// Clears the decal binning's cluster masks ( base/DecalCulling_Helpers ): one lane per word. The
// first lanes clear its statistics.

#pragma once

#include "base/Base.slang"
#include "base/DecalCulling_Helpers.slang"
#include "base/Memory_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( DecalCullingParams, parameters );

[shader( "compute" )]
[numthreads( kDecalCullingGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint word = thread.x;
    if ( word < kDecalStatCount ) {
        StoreBufferValue<uint>( parameters.mStats, word * sizeof( uint ), 0u );
    }

    if ( word >= parameters.mClusterCount * kDecalMaskWords ) {
        return;
    }

    StoreBufferValue<uint>( parameters.mMasks, word * sizeof( uint ), 0u );
}
