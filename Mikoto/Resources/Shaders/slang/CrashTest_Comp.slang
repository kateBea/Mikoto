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

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"

// Loses the GPU on purpose ( CrashTest.hh ).
struct Parameters {
    Pointer mFlag;
    uint mTest;
    uint mPadding;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

// Mirrors CrashTest.
static const uint CrashTestEndlessLoop = 1;
static const uint CrashTestInvalidAddress = 2;

static const Pointer InvalidAddress = 0x0000700000000000ull;
static const uint Written = 1;

[shader( "compute" )]
[numthreads( 1, 1, 1 )]
void main() {
    if ( parameters.mTest == CrashTestInvalidAddress ) {
        StoreBufferValue<uint>( InvalidAddress, 0, Written );
        return;
    }

    if ( parameters.mTest != CrashTestEndlessLoop ) {
        return;
    }

    // Each pass reads the flag back and sets it again, so it never reads zero. Compilers cannot know that:
    // to them the loop can end, which D3D12's requires.
    StoreBufferValue<uint>( parameters.mFlag, 0, Written );

    while ( InterlockedOrBufferUint( parameters.mFlag, 0, Written ) != 0 ) {
    }
}
