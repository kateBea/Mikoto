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

// Empties the picture that VirtualRaster_Comp draws into.

#include "base/VirtualRaster.slang"

struct Parameters {
    uint64_t mTarget;
    uint mWidth;
    uint mHeight;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

[shader( "compute" )]
[numthreads( 8, 8, 1 )]
void main( uint2 pixel : SV_DispatchThreadID ) {
    if ( pixel.x < parameters.mWidth && pixel.y < parameters.mHeight ) {
        StoreBufferValue<uint64_t>( parameters.mTarget, ( pixel.y * parameters.mWidth + pixel.x ) * sizeof( uint64_t ), kVirtualRasterEmpty );
    }
}
