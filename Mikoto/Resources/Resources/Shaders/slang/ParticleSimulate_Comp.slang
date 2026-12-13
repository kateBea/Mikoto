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

// Advances every live GPU particle by its emitter's fixed steps this frame. A particle dies
// when it outlives its lifetime, when its emitter restarted ( a newer generation ) or went
// away; the dead return to the dead list and survivors move to the next alive list.

#include "base/ParticleGpu.slang"

// Depth collision against the main view's depth of the previous frame. Hits closer than the
// thickness behind the surface count; deeper ones passed behind the object.
static const float kCollisionThickness = 0.5;
static const float kCollisionSurfaceOffset = 0.01;

struct SimulateParameters {
    Pointer mPool;
    Pointer mDeadList;
    Pointer mAliveLists;
    Pointer mCounters;
    Pointer mLiveCounts;
    Pointer mEmitters;
    Pointer mModules;
    Pointer mCurves;
    Pointer mCollisionFrame;
    Pointer mCollisionDepth;
    float4 mOriginShift;// xyz: how far the world's origin moved since the last frame ( camera-relative rendering ).
    uint mCapacity;
    uint mCollision;
    uint mEmitterCount;
};
MKT_DECLARE_PUSH_CONSTANT( SimulateParameters, parameters );

float LoadCollisionDepth( ParticleCollisionFrame frame, float2 uv ) {
    uint2 texel = min( uint2( uv * float2( frame.mSize.xy ) ), frame.mSize.xy - 1 );
    return LoadBufferValue<float>( parameters.mCollisionDepth, ( texel.y * frame.mSize.x + texel.x ) * sizeof( float ) );
}

// World position of a depth sample: uv to normalised device coordinates ( y up ), then
// through the inverse view-projection.
float3 UnprojectCollision( ParticleCollisionFrame frame, float2 uv, float depth ) {
    float4 world = mul( frame.mInverseViewProjection, float4( uv * float2( 2, -2 ) + float2( -1, 1 ), depth, 1 ) );
    return world.xyz / world.w;
}

// Moves a particle that went behind the depth surface back onto it and applies the
// response. Returns true when the particle dies ( kill response ).
bool ResolveCollision( uint record, inout ParticleGpuState particle, float timeStep ) {
    ParticleCollisionFrame frame = LoadBufferValue<ParticleCollisionFrame>( parameters.mCollisionFrame, 0 );
    float3 position = particle.mPositionAge.xyz;
    float4 clip = mul( frame.mViewProjection, float4( position, 1 ) );

    // Outside the depth copy: nothing to collide with.
    if ( clip.w <= 0 ) {
        return false;
    }

    float3 ndc = clip.xyz / clip.w;
    float2 uv = ndc.xy * float2( 0.5, -0.5 ) + 0.5;

    if ( any( uv < 0 ) || any( uv >= 1 ) || ndc.z < 0 || ndc.z > 1 ) {
        return false;
    }

    float depth = LoadCollisionDepth( frame, uv );

    // Sky.
    if ( depth >= 1 ) {
        return false;
    }

    float3 surface = UnprojectCollision( frame, uv, depth );
    float surfaceDistance = mul( frame.mViewProjection, float4( surface, 1 ) ).w;

    // How far behind the surface, along the view; a fast particle may go further in a step.
    float3 velocity = particle.mVelocityLifetime.xyz;
    float behind = clip.w - surfaceDistance;
    float thickness = kCollisionThickness + length( velocity ) * timeStep;

    if ( behind <= 0 || behind > thickness ) {
        return false;
    }

    // Normal from the neighbouring depth samples, turned towards the camera that saw them.
    float2 texel = 1.0 / float2( frame.mSize.xy );
    float2 uvRight = uv + float2( texel.x, 0 );
    float2 uvDown = uv + float2( 0, texel.y );
    float3 right = UnprojectCollision( frame, uvRight, LoadCollisionDepth( frame, uvRight ) ) - surface;
    float3 down = UnprojectCollision( frame, uvDown, LoadCollisionDepth( frame, uvDown ) ) - surface;
    float3 normal = NormalizeOr( cross( right, down ), normalize( frame.mCamera.xyz - surface ) );

    if ( dot( normal, frame.mCamera.xyz - surface ) < 0 ) {
        normal = -normal;
    }

    uint response = uint( GetModuleParameter( parameters.mModules, record, 0 ).x );

    if ( response == kParticleCollisionKill ) {
        return true;
    }

    particle.mPositionAge.xyz = surface + normal * kCollisionSurfaceOffset;

    if ( response == kParticleCollisionStop ) {
        particle.mVelocityLifetime.xyz = 0;
        return false;
    }

    // Bounce: the normal part reverses scaled by restitution, the tangent part loses friction.
    float approach = dot( velocity, normal );

    if ( approach < 0 ) {
        float restitution = GetModuleParameter( parameters.mModules, record, 1 ).x;
        float friction = GetModuleParameter( parameters.mModules, record, 2 ).x;
        float3 normalPart = normal * approach;
        float3 tangentPart = velocity - normalPart;

        particle.mVelocityLifetime.xyz = tangentPart * ( 1 - friction ) - normalPart * restitution;
    }

    return false;
}

[shader( "compute" )]
[numthreads( kGpuParticleGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint parity = LoadRWBufferValue<uint>( parameters.mCounters, kCounterParity );
    uint count = LoadRWBufferValue<uint>( parameters.mCounters, kCounterAlive + parity * sizeof( uint ) );

    if ( thread.x >= count ) {
        return;
    }

    uint index = LoadElement<uint>( parameters.mAliveLists, parity * parameters.mCapacity + thread.x );
    ParticleGpuState particle = LoadElement<ParticleGpuState>( parameters.mPool, index );
    uint slot = particle.mIdentity.x;
    bool dead = slot >= parameters.mEmitterCount;

    // Positions are relative to the world's origin: keep the absolute place when it moves.
    particle.mPositionAge.xyz -= parameters.mOriginShift.xyz;

    if ( !dead ) {
        ParticleGpuEmitter emitter = LoadBufferValue<ParticleGpuEmitter>( parameters.mEmitters, slot * sizeof( ParticleGpuEmitter ) );
        dead = emitter.mActive == 0 || emitter.mGeneration != particle.mIdentity.y;

        for ( uint step = 0; step < emitter.mSteps && !dead; ++step ) {
            particle.mPositionAge.w += emitter.mStep;

            if ( particle.mPositionAge.w >= particle.mVelocityLifetime.w ) {
                dead = true;
                break;
            }

            uint collision = UpdateParticle( parameters.mModules, parameters.mCurves, emitter, particle, emitter.mStep );

            if ( collision != kInvalidGpuParticleSlot && parameters.mCollision != 0 ) {
                dead = ResolveCollision( collision, particle, emitter.mStep );
            }
        }
    }

    if ( dead ) {
        if ( slot < kMaxGpuParticleEmitters ) {
            AddCounter( parameters.mLiveCounts, slot * sizeof( uint ), -1 );
        }

        uint place = AddCounter( parameters.mCounters, kCounterDead, 1 );
        StoreElement<uint>( parameters.mDeadList, place, index );
        return;
    }

    StoreElement<ParticleGpuState>( parameters.mPool, index, particle );

    uint next = parity ^ 1;
    uint place = AddCounter( parameters.mCounters, kCounterAlive + next * sizeof( uint ), 1 );
    StoreElement<uint>( parameters.mAliveLists, next * parameters.mCapacity + place, index );
}
