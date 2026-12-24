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

// Spawns this frame's GPU particles. One thread per new particle finds its emitter's spawn
// request, takes a particle from the dead list ( within the emitter's capacity ), runs the
// particle spawn stack, places the particle in world space and joins the next alive list.

#include "ParticleGpu.slang"

struct SpawnParameters {
    Pointer mMeshes;
    Pointer mMeshData;
    Pointer mPalettes;
    Pointer mPool;
    Pointer mDeadList;
    Pointer mAliveLists;
    Pointer mCounters;
    Pointer mLiveCounts;
    Pointer mEmitters;
    Pointer mModules;
    Pointer mCurves;
    Pointer mSpawns;
    uint mCapacity;
    uint mRequestCount;
    uint mSpawnTotal;
};
MKT_DECLARE_PUSH_CONSTANT( SpawnParameters, parameters );

// Spawns an emitter was refused, after its live counts ( read back for statistics ).
void CountDropped( uint slot ) {
    AddCounter( parameters.mLiveCounts, ( kMaxGpuParticleEmitters + slot ) * sizeof( uint ), 1 );
}

ParticleGpuSpawnRequest LoadRequest( uint index ) {
    return LoadBufferValue<ParticleGpuSpawnRequest>( parameters.mSpawns, index * sizeof( ParticleGpuSpawnRequest ) );
}

// Requests are in order of their first spawn: the last one starting at or before the thread.
ParticleGpuSpawnRequest FindRequest( uint spawn ) {
    uint low = 0;
    uint high = parameters.mRequestCount - 1;

    while ( low < high ) {
        uint middle = ( low + high + 1 ) / 2;

        if ( LoadRequest( middle ).mFirst <= spawn ) {
            low = middle;
        }
        else {
            high = middle - 1;
        }
    }

    return LoadRequest( low );
}

// Pops a free particle, or returns false when the pool is empty. A failed pop leaves the
// count wrapped below zero for a moment; other threads read that as empty too.
bool PopDeadParticle( out uint index ) {
    uint available = AddCounter( parameters.mCounters, kCounterDead, -1 );

    if ( available == 0 || available > parameters.mCapacity ) {
        AddCounter( parameters.mCounters, kCounterDead, 1 );
        index = 0;
        return false;
    }

    index = LoadElement<uint>( parameters.mDeadList, available - 1 );
    return true;
}

[shader( "compute" )]
[numthreads( kGpuParticleGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( thread.x >= parameters.mSpawnTotal ) {
        return;
    }

    ParticleGpuSpawnRequest request = FindRequest( thread.x );
    ParticleGpuEmitter emitter = LoadBufferValue<ParticleGpuEmitter>( parameters.mEmitters, request.mSlot * sizeof( ParticleGpuEmitter ) );

    // The emitter's capacity first, then the shared pool.
    uint live = AddCounter( parameters.mLiveCounts, request.mSlot * sizeof( uint ), 1 );

    if ( live >= emitter.mCapacity ) {
        AddCounter( parameters.mLiveCounts, request.mSlot * sizeof( uint ), -1 );
        CountDropped( request.mSlot );
        return;
    }

    uint index;

    if ( !PopDeadParticle( index ) ) {
        AddCounter( parameters.mLiveCounts, request.mSlot * sizeof( uint ), -1 );
        CountDropped( request.mSlot );
        return;
    }

    // Each particle's stream comes from the instance seed and its spawn number, so an
    // effect plays the same way every time.
    uint spawn = request.mSpawnBase + ( thread.x - request.mFirst );
    uint random = max( HashParticle( request.mSeed ^ HashParticle( spawn ) ), 1u );

    ParticleSpawnState state;
    state.mParticle = MakeParticle();
    state.mParticle.mIdentity = uint4( request.mSlot, emitter.mGeneration, request.mTextureSlot, 0 );
    state.mParticle.mSizes.w = NextRandom( random );
    state.mLocalPosition = 0;
    state.mLocalDirection = float3( 0, 1, 0 );
    state.mSpeed = 0;
    state.mLocalNormal = 0;

    ParticleMeshBuffers meshes;
    meshes.mMeshes = parameters.mMeshes;
    meshes.mMeshData = parameters.mMeshData;
    meshes.mPalettes = parameters.mPalettes;
    meshes.mMesh = emitter.mMesh;

    for ( uint module = 0; module < emitter.mSpawnCount; ++module ) {
        EvaluateSpawnModule( parameters.mModules, emitter.mSpawnFirst + module * kGpuParticleModuleRows, meshes, state, random );
    }

    // Into world space. The emitter's scale moves positions but never changes speeds.
    ParticleGpuState particle = state.mParticle;
    particle.mPositionAge.xyz = mul( emitter.mWorld, float4( state.mLocalPosition, 1 ) ).xyz;

    float3 direction = mul( emitter.mWorld, float4( state.mLocalDirection, 0 ) ).xyz;
    float size = length( direction );
    particle.mVelocityLifetime.xyz = ( size > 0 ? direction / size : state.mLocalDirection ) * state.mSpeed;

    // Size, colour and fade at age 0, before the particle is first drawn.
    UpdateParticle( parameters.mModules, parameters.mCurves, emitter, particle, 0 );
    StoreElement<ParticleGpuState>( parameters.mPool, index, particle );

    uint parity = LoadRWBufferValue<uint>( parameters.mCounters, kCounterParity );
    uint next = parity ^ 1;
    uint place = AddCounter( parameters.mCounters, kCounterAlive + next * sizeof( uint ), 1 );
    StoreElement<uint>( parameters.mAliveLists, next * parameters.mCapacity + place, index );
}
