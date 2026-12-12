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

// Builds a view's billboard records from both simulation targets. CPU records arrive raw in
// the first part of the record buffer; GPU particles are read from the world's alive list and
// appended. Every record is then finished alike: tint and colour gradient, flipbook cell,
// culling behind the camera, and a place in the alpha list ( sorted later by depth ) or the
// additive list ( drawn in any order ). The draw arguments count the instances.

#include "base/Camera_Helpers.slang"
#include "base/Particle.slang"
#include "base/ParticleGpu.slang"

struct GatherParameters {
    Pointer mRecords;
    Pointer mSprites;
    Pointer mSlotSprites;
    Pointer mAlphaKeys;
    Pointer mAdditive;
    Pointer mArguments;
    Pointer mCamera;
    Pointer mPool;
    Pointer mAliveLists;
    Pointer mCounters;
    uint mCpuCount;
    uint mGpuThreads;
    uint mSlotCount;
    uint mPoolCapacity;
    uint mRecordCapacity;
};
MKT_DECLARE_PUSH_CONSTANT( GatherParameters, parameters );

ParticleSpriteRecord LoadSprite( uint index ) {
    return LoadBufferValue<ParticleSpriteRecord>( parameters.mSprites, index * sizeof( ParticleSpriteRecord ) );
}

// A GPU particle as a raw record, or false when this view does not draw its emitter.
bool ReadGpuParticle( uint thread, out ParticleRenderData record ) {
    record = ( ParticleRenderData )0;

    // This frame's survivors and spawns are in the next list; the lists flip next frame.
    uint list = LoadBufferValue<uint>( parameters.mCounters, kCounterParity ) ^ 1;
    uint count = LoadBufferValue<uint>( parameters.mCounters, kCounterAlive + list * sizeof( uint ) );

    if ( thread >= count ) {
        return false;
    }

    uint index = LoadBufferValue<uint>( parameters.mAliveLists, ( list * parameters.mPoolCapacity + thread ) * sizeof( uint ) );
    ParticleGpuState particle = LoadBufferValue<ParticleGpuState>( parameters.mPool, index * sizeof( ParticleGpuState ) );
    uint slot = particle.mIdentity.x;

    if ( slot >= parameters.mSlotCount ) {
        return false;
    }

    uint sprite = LoadBufferValue<uint>( parameters.mSlotSprites, slot * sizeof( uint ) );

    if ( sprite == kInvalidGpuParticleSlot ) {
        return false;
    }

    uint textureSlot = particle.mIdentity.z;
    uint4 textures = LoadSprite( sprite ).mTextures;

    record.mPositionSize = float4( particle.mPositionAge.xyz, particle.mSizes.y );
    record.mColor = particle.mColor;
    record.mVelocityRotation = float4( particle.mVelocityLifetime.xyz, particle.mSizes.z );
    record.mData = uint4( textureSlot < kMaxGpuTextureSlots ? textures[textureSlot] : kInvalidParticleTextureIndex,
        sprite, asuint( particle.mSizes.w ), asuint( GetNormalizedAge( particle ) ) );
    return true;
}

[shader( "compute" )]
[numthreads( kGpuParticleGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    ParticleRenderData record;
    uint place;

    if ( thread.x < parameters.mCpuCount ) {
        place = thread.x;
        record = LoadRWBufferValue<ParticleRenderData>( parameters.mRecords, place * sizeof( ParticleRenderData ) );
    }
    else {
        uint gpuThread = thread.x - parameters.mCpuCount;

        if ( gpuThread >= parameters.mGpuThreads || !ReadGpuParticle( gpuThread, record ) ) {
            return;
        }

        place = AddCounter( parameters.mArguments, kParticleRecordCount, 1 );

        if ( place >= parameters.mRecordCapacity ) {
            return;
        }
    }

    ParticleSpriteRecord sprite = LoadSprite( record.mData.y );
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );

    float age = asfloat( record.mData.w );
    float size = record.mPositionSize.w;
    float4 color = ApplyColorGradient( record.mColor * sprite.mTint, sprite.mGradient, age );
    float viewDepth = mul( camera.mViewMatrix, float4( record.mPositionSize.xyz, 1 ) ).z;

    // Behind the camera ( view space looks down -z ), empty or invisible.
    if ( viewDepth >= size || size <= 0 || color.a <= 0 ) {
        return;
    }

    record.mColor = color;
    record.mData.z = GetFlipbookCell( sprite, age, asfloat( record.mData.z ) );
    StoreBufferValue<ParticleRenderData>( parameters.mRecords, place * sizeof( ParticleRenderData ), record );

    // Straight alpha needs back-to-front order: the key is the distance along the view.
    if ( sprite.mOptions.y == kParticleBlendAlpha ) {
        uint slot = AddCounter( parameters.mArguments, kParticleAlphaInstances, 1 );
        StoreBufferValue<uint2>( parameters.mAlphaKeys, slot * sizeof( uint2 ), uint2( asuint( max( -viewDepth, 0.0 ) ), place ) );
    }
    else {
        uint slot = AddCounter( parameters.mArguments, kParticleAdditiveInstances, 1 );
        StoreBufferValue<uint>( parameters.mAdditive, slot * sizeof( uint ), place );
    }
}
