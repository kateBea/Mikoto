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

struct Parameters {
    BufferReference<DrawIndexedIndirectCommand> mSource;
    BufferReference<uint> mHistory;
    RWBufferReference<DrawIndexedIndirectCommand> mOutput;
    uint mCount;
    uint mOpaqueCount;
    uint mHistoryReady;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

// Previous visibility predicts the first depth pass only. The second phase tests
// every current-frustum candidate against CURRENT depth, including rejected seeds.
// Camera cuts/moving occluders therefore cannot hide a newly visible draw for a frame.
// https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/raster_twopass_culling.md
[shader( "compute" )]
[numthreads( kGeometryCullGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint index = thread.x;
    if ( index >= parameters.mCount ) {
        return;
    }

    DrawIndexedIndirectCommand command = parameters.mSource[index];
    // Opaque order is stable until a command rebuild invalidates history. Blended
    // commands are camera-sorted, so never use their old draw indices as history keys.
    if ( parameters.mHistoryReady != 0 && index < parameters.mOpaqueCount && parameters.mHistory[index] == 0 ) {
        command.mInstanceCount = 0;
    }
    parameters.mOutput[index] = command;
}
