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

// Write a cloud's voxel field: signed distance seed, detail type, density scale and profile,
// from its authored grid or from seeded formations. CloudsDistance_Comp then replaces the
// distance seed with exact distances. Cloudscapes have no field.

#include "Clouds_Common.slang"

// Trilinear read of the authored grid at uv in [ 0, 1 ]^3. Authored voxels hold profile, detail
// type and density; a legacy scalar grid holds density only, and its profile is the occupied support.
float3 CloudGridSample( CloudsFrameData frame, CloudRecord cloud, float3 uv ) {
    float3 p = clamp( uv * float3( cloud.mGridSize ) - 0.5, 0, float3( cloud.mGridSize - 1 ) );
    uint3 low = uint3( floor( p ) );
    uint3 high = min( low + 1, cloud.mGridSize - 1 );
    float3 fraction = frac( p );
    bool authored = HasCloudFlag( cloud, kCloudAuthoredVoxels );
    float3 value = 0;

    for ( uint z = 0; z < kLinearFilterSide; ++z ) {
        for ( uint y = 0; y < kLinearFilterSide; ++y ) {
            for ( uint x = 0; x < kLinearFilterSide; ++x ) {
                uint3 corner = uint3( x ? high.x : low.x, y ? high.y : low.y, z ? high.z : low.z );
                uint index = corner.x + cloud.mGridSize.x * ( corner.y + cloud.mGridSize.y * corner.z );
                float3 weight = lerp( 1 - fraction, fraction, float3( x, y, z ) );
                float3 voxel;

                if ( authored ) {
                    voxel = LoadBufferValue<float3>( frame.mModels, cloud.mGridOffset + index * sizeof( float3 ) );
                }
                else {
                    float density = LoadBufferValue<float>( frame.mModels, cloud.mGridOffset + index * sizeof( float ) );
                    voxel = float3( density > 0 ? 1 : 0, cloud.mDetailType, density );
                }

                value += voxel * weight.x * weight.y * weight.z;
            }
        }
    }

    return saturate( value );
}

// A sphere cloud is clipped just inside its box so the field ends before the box faces.
static const float kCloudSphereFormationRadius = 0.48;
static const float kCloudSphereRadius = 0.5;

// Formations vary their detail type with the shape noise, by up to 0.4 at full variation, and get
// wispier towards the top. Their density scale follows the detail type.
static const float kCloudTypeNoiseAmount = 0.4;
static const float kCloudTypeHeightFalloff = 0.2;
static const float2 kCloudFormationDensityScale = float2( 0.35, 0.75 );

[shader( "compute" )]
[numthreads( kVolumeGroupSide, kVolumeGroupSide, kVolumeGroupSide )]
void main( uint3 voxel : SV_DispatchThreadID ) {
    CloudsFrameData frame = LoadFrame();

    if ( any( voxel >= frame.mFieldSize ) ) {
        return;
    }

    CloudRecord cloud = LoadCloud( frame, parameters.mVolume );
    float3 p = ( float3( voxel ) + 0.5 ) / float3( frame.mFieldSize ) - 0.5;
    float distance = CloudBoxSdf( p );
    float detailType = cloud.mDetailType;
    float densityScale = 1;
    float profile = 1;

    if ( cloud.mModel == kCloudModelGrid && cloud.mGridOffset != 0 && all( cloud.mGridSize > 0 ) ) {
        float3 authored = CloudGridSample( frame, cloud, p + 0.5 );
        profile = authored.x;
        detailType = authored.y;
        densityScale = authored.z;
    }
    else if ( cloud.mModel == kCloudModelFormations ) {
        profile = CloudShearedFormationProfile( frame, cloud, p );

        if ( cloud.mShape == kCloudShapeSphere ) {
            distance = max( distance, length( p ) - kCloudSphereFormationRadius );
        }

        profile = distance < 0 ? profile : 0;

        float typeNoise = CloudShapeNoise( frame, CloudShapeNoisePosition( cloud, CloudMetres( cloud, p ) ) ).g;
        detailType = saturate( cloud.mDetailType + ( typeNoise - 0.5 ) * kCloudTypeNoiseAmount * cloud.mFormation.z - max( p.y, 0 ) * kCloudTypeHeightFalloff );
        densityScale = profile > 0 ? lerp( kCloudFormationDensityScale.x, kCloudFormationDensityScale.y, detailType ) : 0;
    }
    else if ( cloud.mShape == kCloudShapeSphere ) {
        distance = length( p ) - kCloudSphereRadius;
    }

    profile *= CloudPathMask( frame, cloud, p );

    cloudVolumeOutputs[parameters.mOutput][voxel] = float4( distance, detailType, densityScale, profile );
}
