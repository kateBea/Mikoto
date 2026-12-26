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

// Fills the fog's grid with what the air scatters towards the camera and what it takes away. Everything in a cell
// is added up first and lit once, so overlapping volumes cost little more than one.
//
// Wronski, "Volumetric Fog", SIGGRAPH 2014.
// https://bartwronski.com/wp-content/uploads/2014/08/bwronski_volumetric_fog_siggraph2014.pdf
// History after Godot's volumetric fog.
// https://github.com/godotengine/godot/blob/master/servers/rendering/renderer_rd/shaders/environment/volumetric_fog_process.glsl

#include "Fog_Common.slang"

struct Parameters {
    uint64_t mFrame;
    uint64_t mCamera;
    uint64_t mShadows;
    uint mShadowCount;
    uint mLighting;
    uint mExtinction;
    uint mSun;// kNoAirTexture without sharp shafts
    uint mHistory;
    uint mExtinctionHistory;
    uint mSunHistory;
    uint mIrradiance;
    uint mSampler;
    float mAmbientScale;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

// A cell whose lamps got this much brighter or darker forgets what it was: a flash leaves no ghost.
static const float kSuddenChange = 0.5;

/** Everything in one cell, whatever it came from. Coefficients per metre. */
struct FogCell {
    float3 mScattering;
    float3 mExtinction;
    float mAnisotropy; // the mean, weighted by scattering
    float mShadowed;   // the share of the scattering that receives shadows
};

/** The light in a cell, per unit of scattering. */
struct FogLight {
    float3 mRadiance;
    float3 mSun;          // what the shadowed sun would add without anything in its way
    float mSunVisibility; // how much of it is there
    float mLampBrightness;// of all lamps at the cell's centre, without shadows: it changes only when they do
};

float FogRandom( inout uint state ) {
    state = state * 747796405u + 2891336453u;
    uint value = ( ( state >> ( ( state >> 28u ) + 4u ) ) ^ state ) * 277803737u;
    value = ( value >> 22u ) ^ value;
    return float( value >> 8u ) / 16777216.0;
}

FogCell GatherFog( uint64_t data, CameraRay ray, float begin, float end, float distance ) {
    FogCell cell = ( FogCell )0;
    float3 position = ray.mOrigin + distance * ray.mDirection;
    float weight = 0.0;

    for ( uint index = 0; index < VolumeCount( data ); ++index ) {
        VolumeRecord medium = LoadVolume( data, index );
        if ( IsSmoke( medium ) ) {
            continue;// much finer than the grid: SmokeRender_Comp draws it
        }

        float density = GetVolumeMeanDensity( data, medium, ray.mOrigin, ray.mDirection, begin, end, distance );
        if ( density <= 0.0 ) {
            continue;
        }

        float3 scattering = density * GetVolumeScattering( medium, position, density );
        float share = dot( scattering, float3( 1.0 ) );
        cell.mScattering += scattering;
        cell.mExtinction += density * ( medium.mAbsorptionDensity.xyz + medium.mScatteringPhase.xyz );
        cell.mAnisotropy += share * medium.mScatteringPhase.w;
        cell.mShadowed += medium.mFlags.w != 0 ? share : 0.0;
        weight += share;
    }

    if ( weight > 0.0 ) {
        cell.mAnisotropy /= weight;
        cell.mShadowed /= weight;
    }

    return cell;
}

FogLight LightFog( FogCell fog, CameraInfo camera, float3 position, float3 centre, float3 direction, float2 uv ) {
    float3 viewPosition = mul( camera.mViewMatrix, float4( position, 1.0 ) ).xyz;
    float4 screenPosition = float4( uv * camera.mScreenDimensions.xy, 0.0, 1.0 );
    FogLight result = ( FogLight )0;
    bool hasSun = false;

    LightIterator lights = GetLights( camera, viewPosition, screenPosition );
    LightInfo light;

    while ( GetNextLight( lights, position, light ) ) {
        AirIlluminance incoming;
        bool isReached = GetAirIlluminance( camera, light, position, incoming );
        bool isLamp = !incoming.mIsSun && light.mActiveLightType != LIGHT_TYPE_AREA;

        if ( isLamp ) {
            result.mLampBrightness += dot( light.mDiffuse.rgb * light.mIntensity, float3( 1.0 / 3.0 ) ) * GetPunctualAttenuation( light, light.mPosition.xyz - centre );
        }

        if ( !isReached ) {
            continue;
        }

        float3 arriving = incoming.mValue * VolumePhaseHG( dot( -direction, incoming.mIncoming ), fog.mAnisotropy );

        if ( incoming.mIsSun ) {
            arriving *= CloudSurfaceShadow( camera.mClouds, position, incoming.mIncoming );
        }

        float geometryVisibility = 1.0;

        if ( fog.mShadowed > 0.0 ) {
            geometryVisibility = MediumGeometryVisibility( light, position, camera, parameters.mShadows, parameters.mShadowCount );
            arriving *= lerp( float3( 1.0 ), GetFogTransmittance( camera, position, incoming.mIncoming, incoming.mDistance, incoming.mIsSun ), fog.mShadowed );
        }

        if ( incoming.mIsSun && light.mShadowIndex >= 0 && !hasSun ) {
            result.mSun = arriving * fog.mShadowed;
            result.mSunVisibility = geometryVisibility;
            hasSun = true;
        }

        result.mRadiance += arriving * lerp( 1.0, geometryVisibility, fog.mShadowed );
    }

    return result;
}

// The light from all around, the same in every direction: of the place itself where the scene has bounced light,
// else the sky's mean.
float3 GetFogAmbient( uint64_t ambientLight, float3 position ) {
    if ( parameters.mAmbientScale <= 0.0 ) {
        return float3( 0.0 );
    }

    return GetAmbientLight( ambientLight, position, float3( 0.0 ), parameters.mAmbientScale * GetSkyMean( parameters.mIrradiance, parameters.mSampler ) );
}

// Where a point was in the last frame's grid; w is 0 where that frame didn't show it.
float4 GetPreviousCell( FogFrame frame, float3 position ) {
    float4 clip = mul( frame.mPreviousViewProjection, float4( position, 1.0 ) );
    float2 uv = float2( clip.x / clip.w * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5 );
    float3 offset = position - frame.mPreviousCamera.xyz;
    float distance = frame.mPreviousCamera.w != 0.0 ? dot( offset, frame.mPreviousForward.xyz ) : length( offset );

    if ( clip.w <= 0.0 || any( uv < 0.0 ) || any( uv > 1.0 ) || distance <= 0.0 || distance >= frame.mPreviousForward.w ) {
        return float4( 0.0 );
    }

    AirFrame previous = frame.mAir;
    previous.mRange.y = frame.mPreviousForward.w;
    return float4( uv, GetFogSlice( previous, distance ) / float( previous.mGrid.z ), 1.0 );
}

[shader( "compute" )]
[numthreads( kVolumeGroupSide, kVolumeGroupSide, kVolumeGroupSide )]
void main( uint3 cell : SV_DispatchThreadID ) {
    FogFrame frame = LoadBufferValue<FogFrame>( parameters.mFrame, 0 );
    if ( any( cell >= frame.mAir.mGrid.xyz ) ) {
        return;
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    uint random = cell.x * 1973u + cell.y * 9277u + cell.z * 26699u + frame.mFrameIndex * 31847u;
    float2 uv = ( float2( cell.xy ) + 0.5 ) / float2( frame.mAir.mGrid.xy );
    CameraRay ray = GetCameraRay( camera, uv );
    float begin = GetFogSliceDistance( frame.mAir, float( cell.z ) );
    float end = GetFogSliceDistance( frame.mAir, float( cell.z ) + 1.0 );
    float distance = lerp( begin, end, 0.05 + 0.9 * FogRandom( random ) );
    float3 position = ray.mOrigin + distance * ray.mDirection;

    FogCell fog = GatherFog( camera.mVolumes, ray, begin, end, distance );
    FogLight light = ( FogLight )0;
    float3 source = 0.0;

    if ( any( fog.mScattering > 0.0 ) ) {
        light = LightFog( fog, camera, position, ray.mOrigin + 0.5 * ( begin + end ) * ray.mDirection, ray.mDirection, uv );
        source = fog.mScattering * ( GetFogAmbient( camera.mAmbientLight, position ) + light.mRadiance );
    }

    float4 lighting = float4( source, light.mLampBrightness );
    float4 extinction = float4( fog.mExtinction, 0.0 );
    float4 sun = float4( fog.mScattering * light.mSun, light.mSunVisibility );
    float4 previous = frame.mHistoryWeight > 0.0 ? GetPreviousCell( frame, position ) : float4( 0.0 );

    if ( previous.w > 0.0 ) {
        SamplerState sampler = samplers[parameters.mSampler];
        float4 oldLighting = volumes[parameters.mHistory].SampleLevel( sampler, previous.xyz, 0.0 );
        float brighter = max( lighting.a, oldLighting.a );
        bool isSudden = abs( lighting.a - oldLighting.a ) > kSuddenChange * brighter && brighter * dot( fog.mScattering, float3( 1.0 ) ) > 1e-8;
        float weight = isSudden ? 0.0 : frame.mHistoryWeight;

        lighting.rgb = lerp( lighting.rgb, oldLighting.rgb, weight );
        extinction.rgb = lerp( extinction.rgb, volumes[parameters.mExtinctionHistory].SampleLevel( sampler, previous.xyz, 0.0 ).rgb, weight );

        if ( parameters.mSun != kNoAirTexture ) {
            sun = lerp( sun, volumes[parameters.mSunHistory].SampleLevel( sampler, previous.xyz, 0.0 ), weight );
        }
    }

    volumeOutputs[parameters.mLighting][cell] = min( lighting, 60000.0 );
    volumeOutputs[parameters.mExtinction][cell] = min( extinction, 60000.0 );

    if ( parameters.mSun != kNoAirTexture ) {
        volumeOutputs[parameters.mSun][cell] = min( sun, 60000.0 );
    }
}
