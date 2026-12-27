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


// How the shadow maps are doing at each pixel: how large their texels look, which maps this frame drew and which it kept,
// or the texture that all lamps share. Where a lamp is close its maps are shown, elsewhere the sun's.

#include "base/Camera_Helpers.slang"
#include "base/DepthSurface.slang"
#include "base/Memory_Helpers.slang"

struct Parameters {
    uint64_t mCamera;
    uint64_t mRecords;
    uint mRecordCount;
    uint mDepth;
    uint mAtlas;
    uint mMode;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;

#include "base/MediumLighting_Helpers.slang"

static const uint kModeTexels = 0;
static const uint kModeKept = 1;
static const uint kModeTiles = 2;

static const float3 kNothing = float3( 0.03 );
static const float3 kFine = float3( 0.10, 0.62, 0.25 );  // a pixel or less for each texel
static const float3 kMiddling = float3( 0.95, 0.75, 0.10 );
static const float3 kCoarse = float3( 0.88, 0.12, 0.08 );// four pixels or more
static const float3 kDrawn = float3( 0.90, 0.28, 0.10 );
static const float3 kKept = float3( 0.12, 0.42, 0.85 );

// Of its reach, where a lamp counts as close.
static const float kCloseShare = 0.6;

float3 ShowTiles( float2 uv ) {
    uint width;
    uint height;
    textures[parameters.mAtlas].GetDimensions( width, height );
    float depth = textures[parameters.mAtlas].Load( int3( min( uint2( uv * float2( width, height ) ), uint2( width, height ) - 1 ), 0 ) ).r;
    return depth >= 1.0 ? kNothing : float3( 1.0 - sqrt( depth ) * 0.9 );
}

[shader( "fragment" )]
float4 main( float2 uv : TEXCOORD0 ) : SV_Target0 {
    if ( parameters.mMode == kModeTiles ) {
        return float4( ShowTiles( uv ), 1.0 );
    }

    int2 size;
    textures[parameters.mDepth].GetDimensions( size.x, size.y );
    int2 pixel = min( int2( uv * float2( size ) ), size - 1 );
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    DepthSurface surface = LoadDepthSurface( textures[parameters.mDepth], pixel, size, camera );
    if ( surface.mIsSky ) {
        return float4( kNothing, 1.0 );
    }

    MediumShadowMaps maps;
    maps.mRecords = parameters.mRecords;
    int found = -1;
    uint face = 0;
    float closest = kCloseShare;
    ShadowMetadata record = ( ShadowMetadata )0;

    for ( uint index = 0; index < parameters.mRecordCount; ++index ) {
        ShadowMetadata other = maps.LoadRecord( index );
        if ( other.mFaceCount == 0 ) {
            continue;
        }

        if ( other.mLightType == LIGHT_TYPE_DIRECTIONAL ) {
            float blend;
            if ( found < 0 && surface.mDistance <= other.mCascadeSplits.w ) {
                found = int( index );
                face = SelectShadowCascade( other, surface.mDistance, blend );
                record = other;
            }
            continue;
        }

        float3 delta = surface.mWorld - other.mPositionRange.xyz;
        float share = length( delta ) / other.mPositionRange.w;
        uint side = other.mLightType == LIGHT_TYPE_SPOT ? 0 : PointShadowFace( delta );
        ShadowReceiver receiver;
        if ( share < closest && ProjectShadowReceiver( maps, index, other, side, surface.mWorld, surface.mNormal, 0.0, receiver ) ) {
            found = int( index );
            face = side;
            closest = share;
            record = other;
        }
    }

    ShadowMapPlace place;
    if ( found < 0 || !FindShadowMap( maps, record, face, place ) ) {
        return float4( kNothing, 1.0 );
    }

    float light = 0.55 + 0.45 * saturate( dot( surface.mNormal, normalize( camera.mViewPosition.xyz - surface.mWorld ) ) );
    if ( parameters.mMode == kModeKept ) {
        return float4( ( ( record.mFlags >> ( kShadowKeptShift + face ) ) & 1u ) != 0 ? kKept * light : kDrawn * light, 1.0 );
    }

    // One texel in meters where the surface is, then in pixels.
    float4x4 matrix = maps.LoadMatrix( uint( found ), face );
    float w = mul( matrix, float4( surface.mWorld, 1.0 ) ).w;
    float texel = 2.0 * w / ( float( place.mSize.x ) * length( matrix[0].xyz ) );
    float stops = log2( max( texel * GetPixelsPerMeter( camera, surface.mDistance ), 1e-3 ) );
    float3 color = stops < 1.0 ? lerp( kFine, kMiddling, saturate( stops ) ) : lerp( kMiddling, kCoarse, saturate( stops - 1.0 ) );
    return float4( color * light, 1.0 );
}
