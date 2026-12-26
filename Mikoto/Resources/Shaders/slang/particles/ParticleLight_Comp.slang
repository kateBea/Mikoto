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

// The light on smoke billboards that hold it baked from six sides, once per particle instead of once per pixel.
//
//   E_axis = sum( E_light max( l . axis, 0 )^2 )
//
// The squares of a direction's three parts add up to one, so no light is lost between two axes.

#include "Fog_Common.slang"
#include "particles/Particle.slang"

struct Parameters {
    uint64_t mRecords;
    uint64_t mSprites;
    uint64_t mArguments;
    uint64_t mLights;
    uint64_t mCamera;
    uint64_t mShadows;
    uint mShadowCount;
    uint mIrradiance;
    uint mSampler;
    float mAmbientScale;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

static const float kNearlyVertical = 0.99;
static const float kSlowest = 0.0001;

// Right, up and away from the camera, as the billboard is turned ( Particle_Vert ).
float3x3 GetBillboardAxes( CameraInfo camera, ParticleRenderData particle, ParticleSpriteRecord sprite ) {
    float3 position = particle.mPositionSize.xyz;
    float3 right = float3( camera.mViewMatrix[0][0], camera.mViewMatrix[0][1], camera.mViewMatrix[0][2] );
    float3 up = float3( camera.mViewMatrix[1][0], camera.mViewMatrix[1][1], camera.mViewMatrix[1][2] );
    float rotation = particle.mVelocityRotation.w;

    if ( sprite.mOptions.x == kParticleFacingVelocity ) {
        float speed = length( particle.mVelocityRotation.xyz );
        up = speed > kSlowest ? particle.mVelocityRotation.xyz / speed : float3( 0.0, 1.0, 0.0 );
        right = cross( up, normalize( camera.mViewPosition.xyz - position ) );
        right = length( right ) > kSlowest ? normalize( right ) : float3( 1.0, 0.0, 0.0 );
        rotation = 0.0;
    }
    else if ( sprite.mOptions.x == kParticleFacingFixedAxis ) {
        float3 axis = sprite.mAxisAspect.xyz;
        right = normalize( cross( abs( axis.y ) < kNearlyVertical ? float3( 0.0, 1.0, 0.0 ) : float3( 1.0, 0.0, 0.0 ), axis ) );
        up = cross( axis, right );
    }

    float s;
    float c;
    sincos( rotation, s, c );
    float3 turnedRight = c * right + s * up;
    float3 turnedUp = c * up - s * right;
    return float3x3( turnedRight, turnedUp, cross( turnedUp, turnedRight ) );
}

void AddLight( inout ParticleLight sum, float3 local, float3 illuminance ) {
    float3 squared = local * local;
    float3 toPositive = select( local > 0.0, squared, float3( 0.0 ) );
    float3 toNegative = squared - toPositive;
    sum.mRight.rgb += illuminance * toPositive.x;
    sum.mTop.rgb += illuminance * toPositive.y;
    sum.mBack.rgb += illuminance * toPositive.z;
    sum.mLeft.rgb += illuminance * toNegative.x;
    sum.mBottom.rgb += illuminance * toNegative.y;
    sum.mFront.rgb += illuminance * toNegative.z;
}

// The sky or bounced light from one side, already divided by pi.
float4 GetAmbientFrom( CameraInfo camera, float3 position, float3 side ) {
    float3 sky = parameters.mAmbientScale * cubemaps[parameters.mIrradiance].SampleLevel( samplers[parameters.mSampler], side, 0.0 ).rgb;
    return float4( GetAmbientLight( camera.mAmbientLight, position, side, sky ), 0.0 );
}

[shader( "compute" )]
[numthreads( 64, 1, 1 )]
void main( uint thread : SV_DispatchThreadID ) {
    if ( thread >= LoadBufferValue<uint>( parameters.mArguments, kParticleRecordCount ) ) {
        return;
    }

    ParticleRenderData particle = LoadBufferValue<ParticleRenderData>( parameters.mRecords, thread * sizeof( ParticleRenderData ) );
    ParticleSpriteRecord sprite = LoadBufferValue<ParticleSpriteRecord>( parameters.mSprites, particle.mData.y * sizeof( ParticleSpriteRecord ) );

    if ( sprite.mSixWay.x == 0.0 ) {
        return;
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float3 position = particle.mPositionSize.xyz;
    float3x3 axes = GetBillboardAxes( camera, particle, sprite );
    ParticleLight sum = ( ParticleLight )0;

    // Outside of the picture the light grid ends: the nearest cell inside stands for it.
    float3 viewPosition = mul( camera.mViewMatrix, float4( position, 1.0 ) ).xyz;
    float4 clip = mul( camera.mProjection, float4( viewPosition, 1.0 ) );
    float2 uv = saturate( float2( clip.x, -clip.y ) / max( clip.w, 1e-6 ) * 0.5 + 0.5 );
    LightIterator lights = GetLights( camera, viewPosition, float4( uv * camera.mScreenDimensions.xy, 0.0, 1.0 ) );
    LightInfo light;

    while ( GetNextLight( lights, position, light ) ) {
        AirIlluminance incoming;

        if ( !GetAirIlluminance( camera, light, position, incoming ) ) {
            continue;
        }

        float3 illuminance = incoming.mValue * MediumGeometryVisibility( light, position, camera, parameters.mShadows, parameters.mShadowCount );
        illuminance *= incoming.mIsSun ? GetSunTransmittance( camera, position, incoming.mIncoming )
                                       : GetFogTransmittance( camera, position, incoming.mIncoming, incoming.mDistance, false );
        AddLight( sum, mul( axes, incoming.mIncoming ), illuminance / 3.14159265359 );
    }

    sum.mRight += GetAmbientFrom( camera, position, axes[0] );
    sum.mTop += GetAmbientFrom( camera, position, axes[1] );
    sum.mBack += GetAmbientFrom( camera, position, axes[2] );
    sum.mLeft += GetAmbientFrom( camera, position, -axes[0] );
    sum.mBottom += GetAmbientFrom( camera, position, -axes[1] );
    sum.mFront += GetAmbientFrom( camera, position, -axes[2] );
    StoreBufferValue<ParticleLight>( parameters.mLights, thread * sizeof( ParticleLight ), sum );
}
