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

// Empties the lists of base/VirtualCulling.slang.

#include "base/VirtualCulling.slang"

MKT_DECLARE_PUSH_CONSTANT( VirtualCullParameters, parameters );

[shader( "compute" )]
[numthreads( kGeometryCullGroupSize, 1, 1 )]
void main( uint thread : SV_DispatchThreadID ) {
    VirtualCullFrame frame = LoadVirtualCullFrame( parameters.mFrame );
    if ( thread < ( frame.mGroupCount + 31 ) / 32 ) {
        StoreBufferValue<uint>( frame.mWanted, thread * sizeof( uint ), 0u );
    }

    if ( thread < kVirtualHeadCount ) {
        StoreBufferValue<uint4>( frame.mHeads, thread * kVirtualHeadBytes, uint4( kVirtualGroupRow, 0, 1, 0 ) );
    }

    if ( thread < kVirtualDrawLists + frame.mListsPerView * frame.mPhases * frame.mViewCount ) {
        StoreBufferValue<uint4>( frame.mDraws, thread * kVirtualHeadBytes, thread < kVirtualDrawLists ? uint4( 0 ) : uint4( kVirtualMeshRow, 0, 1, 0 ) );
    }
}
