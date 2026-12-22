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

// Cloud density at a point: the coarse profile from the voxel field ( formations, authored grids )
// or from the weather map ( cloudscapes ), eroded by detail noise, scaled by the material graph
// and carved by interaction volumes.
//
// Up-rez and erosion: Schneider, "Nubis Cubed", SIGGRAPH 2023 Advances, slides 101-122.
// Cloudscape profile: Schneider, "The Real-Time Volumetric Cloudscapes of Horizon Zero Dawn",
// SIGGRAPH 2015 Advances ( weather map, height gradients per cloud type, coverage remap ).

#pragma once

#include "Clouds_Types.slang"
#include "Clouds_Formation.slang"

// Packed skip distances: four conservative 8-bit bounds per uint, written by CloudsDistance_Comp.
static const uint kCloudDistanceLineCapacity = 256u;// The largest field side one group transforms.
static const uint kCloudDistanceChannelCount = 2u;  // Distance to occupied and to empty voxels.
static const uint kCloudDistancePackAxis = 3u;      // The pass after the three axes packs the result.
static const uint kCloudDistancePackedVoxels = 4u;
static const uint kCloudDistanceBitsPerVoxel = 8u;
static const uint kCloudDistanceMaxCode = 255u;
static const uint kCloudDistanceLineDispatchWidth = 16384u;
static const uint kCloudDistancePackDispatchWidth = 4194304u;

MKT_DECLARE_SAMPLERS cloudGraphSamplers;

// The material graph sees the cloud's top face: uv is local xz, the normal points up.
MaterialGraphResult GetCloudGraph( CloudRecord cloud, float3 position, float density, uint outputs ) {
    float3 local = CloudLocalPosition( cloud, position ) + 0.5;
    MaterialGraphInputs input = GetMaterialGraphInputs( local.xz, position, float3( 0, 1, 0 ), float4( 1 ) );
    input.mDensity = density;

    return EvaluateMaterialGraph( cloud.mGraph, input, cloudGraphSamplers[cloud.mGraphSampler.x], outputs );
}

// Scattering coefficient tinted by the colour gradient and the graph's colour.
float3 GetCloudScattering( CloudRecord cloud, float3 position, float density ) {
    float3 scattering = cloud.mScattering.rgb;

    if ( cloud.mColorGradient.mOptions.x != 0 ) {
        float coordinate = GetColorGradientCoordinate( cloud.mColorGradient, 0.0, position, 0.0, density, 0.0, 0.0 );
        float3 tint = saturate( EvaluateColorGradient( cloud.mColorGradient, coordinate ).rgb );
        scattering *= lerp( float3( 1 ), tint, cloud.mColorGradient.mRange.z );
    }

    MaterialGraphResult graph = GetCloudGraph( cloud, position, density, GraphColor );

    if ( ( graph.mMask & GraphColor ) != 0 ) {
        scattering *= saturate( graph.mColorOpacity.rgb );
    }

    return scattering;
}

float4 CloudDetailNoise( CloudsFrameData frame, float3 uv, float lod ) {
    // One 3D mip chain: the sampler filters within and between levels.
    return cloudVolumes[frame.mDetailNoise].SampleLevel( cloudSamplers[frame.mRepeatSampler], uv, clamp( lod, 0, float( frame.mNoiseMips - 1 ) ) );
}

float4 CloudShapeNoise( CloudsFrameData frame, float3 uv ) {
    return cloudVolumes[frame.mShapeNoise].SampleLevel( cloudSamplers[frame.mRepeatSampler], uv, 0 );
}

// The seed shifts each cloud's noise and weather by up to 4096 * 0.0137 ~ 56 texture tiles, so
// clouds sharing a material do not look alike.
static const uint kCloudSeedOffsetPeriod = 4096u;
static const float kCloudSeedOffsetScale = 0.0137;
static const float kCloudSeedOffsetSkew = 0.713;

float CloudSeedOffset( CloudRecord cloud ) {
    return float( cloud.mSeed % kCloudSeedOffsetPeriod ) * kCloudSeedOffsetScale;
}

// Weather at a point in the cloud's metres: r coverage, g cloud form, b cloud-top height, a base.
float4 CloudWeather( CloudsFrameData frame, CloudRecord cloud, float3 metres ) {
    float seed = CloudSeedOffset( cloud );
    float2 uv = metres.xz * cloud.mWeather.x + float2( seed, seed * kCloudSeedOffsetSkew );

    return cloudImages2D[frame.mWeatherMap].SampleLevel( cloudSamplers[frame.mRepeatSampler], uv, 0 );
}

// The shape noise is sampled at half the material's base frequency.
static const float kCloudShapeNoiseScale = 0.5;
static const float kCloudMinimumFrequency = 1e-6;

float3 CloudShapeNoisePosition( CloudRecord cloud, float3 metres ) {
    return metres * max( cloud.mShapeFrequency, kCloudMinimumFrequency ) * kCloudShapeNoiseScale + CloudSeedOffset( cloud );
}

// ---------------------------------------------------------------------------------------------
// Paths
// ---------------------------------------------------------------------------------------------

// Clouds along a path: density is full within half the path width of the polyline and fades to
// zero at the width, measured across the ground plane in metres.
static const float kCloudPathCore = 0.5;
static const uint kCloudMinimumPathPoints = 2u;

// Distance from p to the segment ab: project onto it, t = saturate( ( p - a ).( b - a ) / | b - a |^2 ).
float CloudSegmentDistance( float2 p, float2 a, float2 b ) {
    float2 ab = b - a;
    float t = saturate( dot( p - a, ab ) / max( dot( ab, ab ), kCloudEpsilon ) );

    return length( p - ( a + ab * t ) );
}

float CloudPathMask( CloudsFrameData frame, CloudRecord cloud, float3 local ) {
    if ( cloud.mPathCount < kCloudMinimumPathPoints || frame.mPaths == 0 ) {
        return 1;
    }

    float2 p = local.xz * cloud.mExtent.xz;
    float nearest = 1e20;
    float2 previous = LoadBufferValue<float4>( frame.mPaths, cloud.mPathOffset * sizeof( float4 ) ).xz * cloud.mExtent.xz;

    for ( uint index = 1; index < cloud.mPathCount; ++index ) {
        float2 next = LoadBufferValue<float4>( frame.mPaths, ( cloud.mPathOffset + index ) * sizeof( float4 ) ).xz * cloud.mExtent.xz;
        nearest = min( nearest, CloudSegmentDistance( p, previous, next ) );
        previous = next;
    }

    return 1 - smoothstep( cloud.mPathWidth * kCloudPathCore, cloud.mPathWidth, nearest );
}

// ---------------------------------------------------------------------------------------------
// Seeded formations ( baked into the voxel field by CloudsModel_Comp )
// ---------------------------------------------------------------------------------------------

// Formations sit on an XZ lattice of ceil( sqrt( count ) ) cells, at most 64.
static const uint kCloudMaxFormations = 64u;
static const uint kCloudFormationSeedStride = 911u;
static const uint kCloudFormationSeedBias = 17u;
static const float kCloudFormationJitter = 0.65;     // Cell fraction a centre moves at full variation.
static const float2 kCloudFormationScaleRange = float2( 0.2, 3.0 );
static const uint kCloudFormationMaxSearch = 5u;     // Cells searched around the sample, at most.
static const float kCloudFormationSearchScale = 1.5;
static const float kCloudFormationWeatherScale = 3.0;// Weather is read at the centre times 3 distance scales.
static const float kCloudFormationMinimumCoverage = 0.02;
static const float kCloudFormationMaxForm = 3.0;
static const float2 kCloudFormationRadius = float2( 0.14, 0.38 );// Base plus coverage-scaled radius, in cells.
static const float2 kCloudFormationRadiusJitter = float2( 0.8, 1.2 );
static const float kCloudFormationBaseHeight = -0.08;// Centre height in metric units.
static const float kCloudFormationHeightJitter = 0.20;
static const float kCloudFormationMinimumShaping = 0.015;
static const float kCloudFormationBorder = 0.04;// Fade at the box faces, in local units.

// Coarse profile of the nearest formation:
//
//   1. Each nearby formation is jittered and sized by regional coverage
//      c' = saturate( coverage + ( weather.r - 0.5 ) coverageVariation ), and shaped by
//      form = cloudForm + 2 ( weather.g - 0.5 ) typeVariation; the nearest distance d wins.
//   2. d is normalized by the shaping width: the lobe scale inside, the profile depth outside.
//   3. profile = billow < d' ? 0 : saturate( billow ( 1 - d' ) ), where billow is the shape noise
//      pulled towards 0.5 by low variation; it fades out within 0.04 of the box faces.
float CloudFormationProfile( CloudsFrameData frame, CloudRecord cloud, float3 local ) {
    float coverage = saturate( cloud.mCoverage );

    if ( coverage <= 0 ) {
        return 0;
    }

    uint count = clamp( uint( cloud.mFormation.x ), 1u, kCloudMaxFormations );
    uint side = uint( ceil( sqrt( float( count ) ) ) );
    int2 cell = int2( floor( ( local.xz + 0.5 ) * side ) );
    float3 extent = CloudMetricExtent( cloud );
    float3 p = local * extent;
    float spacing = min( extent.x, extent.z ) / side;

    float variation = saturate( cloud.mFormation.z );
    float scale = clamp( cloud.mFormation.y, kCloudFormationScaleRange.x, kCloudFormationScaleRange.y );

    // The search grows with the formation scale so large formations are not cut at cell edges.
    int search = min( int( kCloudFormationMaxSearch ), int( ceil( scale * kCloudFormationSearchScale ) ) + 1 );
    float distance = 1e20;

    for ( int z = -search; z <= search; ++z ) {
        for ( int x = -search; x <= search; ++x ) {
            int2 q = cell + int2( x, z );

            if ( any( q < 0 ) || any( q >= int2( side, side ) ) ) {
                continue;
            }

            uint id = uint( q.x + q.y * side );

            if ( id >= count ) {
                continue;
            }

            uint seed = cloud.mSeed ^ ( id * kCloudFormationSeedStride + kCloudFormationSeedBias );
            float3 random = float3( CloudFormationRandom( seed ), CloudFormationRandom( seed + 1 ), CloudFormationRandom( seed + 2 ) );
            float2 center = ( ( float2( q ) + 0.5 + ( random.xz - 0.5 ) * variation * kCloudFormationJitter ) / side - 0.5 ) * extent.xz;

            float4 weather = CloudWeather( frame, cloud, float3( center.x, 0, center.y ) * max( cloud.mDistanceScale * kCloudFormationWeatherScale, kCloudMinimumFrequency ) );
            float regional = saturate( coverage + ( weather.r - 0.5 ) * cloud.mWeather.y );

            if ( regional < kCloudFormationMinimumCoverage ) {
                continue;
            }

            float form = clamp( cloud.mFormation.w + ( weather.g - 0.5 ) * cloud.mWeather.z * 2, 0, kCloudFormationMaxForm );
            float radius = spacing * ( kCloudFormationRadius.x + regional * kCloudFormationRadius.y ) * scale *
                           lerp( kCloudFormationRadiusJitter.x, kCloudFormationRadiusJitter.y, random.x * variation );
            float height = kCloudFormationBaseHeight + ( random.y - 0.5 ) * kCloudFormationHeightJitter * variation * cloud.mWeather.w;

            distance = min( distance, CloudFormationSdf( p, center, radius, height, form, seed, random ) );
        }
    }

    float4 noise = CloudShapeNoise( frame, CloudShapeNoisePosition( cloud, CloudMetres( cloud, local ) ) );

    // Inside, distances are normalized by the lobe scale, so the interior keeps variation rather
    // than saturating into a solid ball; outside, by the profile depth.
    float profileScale = distance < 0 ? kCloudFormationRadius.x + coverage * kCloudFormationRadius.y : cloud.mProfileDepth;
    float shaping = max( spacing * profileScale * scale, kCloudFormationMinimumShaping );
    float normalized = distance / shaping;
    float billow = lerp( 0.5, noise.r, variation );
    float profile = billow < normalized ? 0 : saturate( billow * ( 1 - normalized ) );
    float border = smoothstep( 0, kCloudFormationBorder, 0.5 - max( abs( local.x ), max( abs( local.y ), abs( local.z ) ) ) );

    return profile * border;
}

// Wind shear leans the formation downwind with height: the offset grows as h^2, up to a quarter
// of the box's horizontal size. Shear is in the cloud's own frame, so it never depends on the camera.
static const float kCloudMaxShearFraction = 0.25;

float CloudShearedFormationProfile( CloudsFrameData frame, CloudRecord cloud, float3 local ) {
    float3 extent = cloud.mExtent.xyz;
    float maximumShear = min( extent.x, extent.z ) * kCloudMaxShearFraction;
    float h = CloudHeightFraction( local );

    local.xz -= cloud.mShearAxis * clamp( cloud.mShear, -maximumShear, maximumShear ) * h * h / max( extent.xz, kCloudEpsilon );

    return CloudFormationProfile( frame, cloud, local );
}

// ---------------------------------------------------------------------------------------------
// Voxel field ( formations and grids )
// ---------------------------------------------------------------------------------------------

// The field: x signed distance in metres ( positive outside the cloud, used to skip empty space ),
// y detail type, z density scale, w profile.
float4 CloudVoxelField( CloudsFrameData frame, CloudRecord cloud, float3 local ) {
    if ( any( abs( local ) > 0.5 ) ) {
        return float4( CloudBoxSdf( local ) * cloud.mDistanceScale, 0, 0, 0 );
    }

    // The packed byte is a lower bound on the distance to cloud: skipping by it is safe.
    if ( cloud.mDistanceEnabled != 0 && frame.mDistanceFields != 0 ) {
        uint3 voxel = min( uint3( ( local + 0.5 ) * float3( frame.mFieldSize ) ), frame.mFieldSize - 1 );
        uint offset = cloud.mDistanceOffset + voxel.x + frame.mFieldSize.x * ( voxel.y + frame.mFieldSize.y * voxel.z );
        uint packed = LoadBufferValue<uint>( frame.mDistanceFields, ( offset / kCloudDistancePackedVoxels ) * sizeof( uint ) );
        uint code = ( packed >> ( ( offset % kCloudDistancePackedVoxels ) * kCloudDistanceBitsPerVoxel ) ) & kCloudDistanceMaxCode;
        float distance = float( code ) / float( kCloudDistanceMaxCode ) * cloud.mDistanceScale;

        if ( distance > 0 ) {
            return float4( distance, 0, 0, 0 );
        }
    }

    float4 field = cloudVolumes[NonUniformResourceIndex( cloud.mFieldTexture )].SampleLevel( cloudSamplers[frame.mClampSampler], local + 0.5, 0 );

    // Trilinear filtering can overestimate the distance by up to a cell diagonal ( the guard ):
    // subtract it before the march skips by the distance.
    field.x = ( field.x - cloud.mExtent.w ) * cloud.mDistanceScale;

    return field;
}

// ---------------------------------------------------------------------------------------------
// Cloudscape ( a weather-map sky layer evaluated per sample )
// ---------------------------------------------------------------------------------------------

// Height gradients per cloud type, as ( bottom rise start, rise end, top fall start, fall end ) in
// the column's height fraction. Stratus is a thin low sheet, cumulus a flat base with a tall,
// rounded top ( after Horizon Zero Dawn's three gradients ).
static const float4 kCloudscapeStratus = float4( 0.00, 0.08, 0.18, 0.30 );
static const float4 kCloudscapeStratocumulus = float4( 0.00, 0.12, 0.40, 0.65 );
static const float4 kCloudscapeCumulus = float4( 0.00, 0.06, 0.55, 1.00 );

// The weather's b channel lowers the column top: the top is lerp( 1, b, heightVariation ).
static const float kCloudscapeMinimumTop = 0.25;

// Detail is wispier for stratus and billowier for cumulus; the density scale follows the type.
static const float kCloudscapeStratusDetail = 0.4;
static const float2 kCloudscapeDensityScale = float2( 0.35, 0.75 );

// The height gradient for a type in [ 0, 1 ]: 0 stratus, 0.5 stratocumulus, 1 cumulus.
static const float kCloudscapeFlatBaseRise = 0.15;// Part of the rise left at full flatness.

float CloudscapeHeightGradient( float h, float type, float flatness ) {
    float4 gradient = type < 0.5 ? lerp( kCloudscapeStratus, kCloudscapeStratocumulus, type * 2 )
                                 : lerp( kCloudscapeStratocumulus, kCloudscapeCumulus, type * 2 - 1 );

    float rise = lerp( gradient.x, gradient.y, lerp( 1, kCloudscapeFlatBaseRise, saturate( flatness ) ) );

    return smoothstep( gradient.x, rise, h ) * ( 1 - smoothstep( gradient.z, gradient.w, h ) );
}

// The profile is Nubis's dimensional profile: 0 at the cloud's edge, rising to 1 inside. The
// coverage remap only reaches 1 at the noise's peaks, so it is scaled to saturate a third of the
// way in. Erosion then trims the edges instead of eating thin interiors into speckle.
static const float kCloudscapeProfileGain = 3.0;

// The base shape noise has about 70 m texels at the demo's frequency: too coarse for cumulus
// billows. Like Horizon Zero Dawn's Perlin-Worley base, its lobes are carved by billow noise
// eight times finer: remap( n, ( 1 - billows ) 0.35, 1 ) keeps the cores and gives the edges
// cauliflower bumps of 50 to 150 m. The detail erosion then adds the small detail on top.
static const float kCloudscapeBillowFrequency = 8.0;
static const float kCloudscapeBillowErosion = 0.35;

// remap( v, a, b ) = ( v - a ) / ( b - a ), clamped: the HZD coverage remap.
float CloudRemap( float value, float low, float high ) {
    return saturate( ( value - low ) / max( high - low, kCloudEpsilon ) );
}

// The cloudscape field at a local point. Coverage c from the weather map lifts the base shape
// noise n above 1 - c, so higher coverage keeps more of it:
//
//   profile = saturate( 3 remap( n G( h ), 1 - c, 1 ) )
//
// G is the type's height gradient over the column, whose top the weather lowers. There is no
// signed distance: x is zero, and the march finds empty space from the profile.
//
// The gradient's rise decides how flat bases are: over a tall rise, each cloud starts where its
// own noise clears the coverage; over a short one, all of them start at the layer's floor. The
// flatness setting shortens the rise.
float4 CloudscapeField( CloudsFrameData frame, CloudRecord cloud, float3 local ) {
    if ( any( abs( local ) > 0.5 ) ) {
        return float4( CloudBoxSdf( local ) * cloud.mDistanceScale, 0, 0, 0 );
    }

    float3 metres = CloudMetres( cloud, local );
    float4 weather = CloudWeather( frame, cloud, metres );
    float coverage = saturate( cloud.mCoverage + ( weather.r - 0.5 ) * cloud.mWeather.y );
    float type = saturate( cloud.mFormation.w * 0.5 + ( weather.g - 0.5 ) * cloud.mWeather.z );
    float top = max( lerp( 1, weather.b, saturate( cloud.mWeather.w ) ), kCloudscapeMinimumTop );
    float h = CloudHeightFraction( local ) / top;

    float gradient = h < 1 ? CloudscapeHeightGradient( h, type, frame.mBaseFlatness ) : 0;
    float3 shapePosition = CloudShapeNoisePosition( cloud, metres );
    // Mip by the billow noise's texels per screen pixel, as for the detail erosion.
    float3 world = mul( cloud.mLocalToWorld, float4( local, 1 ) ).xyz;
    float billowFrequency = max( cloud.mShapeFrequency, kCloudMinimumFrequency ) * kCloudShapeNoiseScale * kCloudscapeBillowFrequency;
    float billowTexels = length( world - frame.mCamera.xyz ) * billowFrequency * float( frame.mNoiseSide ) / max( frame.mScreenSize.y, 1 );
    float billowLod = max( log2( max( billowTexels, 1 ) ) + frame.mDetailMipBias, 0 );
    float billows = CloudDetailNoise( frame, shapePosition * kCloudscapeBillowFrequency, billowLod ).b;
    float noise = CloudRemap( CloudShapeNoise( frame, shapePosition ).r, ( 1 - billows ) * kCloudscapeBillowErosion, 1 );
    float profile = saturate( CloudRemap( noise * gradient, 1 - coverage, 1 ) * kCloudscapeProfileGain ) * CloudPathMask( frame, cloud, local );

    float detailType = saturate( cloud.mDetailType * lerp( kCloudscapeStratusDetail, 1, type ) );
    float densityScale = profile > 0 ? lerp( kCloudscapeDensityScale.x, kCloudscapeDensityScale.y, detailType ) : 0;

    return float4( 0, detailType, densityScale, profile );
}

float4 CloudField( CloudsFrameData frame, CloudRecord cloud, float3 position ) {
    float3 local = CloudLocalPosition( cloud, position );

    return HasCloudField( cloud ) ? CloudVoxelField( frame, cloud, local ) : CloudscapeField( frame, cloud, local );
}

// ---------------------------------------------------------------------------------------------
// Interaction volumes
// ---------------------------------------------------------------------------------------------

// CloudInteractionRecord::mParameters.x, matching CloudInteractionShape.
static const float kCloudInteractionSphere = 0;
static const float kCloudInteractionBox = 1;
static const float kCloudInteractionCapsule = 2;
static const float kCloudInteractionHull = 3;
static const float kCloudCapsuleHalfLength = 0.25;// Local units: the capsule fills the unit box.
static const float kCloudCapsuleRadius = 0.25;
static const float kCloudMinimumFeather = 1e-5;
static const uint kCloudMaxHullPlanes = 32u;

struct CloudInteractionRecord {
    float4x4 mWorldToLocal;
    float4 mParameters;// Shape, strength, feather ( local units ), hull plane count.
    uint64_t mHullPlanes;// Hull planes ( xyz normal, w offset ) in local units, for hull shapes.
    uint2 mPadding;
};

// Signed distance to an interaction shape in its local unit space.
float CloudInteractionDistance( CloudInteractionRecord interaction, float3 p ) {
    float shape = interaction.mParameters.x;

    if ( shape < kCloudInteractionBox ) {
        return length( p ) - 0.5;
    }

    if ( shape < kCloudInteractionCapsule ) {
        return CloudBoxSdf( p );
    }

    if ( shape < kCloudInteractionHull ) {
        p.y -= clamp( p.y, -kCloudCapsuleHalfLength, kCloudCapsuleHalfLength );

        return length( p ) - kCloudCapsuleRadius;
    }

    // A convex hull is the intersection of its half spaces: the largest plane distance is a
    // lower bound on the distance outside and exact inside.
    float distance = -1e20;
    uint planes = min( uint( interaction.mParameters.w ), kCloudMaxHullPlanes );

    for ( uint index = 0; index < planes; ++index ) {
        float4 plane = LoadBufferValue<float4>( interaction.mHullPlanes, index * sizeof( float4 ) );
        distance = max( distance, dot( plane.xyz, p ) - plane.w );
    }

    return distance;
}

// Interaction shapes carve density without moving the cloud box: inside a shape density scales
// by 1 - strength, fading over the feather width outside it.
float CloudInteractionMask( CloudsFrameData frame, float3 position ) {
    float mask = 1;

    for ( uint index = 0; index < frame.mInteractionCount; ++index ) {
        CloudInteractionRecord interaction = LoadBufferValue<CloudInteractionRecord>( frame.mInteractions, index * sizeof( CloudInteractionRecord ) );
        float3 p = mul( interaction.mWorldToLocal, float4( position, 1 ) ).xyz;

        if ( any( abs( p ) > 0.5 ) ) {
            continue;
        }

        float feather = max( interaction.mParameters.z * 0.5, kCloudMinimumFeather );
        float influence = 1 - smoothstep( -feather, 0, CloudInteractionDistance( interaction, p ) );
        mask *= 1 - influence * interaction.mParameters.y;

        if ( mask <= 0 ) {
            break;
        }
    }

    return mask;
}

// ---------------------------------------------------------------------------------------------
// Density
// ---------------------------------------------------------------------------------------------

// Nubis³ up-rez constants ( slides 101-122 ).
static const float kCloudBillowScale = 0.3;           // Billows erode less than wisps.
static const float kCloudBillowProfileExponent = 0.25;// Billow detail switches early with the profile.
static const float kCloudFoldedWispExponent = 4.0;
static const float kCloudFoldedBillowExponent = 2.0;
static const float kCloudNearDetailAmount = 0.1;
static const float kCloudMinimumErosionRange = 0.001;
static const float kCloudDensityScaleExponent = 4.0;
static const float2 kCloudSharpenExponent = float2( 0.3, 0.6 );// By density scale, low to high.
static const float kCloudNearSharpenExponent = 0.5;
static const float kCloudNearDensityScale = 0.666;
static const float kCloudStepFootprint = 0.25;// Part of a march step the detail noise is filtered over.

// How close a sample is, for near-camera detail: 1 where a screen pixel covers less than
// the near-detail footprint, fading to 0 at three times it. The pixel size in metres is the
// distance over the screen height, so the fade follows the resolution, not a fixed distance.
static const float2 kCloudNearFootprintFade = float2( 0.5, 1.5 );

float CloudNearness( CloudsFrameData frame, float distance ) {
    float pixel = distance / max( frame.mScreenSize.y, 1 );

    return 1 - smoothstep( kCloudNearFootprintFade.x, kCloudNearFootprintFade.y, pixel / max( frame.mNearDetailFootprint, kCloudEpsilon ) );
}

// The edge gain: density rises from a cloud's edge up to four times faster, which turns a soft
// fade into the firm outline of a cumulus.
static const float kCloudMaximumEdgeGain = 4.0;

float CloudEdgeGain( CloudsFrameData frame ) {
    return lerp( 1, kCloudMaximumEdgeGain, saturate( frame.mEdgeSharpness ) );
}

// Profile eroded by detail noise ( Nubis³ up-rez ):
//
//   wispy   = lerp( n.r, n.g, profile )          billowy = 0.3 lerp( n.b, n.a, profile^0.25 )
//   erosion = lerp( wispy, billowy, detail type ), cut = erosion amount
//   density = saturate( gain ( profile - cut ) / ( 1 - cut ) )
//
// then sharpened by the density scale s: pow( density s^4, lerp( 0.3, 0.6, s^4 ) ). Near the
// camera folded noise adds small detail and the sharpening softens, so flying into a cloud shows
// wisps instead of a flat fill.
float CloudErodedDensity( CloudsFrameData frame, CloudRecord cloud, float3 position, float4 field, float stepLength ) {
    float3 metres = CloudMetres( cloud, CloudLocalPosition( cloud, position ) );
    float distance = length( position - frame.mCamera.xyz );

    // Mip of the detail noise: texels per screen pixel at this distance, or per quarter of a march
    // step when that is longer. Filtering over the whole step blurred the billows away; the
    // jitter and the temporal filter average the rest of the step over frames.
    float pixelTexels = distance * cloud.mErosionFrequency * float( frame.mNoiseSide ) / max( frame.mScreenSize.y, 1 );
    float stepTexels = stepLength * kCloudStepFootprint * cloud.mErosionFrequency * float( frame.mNoiseSide );
    float footprint = max( pixelTexels, stepTexels );
    float lod = max( log2( max( footprint, 1 ) ) + frame.mDetailMipBias, 0 );
    float4 noise = CloudDetailNoise( frame, metres * cloud.mErosionFrequency, lod );

    float profile = saturate( field.w );
    float wispy = lerp( noise.r, noise.g, profile );
    float billowy = lerp( noise.b, noise.a, pow( profile, kCloudBillowProfileExponent ) ) * kCloudBillowScale;
    float erosion = lerp( wispy, billowy, field.y );

    float near = CloudNearness( frame, distance );
    float foldedWisps = 1 - pow( abs( abs( noise.g * 2 - 1 ) * 2 - 1 ), kCloudFoldedWispExponent );
    float foldedBillows = pow( abs( abs( noise.a * 2 - 1 ) * 2 - 1 ), kCloudFoldedBillowExponent );
    erosion = lerp( erosion, lerp( foldedWisps, foldedBillows, field.y ), near * kCloudNearDetailAmount * saturate( 1 - lod ) );

    float amount = saturate( cloud.mErosion * frame.mDetailStrength );
    float cut = erosion * amount;
    float density = saturate( CloudEdgeGain( frame ) * ( profile - cut ) / max( 1 - cut, kCloudMinimumErosionRange ) );

    float densityScale = pow( saturate( field.z ), kCloudDensityScaleExponent );
    float sharpened = pow( max( density * densityScale, 0 ), lerp( kCloudSharpenExponent.x, kCloudSharpenExponent.y, densityScale ) );
    sharpened = pow( max( sharpened, 0 ), lerp( 1, kCloudNearSharpenExponent, near ) ) * lerp( 1, kCloudNearDensityScale, near );

    // Zero erosion keeps the plain profile times its density scale.
    return lerp( density * field.z, sharpened, amount );
}

bool CloudUsesErosion( CloudRecord cloud ) {
    return cloud.mModel == kCloudModelFormations || cloud.mModel == kCloudModelGrid || cloud.mModel == kCloudModelCloudscape;
}

// Density at a point, given the field sampled there. The graph only scales existing density, so
// the field's empty space and skip distances stay valid. stepLength is the march step the sample
// stands for, to filter the detail noise over it; 0 for point queries.
float CloudDensity( CloudsFrameData frame, CloudRecord cloud, float3 position, float4 field, float stepLength = 0 ) {
    if ( field.w <= 0 || field.z <= 0 ) {
        return 0;
    }

    float density = CloudUsesErosion( cloud ) ? CloudErodedDensity( frame, cloud, position, field, stepLength ) : field.w * field.z;

    if ( ( cloud.mGraph.mConnectedMask & ( GraphDensity | GraphOpacity ) ) != 0 ) {
        MaterialGraphResult graph = GetCloudGraph( cloud, position, density, GraphDensity | GraphOpacity );

        if ( ( graph.mMask & GraphDensity ) != 0 ) {
            density *= saturate( graph.mSurface.w );
        }

        if ( ( graph.mMask & GraphOpacity ) != 0 ) {
            density *= saturate( graph.mColorOpacity.a );
        }
    }

    return density * max( cloud.mDensity, 0 ) * CloudInteractionMask( frame, position );
}

// Extinction from the coarse profile only, for long light paths and the shadow map, where detail
// erosion is far below the step ( Horizon Zero Dawn's cheap samples ). Erosion removes about half
// of the profile at full strength, so the coarse density is scaled to match on average.
static const float kCloudCoarseErosionLoss = 0.5;

float3 CloudCoarseExtinction( CloudsFrameData frame, float3 position, bool shadowOnly ) {
    float3 extinction = 0;

    for ( uint index = 0; index < frame.mCloudCount; ++index ) {
        CloudRecord cloud = LoadCloud( frame, index );

        if ( shadowOnly && !HasCloudFlag( cloud, kCloudCastsShadows ) ) {
            continue;
        }

        float4 field = CloudField( frame, cloud, position );

        if ( field.w <= 0 || field.z <= 0 ) {
            continue;
        }

        float erosion = CloudUsesErosion( cloud ) ? saturate( cloud.mErosion * frame.mDetailStrength ) * kCloudCoarseErosionLoss : 0;
        float profile = CloudUsesErosion( cloud ) ? saturate( field.w * CloudEdgeGain( frame ) ) : field.w;
        float density = profile * field.z * ( 1 - erosion ) * max( cloud.mDensity, 0 ) * CloudInteractionMask( frame, position );
        extinction += density * cloud.mExtinction.rgb;
    }

    return extinction;
}

// Extinction coefficient of every cloud at a point; only casters when shadowOnly is set.
float3 CloudExtinction( CloudsFrameData frame, float3 position, bool shadowOnly ) {
    float3 extinction = 0;

    for ( uint index = 0; index < frame.mCloudCount; ++index ) {
        CloudRecord cloud = LoadCloud( frame, index );

        if ( shadowOnly && !HasCloudFlag( cloud, kCloudCastsShadows ) ) {
            continue;
        }

        extinction += CloudDensity( frame, cloud, position, CloudField( frame, cloud, position ) ) * cloud.mExtinction.rgb;
    }

    return extinction;
}
