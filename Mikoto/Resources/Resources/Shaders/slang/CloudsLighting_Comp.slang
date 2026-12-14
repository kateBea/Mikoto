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

// The light cache of a voxel cloud, at half the field's resolution: rgb optical depth towards
// the sun through every cloud that casts shadows, and a optical depth straight up through every
// cloud, for ambient light. The march reads it instead of tracing towards the light per sample.
// Cumulus and Frostnova cache their light the same way:
// https://github.com/rubenaryo/Cumulus
// https://github.com/YueZhang1027/CIS5650-Final-Project-Frostnova

#include "base/TerrainSampling_Helpers.slang"
#include "Clouds_Common.slang"

static const uint kCloudLightCacheDivisor = 2u;

// Without a reset the cache refreshes a quarter of its z slices per frame.
static const uint kCloudLightCacheSlices = 4u;

// Terrain between a voxel and the sun blocks it completely.
static const float kCloudTerrainOpticalDepth = kCloudMaxOpticalDepth;

static const float3 kCloudAverageChannels = float3( 1.0 / 3.0 );

[shader( "compute" )]
[numthreads( kVolumeGroupSide, kVolumeGroupSide, kVolumeGroupSide )]
void main( uint3 voxel : SV_DispatchThreadID ) {
    CloudsFrameData frame = LoadFrame();
    uint3 size = frame.mFieldSize / kCloudLightCacheDivisor;

    if ( any( voxel >= size ) ) {
        return;
    }

    if ( frame.mResetLighting == 0 && voxel.z % kCloudLightCacheSlices != frame.mFrameIndex % kCloudLightCacheSlices ) {
        return;
    }

    CloudRecord cloud = LoadCloud( frame, parameters.mVolume );
    float3 position = mul( cloud.mLocalToWorld, float4( ( float3( voxel ) + 0.5 ) / float3( size ) - 0.5, 1 ) ).xyz;
    float3 sunDepth = CloudLocalOpticalDepth( frame, position, frame.mSunDirection.xyz, frame.mMaxDistance );

    // Ambient light comes from the whole sky: every cloud dims it, casting shadows or not.
    float skyDepth = 0;

    for ( uint index = 0; index < frame.mCloudCount; ++index ) {
        CloudRecord occluder = LoadCloud( frame, index );
        float2 interval;

        if ( !CloudInterval( occluder, position, float3( 0, 1, 0 ), interval ) ) {
            continue;
        }

        float begin = max( interval.x, 0 );
        float end = max( min( interval.y, frame.mMaxDistance ), begin );
        float spacing = ( end - begin ) / max( frame.mSunSteps, 1u );

        for ( uint i = 0; i < frame.mSunSteps; ++i ) {
            float3 sample = position + float3( 0, begin + ( i + 0.5 ) * spacing, 0 );
            skyDepth += CloudDensity( frame, occluder, sample, CloudField( frame, occluder, sample ) ) * dot( occluder.mExtinction.rgb, kCloudAverageChannels ) * spacing;
        }
    }

    if ( HasCloudFlag( cloud, kCloudReceivesShadows ) ) {
        float visible = TerrainSunVisibility( frame.mTerrainVertices, frame.mTerrainRecords, frame.mTerrainBounds, position, frame.mSunDirection.xyz );
        sunDepth += ( 1 - visible ) * kCloudTerrainOpticalDepth;
    }

    cloudVolumeOutputs[parameters.mOutput][voxel] = float4( min( sunDepth, kCloudMaxOpticalDepth ), min( skyDepth, kCloudMaxOpticalDepth ) );
}
