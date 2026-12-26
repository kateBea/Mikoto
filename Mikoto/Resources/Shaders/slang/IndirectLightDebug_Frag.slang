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

// Where bounced light comes from: the light around each surface ( base/AmbientLight ), what the radiance cache
// holds there, or how it came to that.

#include "base/Base.slang"
#include "base/AmbientLight.slang"
#include "base/Camera_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "base/RadianceCache.slang"
#include "base/SurfaceGuides.slang"

struct Parameters {
    uint64_t mCamera;
    uint64_t mRadianceCache;// RadianceCacheFrame, or zero
    uint mDistances;
    uint mNormals;
    uint mMode;             // kDebug*
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) guides;

static const uint kDebugAmbientLight = 0;
static const uint kDebugCachedLight = 1;
static const uint kDebugCacheState = 2;

static const float3 kNothingColor = float3( 0.05 );
static const float3 kMissingColor = float3( 0.6, 0.05, 0.05 );
// What found the light of a voxel: the camera's own rays, their first bounce, or a later one.
static const float3 kRankColors[3] = { float3( 0.1, 0.7, 0.2 ), float3( 0.95, 0.8, 0.1 ), float3( 0.95, 0.45, 0.05 ) };
static const float kYoungestVoxel = 0.3;

float3 ShowLight( float3 light, float exposure ) {
    float3 exposed = light * exposure;
    return pow( exposed / ( exposed + 1.0 ), 1.0 / 2.2 );
}

[shader( "fragment" )]
float4 main( float2 uv : TEXCOORD0 ) : SV_Target0 {
    uint width;
    uint height;
    guides[parameters.mDistances].GetDimensions( width, height );
    int2 pixel = int2( min( uint2( uv * float2( width, height ) ), uint2( width, height ) - 1 ) );
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float4 viewPosition = LoadGuidePosition( guides[parameters.mDistances], pixel, camera );

    if ( viewPosition.w <= 0.0 ) {
        return float4( kNothingColor, 1.0 );
    }

    float3 position = CameraWorldFromView( camera, viewPosition.xyz );
    float3 normal = LoadGuideNormal( guides[parameters.mNormals], pixel );

    if ( parameters.mMode == kDebugAmbientLight ) {
        return float4( ShowLight( GetAmbientLight( camera.mAmbientLight, position, normal, float3( 0.0 ) ), camera.mExposure ), 1.0 );
    }

    if ( parameters.mRadianceCache == 0 ) {
        return float4( kNothingColor, 1.0 );
    }

    RadianceCacheFrame frame = LoadRadianceCacheFrame( parameters.mRadianceCache );
    float3 radiance;

    if ( !LookupRadianceCache( frame, position, normal, radiance ) ) {
        return float4( kMissingColor, 1.0 );
    }

    if ( parameters.mMode == kDebugCachedLight ) {
        return float4( ShowLight( radiance, camera.mExposure ), 1.0 );
    }

    HashGrid grid = GetRadianceCacheGrid( frame );
    uint slot = FindHashGridSlot( grid, GetHashGridKey( grid, position, normal ) );
    RadianceCacheState state = RadianceCacheState::Unpack( LoadRWBufferValue<RadianceCacheEntry>( frame.mEntries, slot * sizeof( RadianceCacheEntry ) ).mState );
    float age = float( state.mFrames ) / float( kRadianceCacheMaxFrames );
    return float4( kRankColors[min( state.mRank, 2u )] * lerp( kYoungestVoxel, 1.0, age ), 1.0 );
}
