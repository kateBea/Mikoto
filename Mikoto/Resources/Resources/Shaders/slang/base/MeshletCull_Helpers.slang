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

#pragma once

#include "MeshletDebug_Helpers.slang"
#include "MeshletVisibility_Helpers.slang"

bool IsMeshletJobVisible( MeshletDebugParameters parameters, uint job ) {
    if ( job >= parameters.mJobCount ) {
        return false;
    }
    uint instance = parameters.mFirstInstance + job / parameters.mMeshletCount;
    DrawIndexedIndirectCommand draw = ( ( BufferReference<DrawIndexedIndirectCommand> )parameters.mDrawCommands )[parameters.mDrawIndex];
    if ( instance - draw.mFirstInstance >= draw.mInstanceCount ) {
        return false;
    }
    MeshGeometryInfo mesh = LoadMeshGeometry( parameters.mGeometry, instance );
    uint meshletId = parameters.mMeshletOffset + job % parameters.mMeshletCount;
    MeshletDescription meshlet = ( ( BufferReference<MeshletDescription> )parameters.mMeshlets )[meshletId];
    MeshletCullFrame frame = LoadBufferValue<MeshletCullFrame>( parameters.mCullFrame, 0 );
    return IsMeshletVisible( mesh, meshlet, frame );
}
