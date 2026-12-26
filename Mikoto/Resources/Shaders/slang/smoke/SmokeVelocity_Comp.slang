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

// Moves the velocity along with itself and adds everything that pushes the gas:
//
//   lift         heat rises
//   vorticity    f = e h ( N x w ), N = grad |w| / | grad |w| |, gives back the swirls the grid blurs away
//   turbulence   slow noise, so that no two plumes are alike
//   wind         takes hold of smoke over time
//   sources      give their velocity to what they blow out
//   colliders    their inside moves as they do
//
// The last channel of the output says whether a cell is inside a collider.

#include "base/SmokeSimulation.slang"

static const float kSmokeWeight = 4.0;     // how much smoke counts as a full share for forces
static const float kTurbulenceScale = 1.2; // metres
static const float kTurbulenceSpeed = 1.0; // m/s, upwards with the plume

float3 GetConfinement( SmokeSimulationFrame frame, int3 cell ) {
    float3 gradient = float3( LoadSmokeField( frame, parameters.mCurl, cell + int3( 1, 0, 0 ) ).w - LoadSmokeField( frame, parameters.mCurl, cell - int3( 1, 0, 0 ) ).w,
        LoadSmokeField( frame, parameters.mCurl, cell + int3( 0, 1, 0 ) ).w - LoadSmokeField( frame, parameters.mCurl, cell - int3( 0, 1, 0 ) ).w,
        LoadSmokeField( frame, parameters.mCurl, cell + int3( 0, 0, 1 ) ).w - LoadSmokeField( frame, parameters.mCurl, cell - int3( 0, 0, 1 ) ).w );
    return cross( gradient / ( length( gradient ) + 1e-3 ), LoadSmokeField( frame, parameters.mCurl, cell ).xyz ) * frame.mStep.y;
}

// The velocity of the collider at a place, or none.
bool GetColliderVelocity( SmokeSimulationFrame frame, float3 place, out float3 velocity ) {
    velocity = float3( 0.0 );

    for ( uint index = 0; index < frame.mCounts.y; ++index ) {
        SmokeCollider collider = LoadSmokeCollider( index );

        if ( GetSmokeColliderDistance( collider, place ) < 0.0 ) {
            velocity = collider.mVelocity.xyz;
            return true;
        }
    }

    return false;
}

[shader( "compute" )]
[numthreads( kSmokeBrickSide, kSmokeBrickSide, kSmokeBrickSide )]
void main( uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID ) {
    SmokeSimulationFrame frame = LoadSmokeFrame();
    int3 cell = int3( GetActiveSmokeCell( frame, group.x, thread ) );
    float seconds = frame.mStep.x;
    float3 confinement = GetConfinement( frame, cell ) * frame.mForces.y;
    float3 velocity;

    for ( uint axis = 0; axis < 3; ++axis ) {
        float3 toFace = float3( 0.0 );
        toFace[axis] = 0.5;

        // The face lies half a cell before the middle; its own component is stored without that shift.
        float3 face = float3( cell ) - toFace;
        float3 before = face - GetSmokeVelocity( frame, face ) * frame.mStep.z;
        float speed = SampleSmokeField( frame, parameters.mVelocity, before + toFace )[axis];

        float2 smoke = SampleSmokeField( frame, parameters.mSmoke, face ).xy;
        float share = saturate( smoke.x * kSmokeWeight );
        float3 metres = face * frame.mStep.y;
        float3 drift = frame.mUp.xyz * ( frame.mStep.w * kTurbulenceSpeed );
        float turbulence = GetSmokeNoise( ( metres - drift ) / kTurbulenceScale, axis * 7919u );

        speed += seconds * ( frame.mForces.x * smoke.y * frame.mUp[axis] + share * ( confinement[axis] + frame.mForces.z * turbulence ) );
        speed = lerp( frame.mWind[axis], speed, exp( -frame.mForces.w * share * seconds ) );

        for ( uint index = 0; index < frame.mCounts.x; ++index ) {
            SmokeSource source = LoadSmokeSource( index );
            float3 offset = face - source.mPlace.xyz;
            float distance = length( offset );
            float strength = saturate( 1.0 - distance / source.mPlace.w );

            if ( strength > 0.0 ) {
                float target = source.mVelocity[axis] + source.mHeat.y * offset[axis] / max( distance, 0.5 );
                speed = lerp( target, speed, exp( -source.mHeat.z * strength * seconds ) );
            }
        }

        velocity[axis] = speed;
    }

    // A face belongs to a collider when a cell on either side of it does.
    float3 inside;
    bool isSolid = GetColliderVelocity( frame, float3( cell ), inside );

    for ( uint axis = 0; axis < 3; ++axis ) {
        float3 neighbour = float3( cell );
        neighbour[axis] -= 1.0;
        float3 beside;

        if ( isSolid ) {
            velocity[axis] = inside[axis];
        }
        else if ( GetColliderVelocity( frame, neighbour, beside ) ) {
            velocity[axis] = beside[axis];
        }
    }

    smokeOutputs[parameters.mOutput][uint3( cell )] = float4( velocity, isSolid ? 1.0 : 0.0 );
}
