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

// Carries density and heat along with the gas, in two steps after MacCormack: a first guess, then the error of going
// there and back again is taken off by half. The result must lie between the values it came from, or the plain
// guess stays.

#include "base/SmokeSimulation.slang"

static const uint kPredict = 0;

float2 GetSmokeAt( SmokeSimulationFrame frame, uint texture, float3 place ) {
    return IsInsideSmokeBox( frame, place ) ? SampleSmokeField( frame, texture, place ).xy : float2( 0.0 );
}

// What sources blow in: at least their own density and heat near their middle.
float2 ApplySources( SmokeSimulationFrame frame, float3 place, float2 smoke ) {
    for ( uint index = 0; index < frame.mCounts.x; ++index ) {
        SmokeSource source = LoadSmokeSource( index );
        float strength = saturate( 2.0 - 2.0 * distance( place, source.mPlace.xyz ) / source.mPlace.w );

        if ( strength > 0.0 ) {
            float3 metres = place * frame.mStep.y;
            float uneven = 1.0 - source.mHeat.w * ( 0.5 + 0.5 * GetSmokeNoise( metres * 5.0 - frame.mUp.xyz * frame.mStep.w * 8.0, index ) );
            smoke = max( smoke, float2( source.mVelocity.w, source.mHeat.x ) * strength * uneven );
        }
    }

    return smoke;
}

[shader( "compute" )]
[numthreads( kSmokeBrickSide, kSmokeBrickSide, kSmokeBrickSide )]
void main( uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID ) {
    SmokeSimulationFrame frame = LoadSmokeFrame();
    int3 cell = int3( GetActiveSmokeCell( frame, group.x, thread ) );
    float3 place = float3( cell );
    float3 path = GetSmokeVelocity( frame, place ) * frame.mStep.z;
    float3 before = place - path;

    if ( parameters.mStage == kPredict ) {
        smokeOutputs[parameters.mOutput][uint3( cell )] = float4( GetSmokeAt( frame, parameters.mSmoke, before ), 0.0, 0.0 );
        return;
    }

    float2 guess = smokeTextures[parameters.mPredicted].Load( int4( cell, 0 ) ).xy;
    float2 returned = GetSmokeAt( frame, parameters.mPredicted, place + path );
    float2 smoke = guess + 0.5 * ( LoadSmokeField( frame, parameters.mSmoke, cell ).xy - returned );

    float2 lowest = float2( 1e30 );
    float2 highest = float2( -1e30 );
    int3 corner = int3( floor( before ) );

    for ( uint index = 0; index < 8; ++index ) {
        int3 neighbour = corner + int3( index & 1u, ( index >> 1u ) & 1u, index >> 2u );
        float2 value = IsInsideSmokeBox( frame, float3( neighbour ) ) ? LoadSmokeField( frame, parameters.mSmoke, neighbour ).xy : float2( 0.0 );
        lowest = min( lowest, value );
        highest = max( highest, value );
    }

    smoke = select( smoke < lowest || smoke > highest, guess, smoke );
    smoke = ApplySources( frame, place, smoke );
    smoke *= float2( frame.mUp.w, frame.mHeat.x );

    if ( LoadSmokeField( frame, parameters.mVelocity, cell ).w > 0.0 ) {
        smoke = float2( 0.0 );
    }

    smokeOutputs[parameters.mOutput][uint3( cell )] = float4( smoke, 0.0, 0.0 );
}
