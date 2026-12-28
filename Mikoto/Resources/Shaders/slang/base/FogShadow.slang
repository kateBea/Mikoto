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

// What fog and smoke let through of a light. Even and height fog have an exact answer. Everything else has to be
// marched, which is too dear for every point and light: for the sun, FogShadow_Comp marches it once per frame
// into boxes around the camera that lie along the sunlight, and points look their share up.

#pragma once

#include "Camera_Helpers.slang"
#include "Clouds_Shadow.slang"
#include "Memory_Helpers.slang"
#include "Volume_Helpers.slang"

static const uint kFogShadowCascades = 3;
static const uint kFogShadowWidth = 64;
static const uint kFogShadowDepth = 32;
static const float kFogShadowSunCosine = 0.999;
static const float kFogShadowMargin = 0.02;
static const uint kFogShadowSteps = 4;// towards lights other than the sun

// FogShadowFrame in AirModule.hh.
struct FogShadowFrame {
    float4 mCascades[kFogShadowCascades];// xyz: centre in the world; w: half width in metres
    float4 mRight;                       // the boxes' axes; mToSun points towards the sun
    float4 mUp;
    float4 mToSun;
    uint mOpticalDepth;                  // the boxes on top of each other, each with its first slice at the sun
    uint mOutput;
    uint mSampler;
    uint mIsEnabled;
};

MKT_DECLARE_TEXTURE_SRV( Texture3D<float4> ) fogShadowVolumes;
MKT_DECLARE_SAMPLERS fogShadowSamplers;

// A cell's place in its box: xy in [ 0, 1 ] across it, z from its side at the sun to the far one.
float3 GetFogShadowCoordinates( FogShadowFrame frame, uint cascade, float3 position ) {
    float4 box = frame.mCascades[cascade];
    float3 offset = ( position - box.xyz ) / ( 2.0 * box.w );
    return float3( dot( offset, frame.mRight.xyz ), dot( offset, frame.mUp.xyz ), -dot( offset, frame.mToSun.xyz ) ) + 0.5;
}

// The optical depth between a point and the sun of all volumes that have to be marched; none far away.
float3 GetMarchedSunDepth( FogShadowFrame frame, float3 position ) {
    for ( uint cascade = 0; cascade < kFogShadowCascades; ++cascade ) {
        float3 place = GetFogShadowCoordinates( frame, cascade, position );

        if ( any( place < kFogShadowMargin ) || any( place > 1.0 - kFogShadowMargin ) ) {
            continue;
        }

        // Half a cell inside its box: filtering must not reach the next one.
        float slice = clamp( place.z * float( kFogShadowDepth ), 0.5, float( kFogShadowDepth ) - 0.5 );
        float3 coordinates = float3( place.xy, ( float( cascade * kFogShadowDepth ) + slice ) / float( kFogShadowCascades * kFogShadowDepth ) );
        return fogShadowVolumes[frame.mOpticalDepth].SampleLevel( fogShadowSamplers[frame.mSampler], coordinates, 0.0 ).rgb;
    }

    return float3( 0.0 );
}

float3 GetFogTransmittance( CameraInfo camera, float3 position, float3 toLight, float distance, bool isDirectional ) {
    if ( VolumeCount( camera.mVolumes ) == 0 ) {
        return float3( 1.0 );
    }

    // One call for both ways: each brings the volumes' materials into the shader.
    uint kinds = kVolumesAll;
    uint steps = kFogShadowSteps;
    float3 marchedDepth = float3( 0.0 );

    if ( isDirectional && camera.mFogShadow != 0 ) {
        FogShadowFrame frame = LoadBufferValue<FogShadowFrame>( camera.mFogShadow, 0 );

        if ( frame.mIsEnabled != 0 && dot( toLight, frame.mToSun.xyz ) > kFogShadowSunCosine ) {
            kinds = kVolumesAnalytic;
            steps = 1;
            marchedDepth = GetMarchedSunDepth( frame, position );
        }
    }

    return exp( -GetVolumeOpticalDepth( camera.mVolumes, position, toLight, distance, kinds, steps ) - marchedDepth );
}

static const float kSunDistance = 1e30;

/** The sun's light through everything in the air: clouds, fog, smoke. */
float3 GetSunTransmittance( CameraInfo camera, float3 position, float3 toSun ) {
    return CloudSurfaceShadow( camera.mClouds, position, toSun ) * GetFogTransmittance( camera, position, toSun, kSunDistance, true );
}
