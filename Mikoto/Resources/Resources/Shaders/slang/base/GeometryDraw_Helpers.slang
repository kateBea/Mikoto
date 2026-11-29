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

#include "Base.slang"

// CPU mirrors live beside GeometryCullModule and CommandContext. These are
// indirect records, not push data: all five words must survive every cull/copy.
struct DrawIndexedIndirectCommand {
    uint mIndexCount;
    uint mInstanceCount;
    uint mFirstIndex;
    int mVertexOffset;
    uint mFirstInstance;
};

static const uint kGeometryCullGroupSize = 64;
static const uint kGeometryCullEnabledBit = 1u << 31;
static const uint kGeometryIndirectCountBit = 1u << 30;
static const uint kGeometryOpaqueCountMask = kGeometryIndirectCountBit - 1;
static const uint kGeometryGroupCountAlignment = 8;
static const uint kGeometryAllCount = 0;
static const uint kGeometryOpaqueCount = 1;
static const uint kGeometryTransparentCount = 2;

// Group totals share the fixed-command allocation's tail. Keeping this scratch
// in one declared buffer makes its write -> prefix-read dependency explicit.
uint GetGeometryGroupCountOffset( uint drawCount ) {
    uint bytes = drawCount * sizeof( DrawIndexedIndirectCommand );
    return ( bytes + kGeometryGroupCountAlignment - 1 ) & ~( kGeometryGroupCountAlignment - 1 );
}
