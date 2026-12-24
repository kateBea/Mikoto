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

// Light arriving at a cloud sample: the sun through the clouds' optical depth with a phase
// function and approximate multiple scattering, ambient sky and ground light, and the cached
// local lights. Scene geometry shadows the sun and local lights through their shadow maps.

#pragma once

#include "Clouds_Density.slang"
#include "Clouds_Phase.slang"
#include "Atmosphere_Helpers.slang"
#include "ShadowMap_Helpers.slang"

// ---------------------------------------------------------------------------------------------
// Sun
// ---------------------------------------------------------------------------------------------

// Multiple scattering ( Wrenninge, Kulla and Lundqvist, "Oz: The Great and Volumetric",
// SIGGRAPH 2013 Talks ): orders i = 1..3 add
//
//   w_i exp( -a_i tau ) p( mu, g c_i ),   w_i = s 0.5^( i - 1 ),  a_i = 0.5^i,  c_i = 0.5^i
//
// for strength s. Facing the sun, a_i drops further inside dense cores so their interiors glow.
static const uint kCloudScatteringOrders = 3u;
static const float kCloudScatteringDecay = 0.5;
static const float kCloudInteriorGlowExtinction = 0.2;// a_i scale deep inside, facing the sun.
static const float kCloudInteriorDepth = 0.08;        // Depth, in metric units, where the interior starts.

float3 CloudSunIlluminance( CloudsFrameData frame, float3 position ) {
    if ( frame.mAtmosphereEnabled == 0 ) {
        return frame.mSunColor.rgb;
    }

    AtmosphereData atmosphere = LoadBufferValue<AtmosphereData>( frame.mAtmosphere, 0 );

    return AtmosSurfaceSun( atmosphere, position, cloudImages2D[frame.mAtmosphereTransmittance], cloudSamplers[frame.mAtmosphereSampler] );
}

float3 CloudIncidentSun( CloudsFrameData frame, CloudRecord cloud, float3 position, float cosTheta, float4 field, float3 opticalDepth ) {
    float3 scattered = exp( -opticalDepth ) * CloudPhase( frame, cloud, cosTheta, 1 );

    float profile = CloudUsesErosion( cloud ) ? saturate( field.w ) : 1;
    float edgeWeight = lerp( 1, profile, saturate( frame.mEdgeDarkening ) );
    float interior = HasCloudField( cloud ) ? saturate( -field.x / max( cloud.mDistanceScale * kCloudInteriorDepth, kCloudEpsilon ) ) : profile;
    float glow = saturate( cosTheta ) * saturate( frame.mInnerGlow );

    float weight = saturate( frame.mMultipleScattering );
    float attenuation = kCloudScatteringDecay;
    float anisotropy = 1;

    for ( uint order = 1; order <= kCloudScatteringOrders; ++order ) {
        anisotropy *= kCloudScatteringDecay;
        float extinctionScale = lerp( attenuation, attenuation * lerp( 1, kCloudInteriorGlowExtinction, interior ), glow );
        scattered += edgeWeight * weight * exp( -opticalDepth * extinctionScale ) * CloudPhase( frame, cloud, cosTheta, anisotropy );
        weight *= kCloudScatteringDecay;
        attenuation *= kCloudScatteringDecay;
    }

    return CloudSunIlluminance( frame, position ) * scattered;
}

// Optical depth towards the sun with a detailed prefix: the first two voxels are integrated at
// full resolution ( two midpoint samples ), then the light cache is read at the end of that prefix.
// The prefix replaces the cache's own prefix, so extinction is never counted twice.
static const uint kCloudSunPrefixSamples = 2u;
static const float kCloudSunPrefixVoxels = 2.0;
static const float kCloudMinimumStep = 0.001;

float3 CloudVoxelSize( CloudsFrameData frame, CloudRecord cloud ) {
    return cloud.mExtent.xyz / float3( frame.mFieldSize );
}

float4 CloudLightCache( CloudsFrameData frame, CloudRecord cloud, float3 position ) {
    float3 uv = saturate( CloudLocalPosition( cloud, position ) + 0.5 );

    return cloudVolumes[NonUniformResourceIndex( cloud.mLightTexture )].SampleLevel( cloudSamplers[frame.mClampSampler], uv, 0 );
}

float3 CloudDetailedSunOpticalDepth( CloudsFrameData frame, CloudRecord cloud, float3 position, float3 cached ) {
    float2 interval;

    if ( !CloudInterval( cloud, position, frame.mSunDirection.xyz, interval ) ) {
        return cached;
    }

    float3 voxel = CloudVoxelSize( frame, cloud );
    float voxelStep = max( min( voxel.x, min( voxel.y, voxel.z ) ), kCloudMinimumStep );

    // Keep the cache lookup inside its voxel-centre domain; near the boundary the cache already
    // holds the short remaining ray.
    float prefix = min( voxelStep * kCloudSunPrefixVoxels, max( interval.y - voxelStep, 0 ) );

    if ( prefix <= kCloudMinimumStep ) {
        return cached;
    }

    float spacing = prefix / kCloudSunPrefixSamples;
    float3 depth = 0;

    for ( uint i = 0; i < kCloudSunPrefixSamples; ++i ) {
        depth += CloudExtinction( frame, position + frame.mSunDirection.xyz * ( ( i + 0.5 ) * spacing ), true ) * spacing;
    }

    return depth + max( CloudLightCache( frame, cloud, position + frame.mSunDirection.xyz * prefix ).rgb, 0 );
}

// Cloudscapes have no light cache: march towards the sun with steps that grow geometrically, so
// a few samples reach the top of the layer ( a light-cone march, as in Horizon Zero Dawn ).
static const uint kCloudscapeSunSamples = 6u;
static const uint kCloudscapeSunDetailSamples = 2u;// Samples near the point keep detail, for crisp self-shadowing.
static const float kCloudscapeSunStepGrowth = 2.0;
static const float kCloudMaxOpticalDepth = 80.0;// exp( -80 ) is zero in half precision.

float3 CloudscapeSunOpticalDepth( CloudsFrameData frame, float3 position ) {
    float2 interval;
    float reach = frame.mMaxDistance;

    for ( uint index = 0; index < frame.mCloudCount; ++index ) {
        CloudRecord cloud = LoadCloud( frame, index );

        if ( !HasCloudField( cloud ) && CloudInterval( cloud, position, frame.mSunDirection.xyz, interval ) ) {
            reach = min( reach, interval.y );
        }
    }

    // Steps s, 2s, 4s ... sum to the reach: s = reach ( g - 1 ) / ( g^n - 1 ).
    float spacing = reach * ( kCloudscapeSunStepGrowth - 1 ) / ( pow( kCloudscapeSunStepGrowth, float( kCloudscapeSunSamples ) ) - 1 );
    float travelled = 0;
    float3 depth = 0;

    // The first samples keep full detail, so billows shadow each other; the rest, spread over
    // hundreds of metres, use the coarse profile.
    for ( uint i = 0; i < kCloudscapeSunSamples; ++i ) {
        float3 sample = position + frame.mSunDirection.xyz * ( travelled + spacing * 0.5 );
        depth += ( i < kCloudscapeSunDetailSamples ? CloudExtinction( frame, sample, true ) : CloudCoarseExtinction( frame, sample, true ) ) * spacing;
        travelled += spacing;
        spacing *= kCloudscapeSunStepGrowth;
    }

    return min( depth, kCloudMaxOpticalDepth );
}

// ---------------------------------------------------------------------------------------------
// Ambient
// ---------------------------------------------------------------------------------------------

// The legacy ambient: a constant sky colour, and below it the sky darkened to a brown ground.
static const float3 kCloudLegacyGroundTint = float3( 0.24, 0.22, 0.20 );
static const uint kCloudAmbientLegacy = 0u;
static const uint kCloudAmbientAtmosphere = 1u;

// Cloudscapes probe the sky optical depth with two samples above the point, over this reach.
// Ambient light inside a cloud has already scattered many times and reaches deeper than a
// straight ray would, so the probed depth is scaled down, like the higher scattering orders
// ( Wrenninge et al. 2013 ); at full depth cloud bases went black, at a quarter the clouds lost
// their shading.
static const float kCloudscapeAmbientReach = 200.0;
static const uint kCloudscapeAmbientSamples = 2u;
static const float kCloudscapeAmbientExtinction = 0.5;

// Ambient light at a height fraction h through the cloud, blending ground light below to sky
// light above as sqrt( h ) ( Hillaire 2016 uses a top and a bottom ambient term ), dimmed by
// the optical depth towards the sky and, inside dense profiles, by sqrt( 1 - profile ). The base
// darkness takes light from the lowest part of the cloud, where the sky above is hidden most:
// a cumulus reads as grey below and white above.
// The ambient intensity setting defaults to 0.25, which scaled the legacy constant colour. The
// atmosphere's light is physical, so the default maps to 1.
static const float kCloudDefaultAmbientIntensity = 0.25;
static const float kCloudBaseHeight = 0.35;// Height fraction the base darkness fades out over.
static const float kCloudDarkestBase = 0.2;// Light left at the very base at full darkness.

float3 CloudAmbient( CloudsFrameData frame, float h, float profile, float skyOpticalDepth ) {
    float3 sky = frame.mAmbientColor.rgb;
    float3 ground = sky * kCloudLegacyGroundTint;
    float intensity = frame.mAmbientColor.w;

    if ( frame.mAmbientModel == kCloudAmbientAtmosphere && frame.mAmbient != 0 ) {
        CloudAmbientLight ambient = LoadBufferValue<CloudAmbientLight>( frame.mAmbient, 0 );
        sky = ambient.mSky.rgb;
        ground = ambient.mGround.rgb;
        intensity /= kCloudDefaultAmbientIntensity;
    }

    float base = 1 - smoothstep( 0, kCloudBaseHeight, h );
    float3 light = lerp( ground, sky, sqrt( saturate( h ) ) ) * intensity;
    light *= lerp( 1, kCloudDarkestBase, base * saturate( frame.mBaseDarkness ) );

    return light * lerp( 1, sqrt( saturate( 1 - profile ) ), saturate( frame.mEdgeDarkening ) ) * exp( -max( skyOpticalDepth, 0 ) );
}

// ---------------------------------------------------------------------------------------------
// Local lights and scene shadows
// ---------------------------------------------------------------------------------------------

struct CloudLocalLight {
    float4 mPositionRange;
    float4 mDirectionOuter;
    float4 mColorIntensity;// Color, and luminous intensity in shader units ( LightInfo.mIntensity ).
    float4 mParameters;    // Inner cone cosine, source radius.
    uint4 mControl;    // Type ( 1 point, 2 spot ), casts mesh shadows, mesh-shadow record.
};

static const uint kCloudLightPoint = 1u;
static const uint kCloudLightSpot = 2u;
static const uint kCloudCubeFaces = 6u;

// Scene geometry between a light and a cloud point, from the light's map: the cube face for
// point lights, then the receiver depth ( NDC z, or distance over range for point lights )
// against a 3x3 neighbourhood, averaged.
float CloudMeshVisibility( CloudsFrameData frame, uint record, float3 position ) {
    if ( frame.mMeshShadows == 0 ) {
        return 1;
    }

    uint offset = record * sizeof( ShadowRecord );
    ShadowMetadata shadow = LoadBufferValue<ShadowMetadata>( frame.mMeshShadows, offset + ShadowMetadataOffset );

    if ( shadow.mFaceCount == 0 ) {
        return 1;
    }

    uint face = 0;

    if ( shadow.mLightType == int( kCloudLightPoint ) ) {
        float3 delta = position - shadow.mPositionRange.xyz;
        float3 a = abs( delta );
        face = a.x >= a.y && a.x >= a.z ? ( delta.x >= 0 ? 0 : 1 ) : a.y >= a.z ? ( delta.y >= 0 ? 2 : 3 ) : ( delta.z >= 0 ? 4 : 5 );
    }

    float4x4 matrix = LoadBufferValue<float4x4>( frame.mMeshShadows, offset + face * sizeof( float4x4 ) );
    float4 clip = mul( matrix, float4( position, 1 ) );

    if ( clip.w <= 0 ) {
        return 1;
    }

    float3 ndc = clip.xyz / clip.w;

    if ( any( abs( ndc.xy ) > 1 ) || ndc.z < 0 || ndc.z > 1 ) {
        return 1;
    }

    float receiver = shadow.mLightType == 0 ? ndc.z : length( position - shadow.mPositionRange.xyz ) / shadow.mPositionRange.w;
    uint texture = shadow.TextureID( face );
    uint width;
    uint height;
    cloudImages2D[NonUniformResourceIndex( texture )].GetDimensions( width, height );

    int2 pixel = int2( float2( ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5 ) * float2( width, height ) );
    float visible = 0;

    for ( int y = -1; y <= 1; ++y ) {
        for ( int x = -1; x <= 1; ++x ) {
            int2 tap = clamp( pixel + int2( x, y ), int2( 0 ), int2( width, height ) - 1 );
            float depth = cloudImages2D[NonUniformResourceIndex( texture )].Load( int3( tap, 0 ) ).r;
            visible += receiver - shadow.mBias.x <= depth ? 1.0 : 0.0;
        }
    }

    return visible / 9;
}

// Optical depth from a point towards a local light, tau = sum sigma_t rho dt, by midpoint
// quadrature over each casting cloud's interval clipped to the light: empty space between a lamp
// and a small cloud costs no samples. Stops once every channel passes 12 ( transmittance 6e-6 ).
static const uint2 kCloudLocalSampleRange = uint2( 4u, 32u );
static const float kCloudOpaqueOpticalDepth = 12.0;

float3 CloudLocalOpticalDepth( CloudsFrameData frame, float3 origin, float3 direction, float maximumDistance ) {
    float3 depth = 0;

    for ( uint index = 0; index < frame.mCloudCount; ++index ) {
        CloudRecord cloud = LoadCloud( frame, index );
        float2 interval;

        if ( !HasCloudFlag( cloud, kCloudCastsShadows ) || !CloudInterval( cloud, origin, direction, interval ) ) {
            continue;
        }

        float start = max( interval.x, 0 );
        float end = min( interval.y, maximumDistance );

        if ( end <= start ) {
            continue;
        }

        uint count = clamp( frame.mSunSteps, kCloudLocalSampleRange.x, kCloudLocalSampleRange.y );
        float spacing = ( end - start ) / count;

        for ( uint i = 0; i < count; ++i ) {
            float3 p = origin + direction * ( start + ( i + 0.5 ) * spacing );
            depth += CloudDensity( frame, cloud, p, CloudField( frame, cloud, p ) ) * cloud.mExtinction.rgb * spacing;
        }

        if ( all( depth > kCloudOpaqueOpticalDepth ) ) {
            break;
        }
    }

    return min( depth, kCloudMaxOpticalDepth );
}

// ---------------------------------------------------------------------------------------------
// All light at a sample
// ---------------------------------------------------------------------------------------------

// Incident light, with phase, at a camera-ray sample: the sun ( shadowed by scene geometry ),
// ambient light and the cached local lights. The march multiplies it by the scattering
// coefficient and integrates it over each segment.
float3 CloudReceiverLighting( CloudsFrameData frame, CloudRecord cloud, uint index, float3 position, float3 view, float4 field ) {
    bool receives = HasCloudFlag( cloud, kCloudReceivesShadows );
    float3 local = CloudLocalPosition( cloud, position );
    float profile = CloudUsesErosion( cloud ) ? saturate( field.w ) : 0;

    float3 sunDepth = 0;
    float skyDepth = 0;

    if ( HasCloudField( cloud ) ) {
        float4 cache = CloudLightCache( frame, cloud, position );
        sunDepth = receives ? CloudDetailedSunOpticalDepth( frame, cloud, position, max( cache.rgb, 0 ) ) : float3( 0 );
        skyDepth = cache.a;
    }
    else {
        sunDepth = receives ? CloudscapeSunOpticalDepth( frame, position ) : float3( 0 );
        float spacing = kCloudscapeAmbientReach / kCloudscapeAmbientSamples;

        for ( uint i = 0; i < kCloudscapeAmbientSamples; ++i ) {
            float3 above = position + float3( 0, ( i + 0.5 ) * spacing, 0 );
            skyDepth += dot( CloudCoarseExtinction( frame, above, false ), float3( 1.0 / 3.0 ) ) * spacing;
        }

        skyDepth *= kCloudscapeAmbientExtinction;
    }

    float visible = receives ? CloudMeshVisibility( frame, index, position ) : 1;
    float3 sun = CloudIncidentSun( frame, cloud, position, dot( view, frame.mSunDirection.xyz ), field, sunDepth ) * visible;
    float3 ambient = CloudAmbient( frame, CloudHeightFraction( local ), profile, skyDepth );

    float3 localLights = 0;

    if ( frame.mLocalLightCount > 0 ) {
        float3 uv = saturate( local + 0.5 );
        localLights = cloudVolumes[NonUniformResourceIndex( cloud.mLocalLightTexture )].SampleLevel( cloudSamplers[frame.mClampSampler], uv, 0 ).rgb;
    }

    return sun + ambient + localLights;
}

// The march step: the configured length, but at most half the finest voxel of any voxel cloud,
// so small formations do not vanish beside large volumes.
static const float kCloudStepPerVoxel = 0.5;

float CloudMinimumStep( CloudsFrameData frame ) {
    float step = max( frame.mStepLength, kCloudMinimumStep );

    for ( uint index = 0; index < frame.mCloudCount; ++index ) {
        CloudRecord cloud = LoadCloud( frame, index );

        if ( HasCloudField( cloud ) ) {
            float3 voxel = CloudVoxelSize( frame, cloud );
            step = min( step, max( min( voxel.x, min( voxel.y, voxel.z ) ) * kCloudStepPerVoxel, kCloudMinimumStep ) );
        }
    }

    return step;
}
