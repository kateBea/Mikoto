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

// Looks through all smoke at half resolution: its light, how much it lets through, and from where to where it
// stands. GetAirLight puts that between the camera and everything else.
//
//   L = sum( T_i ( S_i / sigma_i ) ( 1 - e^( -sigma_i s ) ) ),   T_i+1 = T_i e^( -sigma_i s )
//
// Sunlight that was scattered more than once reaches deeper and forgets where it came from; octaves with a
// weaker extinction and a rounder phase function stand for it:
//
//   S = sigma_s E sum( a^i p( c^i g ) e^( -b^i tau ) )
//
// Wrenninge, Kulla and Lundqvist, "Oz: The Great and Volumetric", SIGGRAPH 2013.
// Hillaire, "Physically Based Sky, Atmosphere and Cloud Rendering in Frostbite", SIGGRAPH 2016.
// https://media.contentapi.ea.com/content/dam/eacom/frostbite/files/s2016-pbs-frostbite-sky-clouds-new.pdf

#include "Fog_Common.slang"

struct Parameters {
    uint64_t mCamera;
    uint64_t mShadows;
    uint mShadowCount;
    uint mDepth;
    uint mOutput;
    uint mRange;
    uint mIrradiance;
    uint mSampler;
    float mAmbientScale;
    float mStepScale;   // voxels a step
    uint mLightInterval;// steps between two looks at the lamps
    uint mFrameIndex;
    uint2 mPadding;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) imageOutputs;

static const uint kMaxSmokeOnRay = 8;
static const uint kMaxSteps = 384;
static const float kOpaque = 0.005;       // less light than this isn't worth another step
static const float kStepPixels = 1.5;     // far away a step needn't be finer than this many pixels are wide
static const uint kScatteringOctaves = 3;
static const float kOctaveLight = 0.5;
static const float kOctaveExtinction = 0.4;
static const float kOctavePhase = 0.5;
static const float kAmbientExtinction = 0.5;// light from all around finds shorter ways in than straight down

struct SmokeOnRay {
    VolumeRecord mMedium;
    SmokeGrid mGrid;
    float mEntry;
    float mExit;
    float mVoxelSize;
};

// The farthest of the four pixels: whoever is nearer takes a share of the layer.
float GetSceneDistance( CameraInfo camera, uint2 pixel, CameraRay ray ) {
    uint width;
    uint height;
    textures[parameters.mDepth].GetDimensions( width, height );
    float farthest = 0.0;

    for ( uint index = 0; index < 4; ++index ) {
        int2 tap = min( int2( 2 * pixel + uint2( index & 1u, index >> 1u ) ), int2( width, height ) - 1 );
        float depth = textures[parameters.mDepth].Load( int3( tap, 0 ) ).r;

        if ( depth >= 1.0 ) {
            return 1e30;
        }

        float2 uv = ( float2( tap ) + 0.5 ) / float2( width, height );
        float4 world = mul( camera.mInverseViewProjection, float4( uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0 ) );
        farthest = max( farthest, dot( world.xyz / world.w - ray.mOrigin, ray.mDirection ) );
    }

    return farthest;
}

// Lamps and the light from all around, per unit of scattering, without the smoke's own shadow.
float3 GetLampLight( CameraInfo camera, float3 position, float3 direction, float2 uv, float anisotropy, bool isShadowed ) {
    float3 viewPosition = mul( camera.mViewMatrix, float4( position, 1.0 ) ).xyz;
    LightIterator lights = GetLights( camera, viewPosition, float4( uv * camera.mScreenDimensions.xy, 0.0, 1.0 ) );
    LightInfo light;
    float3 sum = float3( 0.0 );

    while ( GetNextLight( lights, position, light ) ) {
        AirIlluminance incoming;

        if ( light.mActiveLightType != LIGHT_TYPE_DIRECTIONAL && GetAirIlluminance( camera, light, position, incoming ) ) {
            float visibility = isShadowed ? MediumGeometryVisibility( light, position, camera, parameters.mShadows, parameters.mShadowCount ) : 1.0;
            sum += incoming.mValue * visibility * VolumePhaseHG( dot( -direction, incoming.mIncoming ), anisotropy );
        }
    }

    return sum;
}

// The suns outside of the smoke: illuminance and direction of the brightest one with its shadow.
bool GetSmokeSun( CameraInfo camera, float3 position, bool isShadowed, out float3 illuminance, out float3 toSun ) {
    LightIterator suns = GetSuns( camera );
    LightInfo sun;
    illuminance = float3( 0.0 );
    toSun = float3( 0.0, 1.0, 0.0 );

    while ( GetNextLight( suns, position, sun ) ) {
        AirIlluminance incoming;

        if ( sun.mActiveLightType != LIGHT_TYPE_DIRECTIONAL || !GetAirIlluminance( camera, sun, position, incoming ) ) {
            continue;
        }

        illuminance = incoming.mValue * CloudSurfaceShadow( camera.mClouds, position, incoming.mIncoming );
        toSun = incoming.mIncoming;

        if ( isShadowed ) {
            illuminance *= MediumGeometryVisibility( sun, position, camera, parameters.mShadows, parameters.mShadowCount ) *
                           exp( -GetVolumeOpticalDepth( camera.mVolumes, position, toSun, kSunDistance, kVolumesAnalytic, 1 ) );
        }

        return true;
    }

    return false;
}

// How far the ray goes until it leaves a brick.
float GetBrickExit( SmokeOnRay smoke, CameraRay ray, float distance, uint3 brick ) {
    float3 origin = mul( smoke.mMedium.mWorldToLocal, float4( ray.mOrigin, 1.0 ) ).xyz + 0.5;
    float3 direction = mul( smoke.mMedium.mWorldToLocal, float4( ray.mDirection, 0.0 ) ).xyz;
    float3 side = ( float3( brick ) + select( direction > 0.0, float3( 1.0 ), float3( 0.0 ) ) ) / float3( smoke.mGrid.mBricks );
    float3 ends = select( abs( direction ) < 1e-9, float3( 1e30 ), ( side - origin ) / direction );
    return max( min( ends.x, min( ends.y, ends.z ) ), distance );
}

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint width;
    uint height;
    imageOutputs[parameters.mOutput].GetDimensions( width, height );

    if ( any( thread.xy >= uint2( width, height ) ) ) {
        return;
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float2 uv = ( float2( thread.xy ) + 0.5 ) / float2( width, height );
    CameraRay ray = GetCameraRay( camera, uv );
    float end = GetSceneDistance( camera, thread.xy, ray );

    SmokeOnRay smokes[kMaxSmokeOnRay];
    uint count = 0;
    float start = 1e30;
    float last = 0.0;
    float voxel = 1e30;

    for ( uint index = 0; index < VolumeCount( camera.mVolumes ) && count < kMaxSmokeOnRay; ++index ) {
        VolumeRecord medium = LoadVolume( camera.mVolumes, index );
        float entry;
        float exit;

        if ( IsSmoke( medium ) && VolumeRayInterval( medium, ray.mOrigin, ray.mDirection, entry, exit ) && entry < end ) {
            SmokeOnRay smoke;
            smoke.mMedium = medium;
            smoke.mGrid = GetSmokeGrid( medium );
            smoke.mEntry = max( entry, 0.0 );
            smoke.mExit = min( exit, end );
            smoke.mVoxelSize = medium.mNoise.y;
            smokes[count++] = smoke;
            start = min( start, smoke.mEntry );
            last = max( last, smoke.mExit );
            voxel = min( voxel, smoke.mVoxelSize );
        }
    }

    float3 radiance = float3( 0.0 );
    float transmittance = 1.0;
    float2 range = float2( 0.0 );

    if ( count != 0 ) {
        float pixelAngle = 4.0 / ( abs( camera.mProjection[1][1] ) * camera.mScreenDimensions.y );
        float3 sky = parameters.mAmbientScale > 0.0 ? parameters.mAmbientScale * GetSkyMean( parameters.mIrradiance, parameters.mSampler ) : float3( 0.0 );
        float noise = InterleavedGradientNoise( float2( thread.xy ), parameters.mFrameIndex );
        float distance = start;
        float near = 1e30;
        float far = 0.0;
        float3 lamps = float3( 0.0 );
        float3 ambient = float3( 0.0 );
        float3 sun = float3( 0.0 );
        float3 toSun = float3( 0.0, 1.0, 0.0 );
        uint sinceLight = parameters.mLightInterval;
        bool wasEmpty = true;

        for ( uint step = 0; step < kMaxSteps && distance < last && transmittance > kOpaque; ++step ) {
            float length = max( voxel * parameters.mStepScale, distance * pixelAngle * kStepPixels );
            float next = 1e30;
            bool isEmpty = true;

            for ( uint index = 0; index < count; ++index ) {
                SmokeOnRay smoke = smokes[index];

                if ( distance >= smoke.mExit ) {
                    continue;
                }

                if ( distance < smoke.mEntry ) {
                    next = min( next, smoke.mEntry );
                    continue;
                }

                float3 place = mul( smoke.mMedium.mWorldToLocal, float4( ray.mOrigin + ( distance + 1e-3 * smoke.mVoxelSize ) * ray.mDirection, 1.0 ) ).xyz + 0.5;
                uint3 brick = min( uint3( max( place, 0.0 ) * float3( smoke.mGrid.mBricks ) ), smoke.mGrid.mBricks - 1 );

                if ( GetSmokeBrickMaximum( smoke.mGrid, brick ) > 0.0 ) {
                    isEmpty = false;
                }
                else {
                    next = min( next, GetBrickExit( smoke, ray, distance, brick ) );
                }
            }

            if ( isEmpty ) {
                distance = max( next, distance + 0.01 * voxel );
                wasEmpty = true;
                continue;
            }

            // A ray's first step into smoke is a random part of one, so that steps don't show as shells.
            if ( wasEmpty ) {
                length *= max( noise, 0.05 );
                wasEmpty = false;
            }

            length = min( length, last - distance );
            float middle = distance + 0.5 * length;
            float3 position = ray.mOrigin + middle * ray.mDirection;
            float3 source = float3( 0.0 );
            float extinction = 0.0;

            for ( uint index = 0; index < count; ++index ) {
                SmokeOnRay smoke = smokes[index];

                if ( middle < smoke.mEntry || middle > smoke.mExit ) {
                    continue;
                }

                VolumeRecord medium = smoke.mMedium;
                float3 place = mul( medium.mWorldToLocal, float4( position, 1.0 ) ).xyz + 0.5;
                SmokeSample here = SampleSmoke( smoke.mGrid, place );
                float density = here.mDensity * medium.mAbsorptionDensity.w;

                if ( density <= 0.0 ) {
                    continue;
                }

                if ( sinceLight >= parameters.mLightInterval ) {
                    bool isShadowed = medium.mFlags.w != 0;
                    lamps = GetLampLight( camera, position, ray.mDirection, uv, medium.mScatteringPhase.w, isShadowed );
                    ambient = GetAmbientLight( camera.mAmbientLight, position, float3( 0.0 ), sky );
                    GetSmokeSun( camera, position, isShadowed, sun, toSun );
                    sinceLight = 0;
                }

                float perDensity = medium.mAbsorptionDensity.x + medium.mScatteringPhase.x;
                float2 depth = SampleSmokeShadow( smoke.mGrid, place ) * medium.mAbsorptionDensity.w * perDensity;
                float3 light = lamps + ambient * exp( -kAmbientExtinction * depth.y );
                float weight = 1.0;
                float reach = 1.0;
                float phase = medium.mScatteringPhase.w;

                for ( uint octave = 0; octave < kScatteringOctaves; ++octave ) {
                    light += sun * weight * exp( -reach * depth.x ) * VolumePhaseHG( dot( -ray.mDirection, toSun ), phase );
                    weight *= kOctaveLight;
                    reach *= kOctaveExtinction;
                    phase *= kOctavePhase;
                }

                source += density * ( medium.mScatteringPhase.xyz * light + GetSmokeEmission( medium, here.mHeat ) );
                extinction += density * perDensity;
            }

            if ( extinction > 0.0 ) {
                radiance += transmittance * source * GetSegmentIntegral( float3( extinction ), length );
                transmittance *= exp( -extinction * length );
                near = min( near, distance );
                far = distance + length;
            }

            distance += length;
            ++sinceLight;
        }

        if ( far > 0.0 ) {
            // The rest of nearly opaque smoke is as dark as it gets.
            transmittance = transmittance <= kOpaque ? 0.0 : transmittance;
            range = float2( near, far );

            if ( camera.mAir != 0 ) {
                AirFrame frame = LoadBufferValue<AirFrame>( camera.mAir, 0 );
                radiance *= GetAirWithoutSmoke( frame, camera, uv, 0.5 * ( near + far ) ).mTransmittance;
            }
        }
    }

    imageOutputs[parameters.mOutput][thread.xy] = float4( min( radiance, 60000.0 ), transmittance );
    imageOutputs[parameters.mRange][thread.xy] = float4( min( range, 60000.0 ), 0.0, 0.0 );
}
