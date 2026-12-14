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

// The local-light cache of a cloud, at a quarter of the field's resolution: radiance scattered
// towards the camera from up to eight point and spot lights ( lightning flashes among them ),
// through the clouds' optical depth and the lights' mesh and terrain shadows.

#include "base/PunctualLighting_Helpers.slang"
#include "base/TerrainSampling_Helpers.slang"
#include "Clouds_Common.slang"

static const uint kCloudLocalCacheDivisor = 4u;
static const float kCloudMaxLocalRadiance = 60000.0;// Keeps the half-float cache finite.
static const float kCloudMinimumLightDistance = 1e-5;
static const float kCloudMinimumSourceRadiusSquared = 0.01;
static const float kCloudLightWindowExponent = 4.0;

[shader( "compute" )]
[numthreads( kVolumeGroupSide, kVolumeGroupSide, kVolumeGroupSide )]
void main( uint3 voxel : SV_DispatchThreadID ) {
    CloudsFrameData frame = LoadFrame();
    uint3 size = frame.mFieldSize / kCloudLocalCacheDivisor;

    if ( any( voxel >= size ) ) {
        return;
    }

    CloudRecord cloud = LoadCloud( frame, parameters.mVolume );
    float3 local = ( float3( voxel ) + 0.5 ) / float3( size ) - 0.5;
    float3 position = mul( cloud.mLocalToWorld, float4( local, 1 ) ).xyz;
    float3 radiance = 0;

    if ( CloudDensity( frame, cloud, position, CloudField( frame, cloud, position ) ) > 0 ) {
        float3 view = normalize( position - frame.mCamera.xyz );

        for ( uint i = 0; i < frame.mLocalLightCount; ++i ) {
            CloudLocalLight light = LoadBufferValue<CloudLocalLight>( frame.mLocalLights, i * sizeof( CloudLocalLight ) );
            float3 delta = light.mPositionRange.xyz - position;
            float distance = length( delta );

            if ( distance >= light.mPositionRange.w || distance < kCloudMinimumLightDistance ) {
                continue;
            }

            // Inverse-square falloff, windowed by ( 1 - ( d / range )^4 )^2 so it reaches zero at
            // the range ( Karis, "Real Shading in Unreal Engine 4", SIGGRAPH 2013 ), and softened
            // within the source radius.
            float3 direction = delta / distance;
            float window = saturate( 1 - pow( distance / light.mPositionRange.w, kCloudLightWindowExponent ) );
            float attenuation = window * window / max( distance * distance, max( light.mParameters.y * light.mParameters.y, kCloudMinimumSourceRadiusSquared ) );

            if ( light.mControl.x == kCloudLightSpot ) {
                attenuation *= GetSpotConeAttenuation( dot( -direction, light.mDirectionOuter.xyz ), light.mParameters.x, light.mDirectionOuter.w );
            }

            if ( attenuation <= 0 ) {
                continue;
            }

            float3 transmittance = 1;

            if ( HasCloudFlag( cloud, kCloudReceivesShadows ) ) {
                bool castsMeshShadows = light.mControl.y != 0;
                float visible = castsMeshShadows ? CloudMeshVisibility( frame, light.mControl.z, position ) : 1;

                if ( castsMeshShadows ) {
                    visible *= TerrainSunVisibility( frame.mTerrainVertices, frame.mTerrainRecords, frame.mTerrainBounds, position, direction, distance );
                }

                if ( visible <= 0 ) {
                    continue;
                }

                transmittance = visible * exp( -CloudLocalOpticalDepth( frame, position, direction, distance ) );
            }

            radiance += light.mColorIntensity.rgb * light.mColorIntensity.w * attenuation * transmittance * CloudPhase( frame, cloud, dot( view, direction ), 1 );
        }
    }

    cloudVolumeOutputs[parameters.mOutput][voxel] = float4( min( radiance, kCloudMaxLocalRadiance ), 0 );
}
