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

// GPU particle simulation: layouts shared with Renderer/Particle/ParticleGpu.hh, and one
// function per module type mirroring its CPU evaluator in ParticleModules.cc line by line,
// so both targets play an effect the same way.

#pragma once

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"

static const uint kGpuParticleGroupSize = 256;
static const uint kInvalidGpuParticleSlot = 0xffffffffu;
static const uint kInvalidParticleTexture = 0xffffffffu;
static const uint kMaxGpuTextureSlots = 4;
static const uint kMaxGpuParticleEmitters = 4096;

// A module record is a header row ( the type ), then one row per parameter.
static const uint kGpuParticleModuleRows = 7;

// A curve is a header row ( key count ), two rows of key times, then one row per key value.
static const uint kGpuParticleCurveRows = 11;
static const uint kParticleCurveMaxKeys = 8;

// ParticleModuleType, in its order ( ParticleModules.hh ).
static const uint kParticleModuleShapeLocation = 3;
static const uint kParticleModuleInitialVelocity = 4;
static const uint kParticleModuleInitialLifetime = 5;
static const uint kParticleModuleInitialSize = 6;
static const uint kParticleModuleInitialColor = 7;
static const uint kParticleModuleInitialRotation = 8;
static const uint kParticleModuleAcceleration = 9;
static const uint kParticleModuleDrag = 10;
static const uint kParticleModuleSizeOverLife = 11;
static const uint kParticleModuleColorOverLife = 12;
static const uint kParticleModuleAlphaFade = 13;
static const uint kParticleModuleRotationRate = 14;
static const uint kParticleModuleCollision = 15;
static const uint kParticleModuleMeshLocation = 16;

// ParticleShape, ParticleVelocityMode and ParticleCollisionResponse.
static const uint kParticleShapePoint = 0;
static const uint kParticleShapeSphere = 1;
static const uint kParticleShapeBox = 2;
static const uint kParticleShapeDisk = 3;
static const uint kParticleVelocityRadial = 1;
static const uint kParticleVelocityNormal = 2;
static const uint kParticleMeshVertices = 1; // ParticleMeshSource
static const uint kParticleCollisionBounce = 0;
static const uint kParticleCollisionStop = 1;
static const uint kParticleCollisionKill = 2;

static const float kParticleMinLifetime = 0.02;
static const float kParticleTwoPi = 6.28318530718;
static const float kParticleDegreesToRadians = 0.01745329252;

// Byte offsets into ParticleGpuCounters: dead count, alive count of each list, current list.
static const uint kCounterDead = 0;
static const uint kCounterAlive = 4;
static const uint kCounterParity = 12;

struct ParticleGpuState {
    float4 mPositionAge;
    float4 mVelocityLifetime;
    float4 mBaseColor;
    float4 mColor;
    float4 mSizes;   // Base size, size, rotation, random.
    uint4 mIdentity; // Emitter slot, emitter generation, texture slot, 0.
};

struct ParticleGpuEmitter {
    float4x4 mWorld;
    uint mGeneration;
    uint mCapacity;
    uint mSteps;
    uint mActive;
    uint mSpawnFirst;
    uint mSpawnCount;
    uint mUpdateFirst;
    uint mUpdateCount;
    float mStep;
    uint mSeed;
    uint mMesh; // Record of the mesh it emits from + 1; 0 without one.
    uint mPadding0;
};

// The mesh a simulator emits from. The firsts are float4 rows into the mesh data.
struct ParticleGpuMesh {
    float4x4 mToEmitter;
    float4x4 mNormalToEmitter;
    uint mTriangleFirst;
    uint mTriangleCount;
    uint mVertexFirst;
    uint mVertexCount;
    uint mSkinFirst;
    uint mPaletteFirst;
    uint mPaletteCount; // 0 for a mesh in its rest pose.
    uint mPadding0;
};

struct ParticleGpuSpawnRequest {
    uint mSlot;
    uint mFirst;
    uint mCount;
    uint mSeed;
    uint mTextureSlot;
    uint mSpawnBase;
    uint mPadding0;
    uint mPadding1;
};

struct ParticleCollisionFrame {
    float4x4 mViewProjection;
    float4x4 mInverseViewProjection;
    float4 mCamera;
    uint4 mSize;
};

// Element access by index into a buffer address.
T LoadElement<T>( Pointer buffer, uint index ) {
    return LoadRWBufferValue<T>( buffer, index * sizeof( T ) );
}

void StoreElement<T>( Pointer buffer, uint index, T value ) {
    StoreBufferValue<T>( buffer, index * sizeof( T ), value );
}

// Adds a signed amount to a counter; returns its previous value.
uint AddCounter( Pointer buffer, uint byteOffset, int amount ) {
    return InterlockedAddBufferUint( buffer, byteOffset, asuint( amount ) );
}

// =================================================
// Random numbers
// =================================================

// PCG hash ( Jarzynski and Olano, "Hash Functions for GPU Rendering", JCGT 2020 ): turns
// a particle's spawn number into an independent seed.
uint HashParticle( uint value ) {
    uint state = value * 747796405u + 2891336453u;
    uint word = ( ( state >> ( ( state >> 28u ) + 4u ) ) ^ state ) * 277803737u;
    return ( word >> 22u ) ^ word;
}

// xorshift32 ( Marsaglia ), as ParticleRandom: the top 24 bits give a uniform float in [0, 1).
float NextRandom( inout uint state ) {
    static const float kToUnit = 1.0 / 16777216.0;

    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;

    return float( state >> 8 ) * kToUnit;
}

float NextSignedRandom( inout uint state ) {
    return NextRandom( state ) * 2.0 - 1.0;
}

// =================================================
// Module records and curves
// =================================================

float4 LoadModuleRow( Pointer modules, uint row ) {
    return LoadBufferValue<float4>( modules, row * sizeof( float4 ) );
}

uint GetModuleType( Pointer modules, uint record ) {
    return asuint( LoadModuleRow( modules, record ).x );
}

float4 GetModuleParameter( Pointer modules, uint record, uint index ) {
    return LoadModuleRow( modules, record + 1 + index );
}

// Linear between keys, held before the first and after the last ( ParticleCurve::Evaluate ).
float4 EvaluateParticleCurve( Pointer curves, uint curve, float age ) {
    uint first = curve * kGpuParticleCurveRows;
    uint count = asuint( LoadModuleRow( curves, first ).x );

    if ( count == 0 ) {
        return 0;
    }

    float4 timesLow = LoadModuleRow( curves, first + 1 );
    float4 timesHigh = LoadModuleRow( curves, first + 2 );
    float times[kParticleCurveMaxKeys] = { timesLow.x, timesLow.y, timesLow.z, timesLow.w,
        timesHigh.x, timesHigh.y, timesHigh.z, timesHigh.w };

    if ( age <= times[0] ) {
        return LoadModuleRow( curves, first + 3 );
    }

    for ( uint index = 1; index < count; ++index ) {
        if ( age <= times[index] ) {
            float span = times[index] - times[index - 1];
            float t = span > 0.0 ? ( age - times[index - 1] ) / span : 1.0;

            return lerp( LoadModuleRow( curves, first + 3 + index - 1 ), LoadModuleRow( curves, first + 3 + index ), t );
        }
    }

    return LoadModuleRow( curves, first + 3 + count - 1 );
}

float EvaluateParameterCurve( Pointer modules, Pointer curves, uint record, uint index, float age ) {
    return EvaluateParticleCurve( curves, asuint( GetModuleParameter( modules, record, index ).x ), age ).x;
}

// =================================================
// Particles
// =================================================

float GetNormalizedAge( ParticleGpuState particle ) {
    return saturate( particle.mPositionAge.w / particle.mVelocityLifetime.w );
}

// Particle's defaults ( ParticleTypes.hh ).
ParticleGpuState MakeParticle() {
    ParticleGpuState particle = ( ParticleGpuState )0;
    particle.mVelocityLifetime.w = 1.0;
    particle.mBaseColor = 1.0;
    particle.mColor = 1.0;
    particle.mSizes.xy = 0.1;
    return particle;
}

struct ParticleSpawnState {
    ParticleGpuState mParticle;
    float3 mLocalPosition;
    float3 mLocalDirection;
    float mSpeed;
    float3 mLocalNormal; // The surface it was born on; zero away from any.
};

float3 NormalizeOr( float3 value, float3 fallback ) {
    static const float kMinimumLength = 0.0001;

    float size = length( value );
    return size > kMinimumLength ? value / size : fallback;
}

// Uniform unit vector: z uniform in [-1, 1] and the azimuth uniform give equal area per
// band ( Archimedes' hat-box theorem ).
float3 RandomUnitVector( inout uint random ) {
    float z = NextSignedRandom( random );
    float phi = NextRandom( random ) * kParticleTwoPi;
    float radial = sqrt( max( 0.0, 1.0 - z * z ) );

    return float3( radial * cos( phi ), z, radial * sin( phi ) );
}

float3 SampleShape( Pointer modules, uint record, inout uint random ) {
    uint shape = uint( GetModuleParameter( modules, record, 0 ).x );
    float radius = GetModuleParameter( modules, record, 1 ).x;
    bool surface = GetModuleParameter( modules, record, 3 ).x != 0.0;

    if ( shape == kParticleShapeSphere ) {
        // Volume density is uniform when the radius goes with the cube root.
        float3 direction = RandomUnitVector( random );
        return direction * ( surface ? radius : radius * pow( NextRandom( random ), 1.0 / 3.0 ) );
    }

    if ( shape == kParticleShapeBox ) {
        float3 extent = GetModuleParameter( modules, record, 2 ).xyz;
        float3 position = float3( NextSignedRandom( random ), NextSignedRandom( random ), NextSignedRandom( random ) );

        if ( surface ) {
            // Pick a face with probability proportional to its area, then push to it.
            float3 area = float3( extent.y * extent.z, extent.x * extent.z, extent.x * extent.y );
            float pick = NextRandom( random ) * ( area.x + area.y + area.z );
            uint axis = pick < area.x ? 0 : pick < area.x + area.y ? 1 : 2;
            position[axis] = NextRandom( random ) < 0.5 ? -1.0 : 1.0;
        }

        return position * extent;
    }

    if ( shape == kParticleShapeDisk ) {
        // In the emitter's XZ plane; the square root makes the area density uniform.
        float angle = NextRandom( random ) * kParticleTwoPi;
        float distance = surface ? radius : radius * sqrt( NextRandom( random ) );

        return float3( cos( angle ) * distance, 0.0, sin( angle ) * distance );
    }

    return 0;
}

// A direction uniformly distributed over the spherical cap of half-angle coneAngle around
// axis: cos(theta) uniform in [cos(angle), 1] gives equal area per band.
float3 SampleCone( float3 axis, float coneDegrees, inout uint random ) {
    static const float kNearlyVertical = 0.99;

    float3 helper = abs( axis.y ) < kNearlyVertical ? float3( 0, 1, 0 ) : float3( 1, 0, 0 );
    float3 tangent = normalize( cross( axis, helper ) );
    float3 bitangent = cross( axis, tangent );

    float azimuth = NextRandom( random ) * kParticleTwoPi;
    float cosTheta = lerp( cos( coneDegrees * kParticleDegreesToRadians ), 1.0, NextRandom( random ) );
    float sinTheta = sqrt( max( 0.0, 1.0 - cosTheta * cosTheta ) );

    return axis * cosTheta + ( tangent * cos( azimuth ) + bitangent * sin( azimuth ) ) * sinTheta;
}

float Vary( float value, float variation, inout uint random ) {
    return value * ( 1.0 + NextSignedRandom( random ) * variation );
}

// =================================================
// Mesh emission ( ParticleMeshSampling.cc )
// =================================================

// Rows per element of a sampling table.
static const uint kParticleMeshTriangleRows = 2;
static const uint kParticleMeshVertexRows = 2;
static const uint kParticleMeshSkinRows = 4;

struct ParticleMeshBuffers {
    Pointer mMeshes;
    Pointer mMeshData;
    Pointer mPalettes;
    uint mMesh; // ParticleGpuEmitter::mMesh
};

struct ParticleMeshPoint {
    float3 mPosition;
    float3 mNormal;
};

// An index in [0, count) from a uniform number in [0, 1).
uint PickIndex( float value, uint count ) {
    return min( uint( value * float( count ) ), count - 1 );
}

// Adds four joints' matrices, weighted by their influence, to a blended point and normal.
void AddInfluences( ParticleMeshBuffers buffers, ParticleGpuMesh mesh, uint row, ParticleMeshPoint rest, inout ParticleMeshPoint posed ) {
    uint4 joints = asuint( LoadModuleRow( buffers.mMeshData, row ) );
    float4 weights = LoadModuleRow( buffers.mMeshData, row + 1 );

    for ( uint influence = 0; influence < 4; ++influence ) {
        if ( weights[influence] > 0.0 && joints[influence] < mesh.mPaletteCount ) {
            float4x4 joint = LoadBufferValue<float4x4>( buffers.mPalettes, ( mesh.mPaletteFirst + joints[influence] ) * sizeof( float4x4 ) );
            posed.mPosition += mul( joint, float4( rest.mPosition, 1 ) ).xyz * weights[influence];
            posed.mNormal += mul( joint, float4( rest.mNormal, 0 ) ).xyz * weights[influence];
        }
    }
}

// A vertex in the mesh's current pose.
ParticleMeshPoint LoadMeshVertex( ParticleMeshBuffers buffers, ParticleGpuMesh mesh, uint vertex ) {
    uint row = mesh.mVertexFirst + vertex * kParticleMeshVertexRows;

    ParticleMeshPoint rest;
    rest.mPosition = LoadModuleRow( buffers.mMeshData, row ).xyz;
    rest.mNormal = LoadModuleRow( buffers.mMeshData, row + 1 ).xyz;

    if ( mesh.mPaletteCount == 0 ) {
        return rest;
    }

    uint skin = mesh.mSkinFirst + vertex * kParticleMeshSkinRows;
    ParticleMeshPoint posed = ( ParticleMeshPoint )0;
    AddInfluences( buffers, mesh, skin, rest, posed );
    AddInfluences( buffers, mesh, skin + 2, rest, posed );
    return posed;
}

// Picks a triangle by area with the alias table, then a uniform point on it.
ParticleMeshPoint SampleMeshSurface( ParticleMeshBuffers buffers, ParticleGpuMesh mesh, inout uint random ) {
    uint slot = mesh.mTriangleFirst + PickIndex( NextRandom( random ), mesh.mTriangleCount ) * kParticleMeshTriangleRows;
    uint4 triangle = asuint( LoadModuleRow( buffers.mMeshData, slot ) );

    if ( NextRandom( random ) >= LoadModuleRow( buffers.mMeshData, slot + 1 ).x ) {
        triangle = asuint( LoadModuleRow( buffers.mMeshData, mesh.mTriangleFirst + triangle.w * kParticleMeshTriangleRows ) );
    }

    // P = ( 1 - sqrt( r1 ) ) A + sqrt( r1 ) ( 1 - r2 ) B + sqrt( r1 ) r2 C.
    float root = sqrt( NextRandom( random ) );
    float second = NextRandom( random );
    float3 weights = float3( 1.0 - root, root * ( 1.0 - second ), root * second );
    ParticleMeshPoint point = ( ParticleMeshPoint )0;

    for ( uint corner = 0; corner < 3; ++corner ) {
        ParticleMeshPoint vertex = LoadMeshVertex( buffers, mesh, triangle[corner] );
        point.mPosition += vertex.mPosition * weights[corner];
        point.mNormal += vertex.mNormal * weights[corner];
    }

    return point;
}

// EvaluateParticleSpawnModule's mesh location.
void PlaceOnMesh( ParticleMeshBuffers buffers, uint source, float offset, inout ParticleSpawnState state, inout uint random ) {
    // Without a mesh the particle stays where the modules before put it.
    if ( buffers.mMesh == 0 ) {
        return;
    }

    ParticleGpuMesh mesh = LoadBufferValue<ParticleGpuMesh>( buffers.mMeshes, ( buffers.mMesh - 1 ) * sizeof( ParticleGpuMesh ) );
    ParticleMeshPoint point;

    if ( source == kParticleMeshVertices ) {
        point = LoadMeshVertex( buffers, mesh, PickIndex( NextRandom( random ), mesh.mVertexCount ) );
    }
    else {
        point = SampleMeshSurface( buffers, mesh, random );
    }

    state.mLocalNormal = NormalizeOr( mul( mesh.mNormalToEmitter, float4( point.mNormal, 0 ) ).xyz, float3( 0, 1, 0 ) );
    state.mLocalPosition = mul( mesh.mToEmitter, float4( point.mPosition, 1 ) ).xyz + state.mLocalNormal * offset;
}

// EvaluateParticleSpawnModule.
void EvaluateSpawnModule( Pointer modules, uint record, ParticleMeshBuffers meshes, inout ParticleSpawnState state, inout uint random ) {
    uint type = GetModuleType( modules, record );

    if ( type == kParticleModuleShapeLocation ) {
        state.mLocalPosition = SampleShape( modules, record, random );
    }
    else if ( type == kParticleModuleMeshLocation ) {
        PlaceOnMesh( meshes, uint( GetModuleParameter( modules, record, 0 ).x ), GetModuleParameter( modules, record, 1 ).x, state, random );
    }
    else if ( type == kParticleModuleInitialVelocity ) {
        float3 axis = NormalizeOr( GetModuleParameter( modules, record, 1 ).xyz, float3( 0, 1, 0 ) );
        uint mode = uint( GetModuleParameter( modules, record, 0 ).x );

        if ( mode == kParticleVelocityRadial ) {
            state.mLocalDirection = NormalizeOr( state.mLocalPosition, axis );
        }
        else {
            float3 center = mode == kParticleVelocityNormal ? NormalizeOr( state.mLocalNormal, axis ) : axis;
            state.mLocalDirection = SampleCone( center, GetModuleParameter( modules, record, 2 ).x, random );
        }

        state.mSpeed = Vary( GetModuleParameter( modules, record, 3 ).x, GetModuleParameter( modules, record, 4 ).x, random );
    }
    else if ( type == kParticleModuleInitialLifetime ) {
        state.mParticle.mVelocityLifetime.w = max( kParticleMinLifetime,
            Vary( GetModuleParameter( modules, record, 0 ).x, GetModuleParameter( modules, record, 1 ).x, random ) );
    }
    else if ( type == kParticleModuleInitialSize ) {
        state.mParticle.mSizes.x = max( 0.0, Vary( GetModuleParameter( modules, record, 0 ).x, GetModuleParameter( modules, record, 1 ).x, random ) );
        state.mParticle.mSizes.y = state.mParticle.mSizes.x;
    }
    else if ( type == kParticleModuleInitialColor ) {
        state.mParticle.mBaseColor = GetModuleParameter( modules, record, 0 );
        state.mParticle.mColor = state.mParticle.mBaseColor;
    }
    else if ( type == kParticleModuleInitialRotation ) {
        float minimum = GetModuleParameter( modules, record, 0 ).x;
        float maximum = GetModuleParameter( modules, record, 1 ).x;
        state.mParticle.mSizes.z = lerp( minimum, maximum, NextRandom( random ) ) * kParticleDegreesToRadians;
    }
}

// EvaluateParticleUpdateModule. Returns true for the collision module, which acts after
// the position is integrated.
bool EvaluateUpdateModule( Pointer modules, Pointer curves, uint record, inout ParticleGpuState particle, float timeStep ) {
    uint type = GetModuleType( modules, record );

    if ( type == kParticleModuleAcceleration ) {
        particle.mVelocityLifetime.xyz += GetModuleParameter( modules, record, 0 ).xyz * timeStep;
    }
    else if ( type == kParticleModuleDrag ) {
        // Exact solution of dv/dt = -drag * v over the step: no overshoot at large drag.
        particle.mVelocityLifetime.xyz *= exp( -GetModuleParameter( modules, record, 0 ).x * timeStep );
    }
    else if ( type == kParticleModuleSizeOverLife ) {
        particle.mSizes.y = EvaluateParameterCurve( modules, curves, record, 0, GetNormalizedAge( particle ) );
    }
    else if ( type == kParticleModuleColorOverLife ) {
        uint curve = asuint( GetModuleParameter( modules, record, 0 ).x );
        particle.mColor = EvaluateParticleCurve( curves, curve, GetNormalizedAge( particle ) );
    }
    else if ( type == kParticleModuleAlphaFade ) {
        // Smoothstep ramps over the first and last fractions of the life.
        float age = GetNormalizedAge( particle );
        float fadeIn = GetModuleParameter( modules, record, 0 ).x;
        float fadeOut = GetModuleParameter( modules, record, 1 ).x;
        float rise = fadeIn > 0.0 ? smoothstep( 0.0, fadeIn, age ) : 1.0;
        float fall = fadeOut > 0.0 ? 1.0 - smoothstep( 1.0 - fadeOut, 1.0, age ) : 1.0;

        particle.mColor.a *= rise * fall;
    }
    else if ( type == kParticleModuleRotationRate ) {
        particle.mSizes.z += GetModuleParameter( modules, record, 0 ).x * timeStep;
    }

    return type == kParticleModuleCollision;
}

// Resets size and colour to their base, runs the update stack, then integrates the position
// ( semi-implicit Euler ). Returns the collision module's record, or kInvalidGpuParticleSlot.
uint UpdateParticle( Pointer modules, Pointer curves, ParticleGpuEmitter emitter, inout ParticleGpuState particle, float timeStep ) {
    uint collision = kInvalidGpuParticleSlot;

    particle.mSizes.y = particle.mSizes.x;
    particle.mColor = particle.mBaseColor;

    for ( uint module = 0; module < emitter.mUpdateCount; ++module ) {
        uint record = emitter.mUpdateFirst + module * kGpuParticleModuleRows;

        if ( EvaluateUpdateModule( modules, curves, record, particle, timeStep ) ) {
            collision = record;
        }
    }

    particle.mPositionAge.xyz += particle.mVelocityLifetime.xyz * timeStep;
    return collision;
}
