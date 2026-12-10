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

#pragma once

#include "Water_Helpers.slang"

static const uint kWaterNormalMaxAnisotropyTaps = 4;
static const float kWaterWaveFilterStartCycles = .25;
static const float kWaterWaveFilterEndCycles = .5;// Nyquist: two pixels per wavelength.

struct WaterGradientSample {
    float4 mTangentX;
    float4 mTangentZ;
    float4 mMoments;
};

bool IsWaterUnderside( float3 worldDx, float3 worldDy, float3 up, float3 view ) {
    float3 geometricNormal = cross( worldDx, worldDy );
    geometricNormal *= dot( geometricNormal, view ) < 0 ? -1.0 : 1.0;
    return dot( geometricNormal, up ) < 0;
}

float3 GetWaterFacingNormal( float3 normal, float3 view, bool underside ) {
    normal *= underside ? -1.0 : 1.0;
    // Keep a detail normal in the visible hemisphere without changing which
    // medium the camera occupies. Reflect only its negative view component.
    return normal - 2 * min( dot( normal, view ), 0.0 ) * view;
}

WaterGradientSample GetWaterFftGradientLevel( Pointer field, uint patchOffset, float2 uv, uint level ) {
    uint resolution = kWaterFftResolution >> level;
    uint mask = resolution - 1;
    // FFT level zero samples integer grid points. A 2x2 reduction shifts the
    // centre by half a source cell; account for this at every mip to avoid
    // waves sliding sideways while crossing a fractional LOD boundary.
    float centreShift = .5 * ( 1 - float( resolution ) / kWaterFftResolution );
    float2 samplePosition = frac( uv ) * resolution - centreShift;
    uint2 lower = uint2( int2( floor( samplePosition ) ) ) & mask;
    uint2 upper = ( lower + 1 ) & mask;
    float2 blend = frac( samplePosition );
    uint offset = GetWaterFftGradientPatchOffset( patchOffset ) +
        GetWaterFftGradientMipOffset( level ) * kWaterFftGradientComponents;
    BufferReference<float4> values = ( BufferReference<float4> )field;
    WaterGradientSample result;
    for ( uint component = 0; component < kWaterFftGradientComponents; ++component ) {
        float4 a = values[offset + ( lower.y * resolution + lower.x ) * kWaterFftGradientComponents + component];
        float4 b = values[offset + ( lower.y * resolution + upper.x ) * kWaterFftGradientComponents + component];
        float4 c = values[offset + ( upper.y * resolution + lower.x ) * kWaterFftGradientComponents + component];
        float4 d = values[offset + ( upper.y * resolution + upper.x ) * kWaterFftGradientComponents + component];
        float4 filtered = lerp( lerp( a, b, blend.x ), lerp( c, d, blend.x ), blend.y );
        if ( component == 0 ) {
            result.mTangentX = filtered;
        }
        else if ( component == 1 ) {
            result.mTangentZ = filtered;
        }
        else {
            result.mMoments = filtered;
        }
    }
    return result;
}

void GetWaterFftCascadeNormalTangents( WaterSurface surface, Pointer field, float2 rest,
    float2 restDx, float2 restDy, out float3 tangentX, out float3 tangentZ, out float3 slopeVariance ) {
    float dxLength = length( restDx );
    float dyLength = length( restDy );
    float2 majorAxis = dxLength >= dyLength ? restDx : restDy;
    float texelsPerUnit = surface.mFft.x * kWaterFftResolution;
    float majorTexels = max( dxLength, dyLength ) * texelsPerUnit;
    float minorTexels = min( dxLength, dyLength ) * texelsPerUnit;
    float filterWidth = max( minorTexels, majorTexels / kWaterNormalMaxAnisotropyTaps );
    float lod = clamp( log2( max( filterWidth, 1.0 ) ), 0.0, float( kWaterFftGradientMipCount - 1 ) );
    uint lowLevel = uint( floor( lod ) );
    uint highLevel = min( lowLevel + 1, kWaterFftGradientMipCount - 1 );
    uint tapCount = uint( clamp( ceil( majorTexels / exp2( lod ) ), 1.0, float( kWaterNormalMaxAnisotropyTaps ) ) );
    float4 filteredX = 0;
    float4 filteredZ = 0;
    float mixedMoment = 0;

    // Bruneton et al. separate resolved normal detail from unresolved slope
    // statistics. Here a small anisotropic trilinear filter uses the existing
    // FFT tangent buffer. Mixed slope moments retain the principal wind axes;
    // the draw rotates its GGX frame instead of dropping the covariance.
    // https://anato-data.inrialpes.fr/Publications/2010/BNH10/article.pdf
    for ( uint tap = 0; tap < tapCount; ++tap ) {
        float offset = ( float( tap ) + .5 ) / tapCount - .5;
        float2 uv = ( rest + majorAxis * offset ) * surface.mFft.x;
        WaterGradientSample low = GetWaterFftGradientLevel( field, surface.mSimulation.w, uv, lowLevel );
        WaterGradientSample high = low;
        if ( highLevel != lowLevel ) {
            high = GetWaterFftGradientLevel( field, surface.mSimulation.w, uv, highLevel );
        }
        filteredX += lerp( low.mTangentX, high.mTangentX, frac( lod ) ) / tapCount;
        filteredZ += lerp( low.mTangentZ, high.mTangentZ, frac( lod ) ) / tapCount;
        mixedMoment += lerp( low.mMoments.x, high.mMoments.x, frac( lod ) ) / tapCount;
    }

    tangentX = filteredX.xyz;
    tangentZ = filteredZ.xyz;
    float2 meanSlope = float2( filteredX.y, filteredZ.y );
    float2 diagonal = max( float2( filteredX.w, filteredZ.w ) - meanSlope * meanSlope, 0.0 );
    float covariance = mixedMoment - meanSlope.x * meanSlope.y;
    float bound = sqrt( diagonal.x * diagonal.y );
    slopeVariance = float3( diagonal, clamp( covariance, -bound, bound ) );
}

void GetWaterFftNormalTangents( WaterSurface surface, Pointer field, float2 rest,
    float2 restDx, float2 restDy, out float3 tangentX, out float3 tangentZ, out float3 slopeVariance ) {
    tangentX = float3( 1, 0, 0 );
    tangentZ = float3( 0, 0, 1 );
    slopeVariance = 0;
    for ( uint cascade = 0; cascade < uint( surface.mFft.w ); ++cascade ) {
        WaterSurface band = surface;
        band.mFft.x = surface.mFft[cascade];
        band.mSimulation.w += cascade * kWaterFftSampleCount;
        float3 tx;
        float3 tz;
        float3 variance;
        GetWaterFftCascadeNormalTangents( band, field, rest, restDx, restDy, tx, tz, variance );
        tangentX += tx - float3( 1, 0, 0 );
        tangentZ += tz - float3( 0, 0, 1 );
        // Independent, disjoint frequency bands add their variances, not their
        // second moments; doing the latter would introduce false cross terms.
        slopeVariance += variance;
    }
}

void GetWaterWaveNormalTangents( WaterSurface surface, Pointer waveAddress, float2 rest,
    float2 restDx, float2 restDy, out float3 tangentX, out float3 tangentZ, out float3 slopeVariance ) {
    tangentX = float3( 1, 0, 0 );
    tangentZ = float3( 0, 0, 1 );
    slopeVariance = 0;
    BufferReference<WaterWave> waves = ( BufferReference<WaterWave> )waveAddress;
    for ( uint index = 0; index < surface.mSimulation.y; ++index ) {
        WaterWave wave = waves[surface.mSimulation.x + index];
        float2 direction = wave.mDirectionAmplitudeFrequency.xy;
        float frequency = wave.mDirectionAmplitudeFrequency.w;
        float slopeAmplitude = wave.mDirectionAmplitudeFrequency.z * frequency;
        float cyclesPerPixel = frequency * max( abs( dot( direction, restDx ) ), abs( dot( direction, restDy ) ) ) / kWaterFftTau;
        // Apply the wavelength-relative attenuation described in GPU Gems to
        // the pixel footprint. Long waves survive after fine ripples alias.
        // https://developer.nvidia.com/gpugems/gpugems/part-i-natural-effects/chapter-1-effective-water-simulation-physical-models
        float visible = 1 - smoothstep( kWaterWaveFilterStartCycles, kWaterWaveFilterEndCycles, cyclesPerPixel );
        float sine;
        float cosine;
        sincos( frequency * dot( direction, rest ) + wave.mPhaseHorizontal.x, sine, cosine );
        float slope = slopeAmplitude * cosine * visible;
        tangentX.y += direction.x * slope;
        tangentZ.y += direction.y * slope;
        slopeVariance += .5 * slopeAmplitude * slopeAmplitude * ( 1 - visible * visible ) *
            float3( direction * direction, direction.x * direction.y );
        if ( surface.mSimulation.z == 1 ) {
            float compression = wave.mPhaseHorizontal.y * frequency * sine * visible;
            tangentX.xz -= compression * direction.x * direction;
            tangentZ.xz -= compression * direction.y * direction;
        }
    }
}
