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

// The picture of clusters drawn by a compute shader: a number for each pixel, the depth above, and below it which triangle
// of which entry of the clusters' lists. The smallest wins.

#pragma once

#include "BufferReference.slang"
#include "VirtualGeometry.slang"

static const uint64_t kVirtualRasterEmpty = ~uint64_t( 0 );

uint64_t PackVirtualRaster( float depth, uint entry, uint triangle ) {
    return ( uint64_t( asuint( depth ) ) << 32 ) | ( ( entry << kVirtualTriangleBits ) | triangle );
}

float GetVirtualRasterDepth( uint64_t packed ) {
    return asfloat( uint( packed >> 32 ) );
}

uint GetVirtualRasterEntry( uint64_t packed ) {
    return uint( packed ) >> kVirtualTriangleBits;
}

uint GetVirtualRasterTriangle( uint64_t packed ) {
    return uint( packed ) & ( kVirtualMaxTriangles - 1 );
}
