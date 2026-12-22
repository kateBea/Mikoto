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

// The flattened cube of a baked reflection probe ( renderer/ReflectionProbeBake ): mip m is a row of
// six faces, each in a square cell of max( size >> m, 4 ) texels, the rows one below the other.

#pragma once

#include "Memory_Helpers.slang"

static const uint kProbeAtlasMinCell = 4;

// Matches AtlasParams in ReflectionProbeWorld.cc.
struct AtlasParams {
    uint mSource; // the cube when packing, the atlas when unpacking
    uint mSampler;
    uint mSize;   // the cube's face size
    uint mMips;
    uint mMip;    // unpacking: the mip and face being written
    uint mFace;
};

uint GetProbeAtlasCell( uint size, uint mip ) {
    return max( size >> mip, kProbeAtlasMinCell );
}

// The first row of a mip.
uint GetProbeAtlasTop( uint size, uint mip ) {
    uint top = 0;
    for ( uint i = 0; i < mip; ++i ) {
        top += GetProbeAtlasCell( size, i );
    }
    return top;
}
