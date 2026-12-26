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

// Which bricks of a simulation have work: those with smoke, their neighbours, which it can reach in this step, and
// those a source touches. Lists them, and those that just fell asleep.

#include "base/SmokeSimulation.slang"

static const float kFaintestSmoke = 1e-4;

bool HasSmoke( SmokeSimulationFrame frame, int3 brick ) {
    if ( any( brick < 0 ) || any( brick >= int3( frame.mBricks.xyz ) ) ) {
        return false;
    }

    return LoadRWBufferValue<float>( parameters.mState, GetSmokeStateMaxima( frame.mBricks.w ) + GetSmokeBrickIndex( frame.mBricks.xyz, uint3( brick ) ) * sizeof( float ) ) > kFaintestSmoke;
}

bool IsFed( SmokeSimulationFrame frame, uint3 brick ) {
    float3 low = float3( brick * kSmokeBrickSide );
    float3 high = low + float( kSmokeBrickSide );

    for ( uint index = 0; index < frame.mCounts.x; ++index ) {
        SmokeSource source = LoadSmokeSource( index );
        float3 nearest = clamp( source.mPlace.xyz, low, high );

        if ( distance( nearest, source.mPlace.xyz ) < source.mPlace.w ) {
            return true;
        }
    }

    return false;
}

[shader( "compute" )]
[numthreads( 64, 1, 1 )]
void main( uint thread : SV_DispatchThreadID ) {
    SmokeSimulationFrame frame = LoadSmokeFrame();

    if ( thread >= frame.mBricks.w ) {
        return;
    }

    uint3 brick = uint3( thread % frame.mBricks.x, thread / frame.mBricks.x % frame.mBricks.y, thread / ( frame.mBricks.x * frame.mBricks.y ) );
    bool isActive = IsFed( frame, brick );

    for ( uint index = 0; index < 27 && !isActive; ++index ) {
        isActive = HasSmoke( frame, int3( brick ) + int3( index % 3, index / 3 % 3, index / 9 ) - 1 );
    }

    uint state = thread * sizeof( uint );
    bool wasActive = LoadRWBufferValue<uint>( parameters.mState, state ) != 0;
    StoreBufferValue<uint>( parameters.mState, state, isActive ? 1u : 0u );

    if ( isActive || wasActive ) {
        uint place = InterlockedAddBufferUint( parameters.mArguments, isActive ? kSmokeActiveArguments : kSmokeAsleepArguments, 1u );
        StoreBufferValue<uint>( parameters.mLists, ( isActive ? 0u : GetSmokeAsleepList( frame.mBricks.w ) ) + place * sizeof( uint ), thread );
    }
}
