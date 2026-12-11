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

// Combine cached and detailed cloud illumination for the render march. Step-size selection
// respects the cloud voxel scale while light evaluation accounts for sun and local sources.

#pragma once

#include "CloudLighting_Helpers.slang"

// Cached sun/sky integrals and an SDF-guided view march follow the shared
// structure of Cumulus and Frostnova. Transport remains scene-linear and RGB.
// https://github.com/rubenaryo/Cumulus
// https://github.com/YueZhang1027/CIS5650-Final-Project-Frostnova

// Three approximate higher scattering orders decay geometrically; two detailed prefix samples
// replace the cached sun prefix.
static const uint kCloudMultipleScatteringOrders = 3;
static const uint kCloudSunDetailSamples = 2;
static const float kCloudSunDetailWeight = .5;
static const float kCloudMultipleScatteringDecay = .5;

// In-scattered sunlight at a cloud sample, for sun optical depth tau and view/sun cosine mu:
//
//   L = E_sun ( exp( -tau ) p_0( mu ) + sum_{i=1..3} w_i exp( -a_i tau ) HG( mu, g / 2^i ) )
//
//   p_0      = 0.85 HG( mu, g ) + 0.15 HG( mu, -0.2 )     forward lobe plus a little back-scatter
//   w_i      = strength * 0.5^( i - 1 ) * density weight   higher orders contribute less
//   a_i      = 0.5^i                                       and see less extinction ( Wrenninge's
//                                                          multiple-scattering approximation )
//
// Facing the sun, a_i drops further inside dense cores so their interior glows. E_sun is the
// atmosphere-transmitted sun when the atmosphere is enabled.
float3 CloudIncidentSun( CloudsFrameData frame, CloudRecord cloud, float3 position,
    float cosTheta, float4 field, float3 opticalDepth ) {
    float3 sunRadiance = frame.mSunColor.rgb;
    if ( frame.mFiltering.z != 0 ) {
        AtmosphereData atmosphere = LoadBufferValue<AtmosphereData>( frame.mAtmosphere, 0 );
        sunRadiance = AtmosSurfaceSun( atmosphere, position, cloudWeatherMaps[frame.mAtmosphereTextures.x], cloudSamplers[frame.mAtmosphereTextures.w] );
    }

    float g = cloud.mScatteringPhase.w;
    float henyeyGreensteinPhase = .85 * CloudHenyeyGreenstein( cosTheta, g ) + .15 * CloudHenyeyGreenstein( cosTheta, -.2 );
    float3 beerLambertTransmittance = exp( -opticalDepth );
    float3 scatteredSunlight = beerLambertTransmittance * henyeyGreensteinPhase;

    float scatteringOrderWeight = saturate( frame.mMarch.w );
    float scatteringOrderAttenuation = .5;
    float cloudProfile = cloud.mFlags.y >= 2 ? saturate( field.a ) : 1;
    float densityScatteringWeight = lerp( 1, cloudProfile, saturate( frame.mDetail.x ) );

    // Approximate successive scattering orders with weaker extinction and a less directional
    // phase lobe. These low-order terms fill dense cloud interiors without tracing secondary
    // camera paths.
    for ( uint order = 1; order <= kCloudMultipleScatteringOrders; ++order ) {
        g *= .5;
        float towardSun = saturate( cosTheta );
        float interior = saturate( -field.r / max( cloud.mShape.z * .08, .001 ) );
        float multipleScatteringExtinctionScale = lerp( scatteringOrderAttenuation, scatteringOrderAttenuation * lerp( 1, .2, interior ), towardSun * saturate( frame.mDetail.y ) );
        float3 multipleScatteringTransmittance = exp( -opticalDepth * multipleScatteringExtinctionScale );
        float henyeyGreensteinOrderPhase = CloudHenyeyGreenstein( cosTheta, g );
        scatteredSunlight += densityScatteringWeight * scatteringOrderWeight * multipleScatteringTransmittance * henyeyGreensteinOrderPhase;
        scatteringOrderWeight *= kCloudMultipleScatteringDecay;
        scatteringOrderAttenuation *= kCloudMultipleScatteringDecay;
    }

    return sunRadiance * scatteredSunlight;
}

// Sun optical depth with a detailed prefix: integrate the first two voxels towards the sun at
// full resolution (two midpoint samples), then add the cached optical depth looked up at the
// end of that prefix. This refines the low-frequency cache near density structure.
float3 CloudDetailedSunOpticalDepth( CloudsFrameData frame, CloudRecord cloud, float3 position, float3 cached ) {
    float2 interval;
    if ( !CloudInterval( cloud, position, frame.mSunDirection.xyz, interval ) ) {
        return cached;
    }

    float3 extent = CloudMaterialPosition( cloud, float3( 1 ) );
    float3 voxel = extent / float3( frame.mResolution.xyz );
    float step = max( min( voxel.x, min( voxel.y, voxel.z ) ), .001 );
    // Keep the lookup within the cache's voxel-centre domain. Near a boundary
    // the unshifted cache already contains the short remaining ray.
    float length = min( step * 2, max( interval.y - step, 0 ) );
    if ( length <= .001 ) {
        return cached;
    }

    float3 depth = 0;
    for ( uint i = 0; i < kCloudSunDetailSamples; ++i ) {
        float3 sample = position + frame.mSunDirection.xyz * ( ( i + .5 ) * length * kCloudSunDetailWeight );
        depth += CloudExtinction( frame, sample, true ) * length * kCloudSunDetailWeight;
    }

    // The detailed prefix replaces the cached prefix; never add it at the same
    // point, which would double-count extinction and darken cloud edges.
    float3 tail = position + frame.mSunDirection.xyz * length;
    float3 uv = mul( cloud.mWorldToLocal, float4( tail, 1 ) ).xyz + .5;
    float3 cachedTail = cloudVolumes[NonUniformResourceIndex( cloud.mTextures.y )].SampleLevel( cloudSamplers[frame.mResources.y], uv, 0 ).rgb;

    return depth + max( cachedTail, 0.0 );
}

// Incident light with phase response at a camera-ray sample: direct sun ( shadowed by scene
// geometry ), ambient and the cached local-light volume. The ambient term blends a darkened
// ground colour to the sky colour by sqrt( height ), attenuated by the cached ambient optical
// depth exp( -tau_ambient ) and, for profiled clouds, by sqrt( 1 - profile ). The camera
// integrator multiplies the result by scattering density and segment transmission.
float3 CloudReceiverLighting( CloudsFrameData frame, CloudRecord cloud, uint index,
    float3 position, float3 view, float4 field ) {
    float3 uv = saturate( mul( cloud.mWorldToLocal, float4( position, 1 ) ).xyz + .5 );
    float4 cache = cloudVolumes[NonUniformResourceIndex( cloud.mTextures.y )].SampleLevel( cloudSamplers[frame.mResources.y], uv, 0 );

    bool receive = ( cloud.mFlags.w & 2u ) != 0;
    float3 opticalDepth = receive ? CloudDetailedSunOpticalDepth( frame, cloud, position, max( cache.rgb, 0.0 ) ) : float3( 0 );
    float visible = receive ? CloudMeshVisibility( frame, index, position ) : 1;
    float3 direct = CloudIncidentSun( frame, cloud, position, dot( view, frame.mSunDirection.xyz ), field, opticalDepth ) * visible;

    float profile = cloud.mFlags.y >= 2 ? saturate( field.a ) : 0;
    float height = uv.y;
    float3 sky = frame.mAmbientColor.rgb;
    float3 ground = sky * float3( .24, .22, .20 );
    float3 ambient = lerp( ground, sky, sqrt( saturate( height ) ) ) * frame.mAmbientColor.w;
    float ambientBeerLambertTransmittance = exp( -max( cache.a, 0.0 ) );
    ambient *= lerp( 1, sqrt( saturate( 1 - profile ) ), saturate( frame.mDetail.x ) ) * ambientBeerLambertTransmittance;

    float3 local = 0;
    if ( frame.mLightingControl.x > 0 ) {
        uint localTexture = frame.mLocalTextures[index / 4][index % 4];
        local = cloudVolumes[NonUniformResourceIndex( localTexture )].SampleLevel( cloudSamplers[frame.mResources.y], uv, 0 ).rgb;
    }

    return direct + ambient + local;
}

// Smallest march step across active clouds: the configured step, but never more than half the
// finest voxel of any cloud. Small/thin formations should not disappear when larger volumes
// are present.
float CloudMinimumVoxelStep( CloudsFrameData frame ) {
    float step = max( frame.mMarch.x, .001 );

    for ( uint index = 0; index < frame.mControl.x; ++index ) {
        CloudRecord cloud = LoadCloud( frame, index );
        float3 extent = CloudMaterialPosition( cloud, float3( 1 ) );
        float3 voxel = extent / frame.mResolution.xyz;
        step = min( step, max( min( voxel.x, min( voxel.y, voxel.z ) ) * .5, .001 ) );
    }

    return step;
}
