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

// Where the drops and flakes around the camera are now, and what light they send to it. Nothing is simulated: a drop
// is a number, whose place in a box around the camera follows from the time. The box wraps, so it can move along.
//
// The number of drops in a cubic metre and their sizes come from the rain in millimetres per hour:
//
//   N( D ) = N0 e^( -L D ),   N0 = 8000 /m^3/mm,   L = 4.1 R^( -0.21 ) /mm
//
// Marshall and Palmer, "The Distribution of Raindrops with Size", 1948.
// Garg and Nayar, "Vision and Rain", IJCV 2007 ( a falling drop is a streak as long as it falls in an exposure ).

#include "Fog_Common.slang"
#include "base/Weather.slang"
#include "weather/Precipitation.slang"

struct Parameters {
    uint64_t mCamera;
    uint64_t mWeather;
    uint64_t mDrops;
    uint64_t mArguments;
    uint64_t mSplashes;
    uint mCapacity;
    uint mSplashCount;
    uint mDepth;
    uint mIrradiance;
    uint mSampler;
    float mAmbientScale;
    float mExposureTime;// seconds the shutter is open
    float mBox;         // metres along a side of the box
    uint mStage;
    uint mFrameIndex;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

static const uint kStageDrops = 0;
static const uint kStageSplashes = 1;
static const float kSnowDrift = 0.35;   // metres a flake sways to each side
static const float kWaterLight = 0.12;  // of the light on a drop, what goes to one direction

float3 Random3( uint index, uint seed ) {
    return float3( WeatherHash( int2( index, 17 ), seed ), WeatherHash( int2( index, 53 ), seed ), WeatherHash( int2( index, 91 ), seed ) );
}

// Lamps and the sky at a place, for something that scatters to all sides.
float3 GetDropLight( CameraInfo camera, float3 position, float3 toCamera, float3 sky ) {
    float3 viewPosition = mul( camera.mViewMatrix, float4( position, 1.0 ) ).xyz;
    float4 clip = mul( camera.mProjection, float4( viewPosition, 1.0 ) );
    float2 uv = saturate( float2( clip.x, -clip.y ) / max( clip.w, 1e-6 ) * 0.5 + 0.5 );
    LightIterator lights = GetLights( camera, viewPosition, float4( uv * camera.mScreenDimensions.xy, 0.0, 1.0 ) );
    LightInfo light;
    float3 sum = GetAmbientLight( camera.mAmbientLight, position, float3( 0.0 ), sky );

    while ( GetNextLight( lights, position, light ) ) {
        AirIlluminance incoming;

        if ( GetAirIlluminance( camera, light, position, incoming ) ) {
            // Drops bend light forward: against a lamp they shine most.
            float3 shadow = incoming.mIsSun ? CloudSurfaceShadow( camera.mClouds, position, incoming.mIncoming ) : float3( 1.0 );
            sum += incoming.mValue * shadow * VolumePhaseHG( dot( toCamera, incoming.mIncoming ), 0.6 );
        }
    }

    return sum;
}

void AddDrop( CameraInfo camera, FallingDrop drop, float3 middle, float3 sky ) {
    float3 toCamera = camera.mViewPosition.xyz - middle;
    float distance = length( toCamera );
    float4 clip = mul( camera.mProjection, float4( mul( camera.mViewMatrix, float4( middle, 1.0 ) ).xyz, 1.0 ) );
    float2 uv = float2( clip.x, -clip.y ) / max( clip.w, 1e-6 ) * 0.5 + 0.5;

    if ( clip.w <= 0.0 || any( uv < -0.1 ) || any( uv > 1.1 ) ) {
        return;
    }

    // Thinner than a pixel: a pixel wide, and as much fainter.
    float pixel = 2.0 * distance / ( abs( camera.mProjection[1][1] ) * camera.mScreenDimensions.y );
    float widened = max( drop.mTop.w, 0.6 * pixel );
    drop.mBottom.w *= drop.mTop.w / widened;
    drop.mTop.w = widened;

    if ( drop.mBottom.w < 0.002 ) {
        return;
    }

    AirLight air = GetAirLight( camera, saturate( uv ), middle );
    drop.mRadiance.rgb = ApplyAir( air, GetDropLight( camera, middle, toCamera / distance, sky ) );

    uint place = InterlockedAddBufferUint( parameters.mArguments, kDropArguments + sizeof( uint ), 1u );

    if ( place < parameters.mCapacity ) {
        StoreBufferValue<FallingDrop>( parameters.mDrops, place * sizeof( FallingDrop ), drop );
    }
    else {
        // Full: the count has to stay right for the draw.
        InterlockedAddBufferUint( parameters.mArguments, kDropArguments + sizeof( uint ), 0xffffffffu );
    }
}

void MakeDrop( uint index, CameraInfo camera, WeatherFrame weather, float3 sky ) {
    float3 random = Random3( index, 3u );
    float3 eye = camera.mViewPosition.xyz;
    float box = parameters.mBox;
    WeatherAt here = GetWeatherAt( weather, eye );
    float falling = here.mRain + here.mSnow;

    if ( falling <= 0.0 ) {
        return;
    }

    bool isFlake = WeatherHash( int2( index, 7 ), 29u ) < here.mSnow / falling;
    float kind = WeatherHash( int2( index, 13 ), 31u );
    float speed = isFlake ? lerp( 0.8, 1.6, kind ) : lerp( 5.5, 9.0, kind );

    // The wind carries all of them; how fast one falls by itself depends on its size.
    float3 velocity = float3( weather.mFall.x * weather.mFall.w, 0.0, weather.mFall.z * weather.mFall.w );
    velocity.y = -speed;
    float3 place = random * box + velocity * weather.mTime;

    if ( isFlake ) {
        float3 phase = 6.2831853 * Random3( index, 5u );
        place += kSnowDrift * float3( sin( phase.x + 1.1 * weather.mTime ), 0.0, cos( phase.y + 0.8 * weather.mTime ) );
    }

    // Into the box around the camera, a little ahead of it.
    float3 forward = -float3( camera.mViewMatrix[2][0], camera.mViewMatrix[2][1], camera.mViewMatrix[2][2] );
    float3 corner = eye + 0.3 * box * forward - 0.5 * box;
    place = corner + ( ( place - corner ) - box * floor( ( place - corner ) / box ) );

    // Fewer than fit: the rest isn't there. A flake is seen from farther, so fewer are enough.
    float wanted = isFlake ? 1.0 - exp( -0.35 * falling ) : 1.0 - exp( -0.06 * falling );

    if ( WeatherHash( int2( index, 41 ), 37u ) > wanted ) {
        return;
    }

    float distance = length( place - eye );
    float edge = saturate( ( 0.5 * box - length( place - corner - 0.5 * box ) ) / ( 0.1 * box ) ) * smoothstep( 0.25, 0.8, distance );

    if ( edge <= 0.0 || GetShelter( weather, place, float3( 0.0 ) ) <= 0.5 ) {
        return;
    }

    FallingDrop drop;

    if ( isFlake ) {
        float size = lerp( 0.004, 0.011, kind * kind );
        drop.mTop = float4( place, size );
        drop.mBottom = float4( place, 0.85 * edge );
        drop.mRadiance.w = 1.0;
    }
    else {
        // The mean drop grows with the rain. A streak is as long as it falls while the shutter is open.
        float size = 0.001 * lerp( 0.6, 1.6, kind ) * pow( max( falling, 0.1 ), 0.21 ) * 0.5;
        float3 half = 0.5 * velocity * parameters.mExposureTime;
        drop.mTop = float4( place - half, size );
        drop.mBottom = float4( place + half, 0.35 * edge );
        drop.mRadiance.w = 0.0;
    }

    AddDrop( camera, drop, place, sky );
}

// A splash stays where its drop hit until it is over. New ones find a place through a random pixel, so everything in
// the picture gets them: ground, roofs, cars, shoulders.
void MakeSplash( uint index, CameraInfo camera, WeatherFrame weather, float3 sky ) {
    Splash splash = LoadRWBufferValue<Splash>( parameters.mSplashes, index * sizeof( Splash ) );
    float age = weather.mTime - splash.mPosition.w;
    float wait = kSplashSeconds + 0.25 * WeatherHash( int2( index, 3 ), 43u );

    if ( age < 0.0 || age > wait ) {
        uint seed = parameters.mFrameIndex * 2654435761u;
        float2 uv = float2( WeatherHash( int2( index, 19 ), seed ), WeatherHash( int2( index, 23 ), seed + 1u ) );
        uint width;
        uint height;
        textures[parameters.mDepth].GetDimensions( width, height );
        int2 pixel = int2( uv * float2( width, height ) );
        float depth = textures[parameters.mDepth].Load( int3( pixel, 0 ) ).r;
        float right = textures[parameters.mDepth].Load( int3( min( pixel.x + 1, int( width ) - 1 ), pixel.y, 0 ) ).r;
        float down = textures[parameters.mDepth].Load( int3( pixel.x, min( pixel.y + 1, int( height ) - 1 ), 0 ) ).r;
        splash.mPosition = float4( 0.0, 0.0, 0.0, weather.mTime );
        splash.mNormal = float4( 0.0 );

        if ( depth < 1.0 && right < 1.0 && down < 1.0 ) {
            float2 size = float2( width, height );
            float3 points[3];

            for ( uint corner = 0; corner < 3; ++corner ) {
                float2 place = ( float2( pixel + int2( corner == 1 ? 1 : 0, corner == 2 ? 1 : 0 ) ) + 0.5 ) / size;
                float4 world = mul( camera.mInverseViewProjection, float4( place.x * 2.0 - 1.0, 1.0 - place.y * 2.0, corner == 0 ? depth : ( corner == 1 ? right : down ), 1.0 ) );
                points[corner] = world.xyz / world.w;
            }

            float3 position = points[0];
            float3 normal = normalize( cross( points[2] - position, points[1] - position ) );
            normal = dot( normal, camera.mViewPosition.xyz - position ) < 0.0 ? -normal : normal;
            WeatherAt there = GetWeatherAt( weather, position );
            float distance = length( position - camera.mViewPosition.xyz );

            // Pixels crowd on what is near; splashes should not.
            float share = saturate( distance * distance / 60.0 ) * saturate( 1.2 - distance / 25.0 ) * saturate( dot( normal, -weather.mFall.xyz ) );

            if ( WeatherHash( int2( index, 29 ), seed + 2u ) < share * ( 1.0 - exp( -0.2 * there.mRain ) ) &&
                 GetShelter( weather, position, normal ) > 0.5 && there.mSnowDepth < 0.01 ) {
                splash.mPosition.xyz = position;
                splash.mNormal = float4( normal, 1.0 );
            }
        }

        StoreBufferValue<Splash>( parameters.mSplashes, index * sizeof( Splash ), splash );
        age = 0.0;
    }

    if ( splash.mNormal.w == 0.0 || age > kSplashSeconds ) {
        return;
    }

    float life = age / kSplashSeconds;
    float size = 0.012 + 0.03 * life;
    FallingDrop drop;
    drop.mTop = float4( splash.mPosition.xyz + splash.mNormal.xyz * ( 0.6 * size ), size );
    drop.mBottom = float4( drop.mTop.xyz, 0.5 * ( 1.0 - life ) );
    drop.mRadiance.w = 2.0 + 0.999 * life;
    AddDrop( camera, drop, drop.mTop.xyz, sky );
}

[shader( "compute" )]
[numthreads( 64, 1, 1 )]
void main( uint thread : SV_DispatchThreadID ) {
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    WeatherFrame weather = LoadBufferValue<WeatherFrame>( parameters.mWeather, 0 );
    float3 sky = parameters.mAmbientScale > 0.0 ? parameters.mAmbientScale * GetSkyMean( parameters.mIrradiance, parameters.mSampler ) : float3( 0.0 );

    if ( parameters.mStage == kStageSplashes ) {
        if ( thread < parameters.mSplashCount ) {
            MakeSplash( thread, camera, weather, sky );
        }
    }
    else {
        MakeDrop( thread, camera, weather, sky );
    }
}
