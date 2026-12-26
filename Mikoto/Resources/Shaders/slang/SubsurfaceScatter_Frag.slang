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

// Spreads the diffuse light of skin and wax over the picture, as far as their material says ( base/SubsurfaceProfile ).
// One disc of samples around each pixel, placed by the channel that spreads farthest; every sample counts by its real
// distance, depth included, so light doesn't jump from a nose to the cheek behind it.

#include "base/Camera_Helpers.slang"
#include "base/Material_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "base/SubsurfaceProfile.slang"

struct Parameters {
    Pointer mMaterials;
    Pointer mCamera;
    uint mOriginal;
    uint mMetadata;
    uint mWidth;
    uint mHeight;
    uint mSamples;
    uint mFrame;// turns the disc, for pictures averaged over time
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D ) images;

static const float kGoldenAngle = 2.39996323;
static const float kSmallestSpread = 0.35;// pixels; below there is nothing to see

// Jimenez, "Next Generation Post Processing in Call of Duty: Advanced Warfare", 2014.
float GetGradientNoise( float2 pixel ) {
    return frac( 52.9829189 * frac( dot( pixel, float2( 0.06711056, 0.00583715 ) ) ) );
}

[shader( "fragment" )]
float4 main( float2 unusedUV : TEXCOORD0, float4 position : SV_Position ) : SV_Target0 {
    int2 pixel = int2( position.xy );
    float4 original = images[parameters.mOriginal].Load( int3( pixel, 0 ) );

    if ( original.a <= 0.0 ) {
        return float4( 0.0 );
    }

    MaterialParameters material = LoadMaterial( parameters.mMaterials, uint( original.a ) - 1 );
    MaterialVolume volume = LoadMaterialVolume( material );
    float3 rate = GetSubsurfaceRate( saturate( volume.mSubsurfaceColorWeight.rgb ), volume.mSubsurfaceRadius.xyz );
    float widest = min( rate.r, min( rate.g, rate.b ) );

    // Pixels per metre at this depth.
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float4 metadata = images[parameters.mMetadata].Load( int3( pixel, 0 ) );
    float scale = 0.5 * float( parameters.mHeight ) * abs( camera.mProjection[1][1] ) / ( camera.mProjection[3][3] != 0.0 ? 1.0 : max( metadata.x, 1e-4 ) );

    if ( 3.0 / widest * scale < kSmallestSpread ) {
        return float4( original.rgb, 0.0 );
    }

    float2 shifted = position.xy + 5.588238 * float( parameters.mFrame % 64u );
    float turn = 2.0 * kProfilePi * GetGradientNoise( shifted );
    float jitter = GetGradientNoise( shifted.yx + 17.0 );
    float3 sum = float3( 0.0 );
    float3 total = float3( 0.0 );

    for ( uint index = 0; index < parameters.mSamples; ++index ) {
        float radius = SampleSubsurfaceRadius( ( float( index ) + jitter ) / float( parameters.mSamples ) ) / widest;
        float angle = float( index ) * kGoldenAngle + turn;
        int2 place = clamp( int2( floor( position.xy + radius * scale * float2( cos( angle ), sin( angle ) ) ) ), int2( 0 ),
            int2( parameters.mWidth, parameters.mHeight ) - 1 );
        float4 other = images[parameters.mMetadata].Load( int3( place, 0 ) );
        float density = GetSubsurfaceProfile( float3( widest ), radius ).r;

        // Beside the surface light is taken as it is here, which keeps edges as bright as they are.
        bool isSame = other.a == metadata.a;
        float behind = isSame ? other.x - metadata.x : 0.0;
        float3 weight = GetSubsurfaceProfile( rate, sqrt( radius * radius + behind * behind ) ) / density;
        sum += weight * ( isSame ? images[parameters.mOriginal].Load( int3( place, 0 ) ).rgb : original.rgb );
        total += weight;
    }

    return float4( sum / max( total, 1e-6 ), 0.0 );
}
