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

// The light that reaches a point from all around it: what the sky, lamps and the sun leave after bouncing off
// other things. It comes from grids of points that each know how bright it is in every direction:
//
//   live   four boxes around the camera, each three times as large as the one before, filled by rays that end
//          in the radiance cache ( AmbientVolume_Comp )
//   baked  probe volumes placed in the world ( ProbeVolumeComponent ), on devices that trace no rays
//
// Where neither reaches, it is the sky's light, as the irradiance cube has it.
//
// ProbeVolume.slang says what a point of a grid keeps.

#pragma once

#include "Base.slang"
#include "Luminance.slang"
#include "Memory_Helpers.slang"
#include "ProbeVolume.slang"

static const uint kAmbientCascadeCount = 4;
static const uint kAmbientCells = 32;// per axis of a cascade, a power of two

/** Where one box of the live volume stands. CPU layout: AmbientCascade in AmbientLightModule.hh. */
struct AmbientCascade {
    int3 mOrigin;        // its first cell, counted from the world's origin
    float mCellSize;     // in metres
    int3 mPreviousOrigin;// before its last update; cells outside of it hold nothing yet
    uint mIsFilled;      // zero before the first update
    uint4 mTextures;     // red, green, blue: M0 in x, M1 in yzw; then validity in x, updates in y
    uint4 mImages;       // the same, to write
};

/** A box of baked light. CPU layout: ProbeVolumeRecord in AmbientLightModule.hh. */
struct ProbeVolumeRecord {
    ProbeVolume mVolume;
    uint4 mColors;   // textures: red, green, blue, the sky's share
    uint mValidity;  // texture
    uint mIndex;     // texture
    uint2 mPadding;
};

/** A place that the sky reaches less than the open: a room. CPU layout: SkyShelter in AmbientLightModule.hh. */
struct SkyShelter {
    float4 mToLocal[3];  // rows, from the world to a box or ball whose sides are one away from its middle
    float3 mHalfExtents; // in metres
    float mFade;         // metres over which it begins
    float mReach;        // metres it reaches past its sides
    float mVisibility;   // the part of the sky's light that comes in
    uint mIsBall;
    uint mPadding;
};

/** CPU layout: AmbientLightFrame in AmbientLightModule.hh. */
struct AmbientLightFrame {
    AmbientCascade mCascades[kAmbientCascadeCount];
    uint64_t mProbeVolumes;
    uint mProbeVolumeCount;
    uint mCascadeCount;  // zero without the live volume
    uint mSampler;       // repeats: cells keep their place in the textures while the volume moves
    uint mAtlasSampler;
    uint mUpdatedCascade;
    uint mFrameIndex;
    uint64_t mShelters;
    uint mShelterCount;
    uint mPadding;
};

MKT_DECLARE_TEXTURE_SRV( Texture3D<float4> ) ambientVolumes;
MKT_DECLARE_SAMPLERS ambientSamplers;

static const float kAmbientMinWeight = 1e-3;
// How many cells a cascade fades over at its edge.
static const float kAmbientFadeCells = 3.0;
float3 SampleAmbientMoments( uint3 colors, uint samplerIndex, float3 uvw, float3 normal, float validity ) {
    SamplerState sampler = ambientSamplers[NonUniformResourceIndex( samplerIndex )];
    float3 light;

    for ( uint channel = 0; channel < 3; ++channel ) {
        light[channel] = GetAmbientMoments( ambientVolumes[NonUniformResourceIndex( colors[channel] )].SampleLevel( sampler, uvw, 0.0 ) / validity, normal );
    }

    return light;
}

/** Light in rgb, and in w how much of it this box answers for. */
float4 SampleAmbientCascade( AmbientLightFrame frame, AmbientCascade cascade, float3 position, float3 normal ) {
    if ( cascade.mIsFilled == 0 ) {
        return 0.0;
    }

    float3 cell = position / cascade.mCellSize + normal * kAmbientNormalOffset;
    float3 inside = min( cell - float3( cascade.mOrigin ), float3( cascade.mOrigin + int( kAmbientCells ) ) - cell );
    // The outermost half cell would blend with the opposite side.
    float weight = saturate( ( min( inside.x, min( inside.y, inside.z ) ) - 0.5 ) / kAmbientFadeCells );

    if ( weight <= 0.0 ) {
        return 0.0;
    }

    float3 uvw = cell / float( kAmbientCells );
    float validity = ambientVolumes[NonUniformResourceIndex( cascade.mTextures.w )].SampleLevel( ambientSamplers[NonUniformResourceIndex( frame.mSampler )], uvw, 0.0 ).x;

    if ( validity < kAmbientMinValidity ) {
        return 0.0;
    }

    return float4( SampleAmbientMoments( cascade.mTextures.xyz, frame.mSampler, uvw, normal, validity ), weight );
}

struct BindlessProbeTextures : IProbeVolumeTextures {
    ProbeVolumeRecord mRecord;
    uint mSampler;

    float4 LoadBrick( uint3 brick ) {
        return ambientVolumes[NonUniformResourceIndex( mRecord.mIndex )].Load( int4( brick, 0 ) );
    }

    float4 Sample( uint kind, float3 uvw ) {
        uint texture = kind == kProbeValidity ? mRecord.mValidity : mRecord.mColors[kind];
        return ambientVolumes[NonUniformResourceIndex( texture )].SampleLevel( ambientSamplers[NonUniformResourceIndex( mSampler )], uvw, 0.0 );
    }
};

/** The part of the open sky's light that reaches a point: less than one in the rooms somebody marked. */
float GetSkyVisibility( AmbientLightFrame frame, float3 position ) {
    float visibility = 1.0;

    for ( uint index = 0; index < frame.mShelterCount; ++index ) {
        SkyShelter shelter = LoadBufferValue<SkyShelter>( frame.mShelters, index * sizeof( SkyShelter ) );
        float4 point = float4( position, 1.0 );
        float3 local = float3( dot( shelter.mToLocal[0], point ), dot( shelter.mToLocal[1], point ), dot( shelter.mToLocal[2], point ) );

        // Metres to the nearest side, positive inside.
        float3 toSides = ( 1.0 - abs( local ) ) * shelter.mHalfExtents;
        float inside = shelter.mIsBall != 0 ? ( 1.0 - length( local ) ) * shelter.mHalfExtents.x : min( toSides.x, min( toSides.y, toSides.z ) );
        float weight = saturate( ( inside + shelter.mReach ) / shelter.mFade );
        visibility = min( visibility, lerp( 1.0, shelter.mVisibility, weight ) );
    }

    return visibility;
}

/** The light a surface receives from around it, divided by pi, or a point in the air with a normal of zero.
 *  @p sky is what it would receive under an open sky. */
float3 GetAmbientLight( uint64_t frameAddress, float3 position, float3 normal, float3 sky ) {
    if ( frameAddress == 0 ) {
        return sky;
    }

    AmbientLightFrame frame = LoadBufferValue<AmbientLightFrame>( frameAddress, 0 );
    float3 light = 0.0;
    float remaining = 1.0;

    for ( uint cascade = 0; cascade < frame.mCascadeCount && remaining > kAmbientMinWeight; ++cascade ) {
        float4 found = SampleAmbientCascade( frame, frame.mCascades[cascade], position, normal );
        light += found.rgb * found.w * remaining;
        remaining *= 1.0 - found.w;
    }

    for ( uint index = 0; index < frame.mProbeVolumeCount && remaining > kAmbientMinWeight; ++index ) {
        ProbeVolumeRecord volume = LoadBufferValue<ProbeVolumeRecord>( frame.mProbeVolumes, index * sizeof( ProbeVolumeRecord ) );
        BindlessProbeTextures textures = { volume, frame.mAtlasSampler };
        float4 found = SampleProbeVolume( textures, volume.mVolume, position, normal, sky );
        light += found.rgb * found.w * remaining;
        remaining *= 1.0 - found.w;
    }

    return remaining > kAmbientMinWeight ? light + sky * remaining * GetSkyVisibility( frame, position ) : light;
}

/** How much of the sky's reflection to believe where the light around a point is @p ambient instead of @p sky:
 *  a closed room must not mirror the sky. */
float GetAmbientReflectionScale( uint64_t frameAddress, float3 ambient, float3 sky ) {
    return frameAddress == 0 ? 1.0 : saturate( GetLuminance( ambient ) / max( GetLuminance( sky ), 1e-6 ) );
}
