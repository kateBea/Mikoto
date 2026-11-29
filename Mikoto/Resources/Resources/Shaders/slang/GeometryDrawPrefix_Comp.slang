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

#include "base/GeometryDraw_Helpers.slang"

struct PrefixParameters {
    uint64_t mCommands;
    RWBufferReference<uint> mOffsets;
    RWBufferReference<uint> mCounts;
    uint mCount;
};
MKT_DECLARE_PUSH_CONSTANT( PrefixParameters, parameters );

[shader( "compute" )]
[numthreads( 1, 1, 1 )]
void main() {
    BufferReference<uint2> totals = ( BufferReference<uint2> )(
        parameters.mCommands + GetGeometryGroupCountOffset( parameters.mCount ) );
    uint groups = ( parameters.mCount + kGeometryCullGroupSize - 1 ) / kGeometryCullGroupSize;
    uint visible = 0;
    uint opaque = 0;

    // Scan workgroups, not individual instances. One ordered prefix is cheap for
    // the bounded draw list and avoids globally unordered atomic append slots.
    for ( uint group = 0; group < groups; ++group ) {
        parameters.mOffsets[group] = visible;
        uint2 counts = totals[group];
        visible += counts.x;
        opaque += counts.y;
    }

    // Every frame publishes all three counts, including the zero-draw case.
    parameters.mCounts[kGeometryAllCount] = visible;
    parameters.mCounts[kGeometryOpaqueCount] = opaque;
    parameters.mCounts[kGeometryTransparentCount] = visible - opaque;
}
