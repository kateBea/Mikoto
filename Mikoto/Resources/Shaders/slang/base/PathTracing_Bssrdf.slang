// PBRT-derived portions: Copyright (c) 1998-2020 Matt Pharr, Wenzel Jakob,
// and Greg Humphreys. SPDX-License-Identifier: Apache-2.0

// Sample subsurface transport using the uploaded diffusion profile. Surface probes search for
// an exit point and return the probability/weight for the selected radial sample.

#pragma once

// TabulatedBSSRDF: sample a projected disk, then reservoir-sample the same-material
// intersections of its probe segment. The axis mixture supplies the area PDF.
// https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/bssrdf.h
// https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/cpu/integrators.cpp
// https://pbr-book.org/3ed-2018/Light_Transport_II_Volume_Rendering/Sampling_Subsurface_Reflection_Functions
static const uint BSSRDF_SAMPLES = 64;

// The profile's tables are in optical units of OpenPBR's mean free path, subsurface_radius times
// its scale ( Bssrdf.cc's BuildBssrdfProfile ): the extinction a radius scales by is its inverse.
float4 GetBssrdfTableEntry( Surface surface, uint index, bool isCumulativeDistribution = false ) {
    return LoadBufferValue<float4>( Parameters.mData, surface.mProfile + ( index + ( isCumulativeDistribution ? BSSRDF_SAMPLES : 0 ) ) * sizeof( float4 ) );
}

// The radius of a table entry, the same in every table: zero, then a geometric series.
float GetBssrdfRadius( Surface surface, uint index ) {
    return GetBssrdfTableEntry( surface, index ).x;
}

// The spectral table follows the RGB profile and its CDF ( material::SpectralBssrdfTable ): the rows'
// effective albedos, then ( profile, CDF ) pairs, row after row, each row a single-scattering albedo.
static const uint kBssrdfAlbedoSamples = 32;
static const uint kSpectralBssrdfOffset = 2 * BSSRDF_SAMPLES * 16;
static const uint kSpectralBssrdfRowsOffset = kSpectralBssrdfOffset + kBssrdfAlbedoSamples * 4;

// One channel of the diffusion profile. RGB rendering uses the material's own profile, tabulated at
// its exact albedos, one channel per colour. Spectral rendering follows PBRT ( 11.4.3 ): each
// wavelength's albedo falls between two rows of the spectral table, blended linearly.
struct BssrdfChannel {
    uint mRgb;        // RGB: the colour channel
    uint mRow;        // spectral: the lower row
    float mRowBlend;  // spectral: the weight of the row above
    float mExtinction;// the inverse mean free path
    bool mIsSpectral;
};

float GetSpectralEffectiveAlbedo( Surface surface, uint row ) {
    return LoadBufferValue<float>( Parameters.mData, surface.mProfile + kSpectralBssrdfOffset + row * sizeof( float ) );
}

BssrdfChannel MakeBssrdfChannel( Surface surface, uint channel, SampledWavelengths lambda ) {
    BssrdfChannel result = ( BssrdfChannel )0;
    result.mIsSpectral = lambda.IsSpectral();
    float radius = result.mIsSpectral ? lambda.Unbounded( surface.mOpenPbr.mSubsurfaceRadius )[channel] : surface.mOpenPbr.mSubsurfaceRadius[channel];
    result.mExtinction = radius > 0.0 ? 1.0 / radius : 0.0;

    if ( !result.mIsSpectral ) {
        result.mRgb = channel;
        return result;
    }

    // The wavelength's effective albedo ( the colour the surface shows ), and the last row at or
    // below it: effective albedo grows with the rows.
    float albedo = saturate( lambda.Albedo( surface.mOpenPbr.mSubsurfaceColor )[channel] );
    uint row = 0;
    while ( row + 2 < kBssrdfAlbedoSamples && GetSpectralEffectiveAlbedo( surface, row + 1 ) <= albedo ) {
        ++row;
    }

    float low = GetSpectralEffectiveAlbedo( surface, row );
    float high = GetSpectralEffectiveAlbedo( surface, row + 1 );
    result.mRow = row;
    result.mRowBlend = high > low ? saturate( ( albedo - low ) / ( high - low ) ) : 0.0;
    return result;
}

// The channel's ( profile 2πr·S_r, CDF ) at a table entry.
float2 GetBssrdfEntry( Surface surface, BssrdfChannel channel, uint index ) {
    if ( !channel.mIsSpectral ) {
        return float2( GetBssrdfTableEntry( surface, index )[channel.mRgb + 1], GetBssrdfTableEntry( surface, index, true )[channel.mRgb + 1] );
    }

    uint rows = surface.mProfile + kSpectralBssrdfRowsOffset;
    float2 low = LoadBufferValue<float2>( Parameters.mData, rows + ( channel.mRow * BSSRDF_SAMPLES + index ) * sizeof( float2 ) );
    float2 high = LoadBufferValue<float2>( Parameters.mData, rows + ( ( channel.mRow + 1 ) * BSSRDF_SAMPLES + index ) * sizeof( float2 ) );
    return lerp( low, high, channel.mRowBlend );
}

// Sample a diffusion-profile radius from the uploaded table. The returned radius determines
// where to probe for a possible subsurface exit.
float SampleTabulatedBssrdfRadius( Surface surface, BssrdfChannel channel, float sample ) {
    float total = GetBssrdfEntry( surface, channel, BSSRDF_SAMPLES - 1 ).y;
    if ( channel.mExtinction <= 0.0 || total <= 0.0 ) {
        return 0.0;
    }
    float target = sample * total;
    uint low = 0;
    uint high = BSSRDF_SAMPLES - 2;
    while ( low < high ) {
        uint mid = ( low + high + 1 ) / 2;
        if ( GetBssrdfEntry( surface, channel, mid ).y <= target ) {
            low = mid;
        }
        else {
            high = mid - 1;
        }
    }

    float2 a = GetBssrdfEntry( surface, channel, low );
    float2 b = GetBssrdfEntry( surface, channel, low + 1 );
    float radiusA = GetBssrdfRadius( surface, low );
    float radiusB = GetBssrdfRadius( surface, low + 1 );
    float area = ( target - a.y ) / ( radiusB - radiusA );
    float start = a.x;
    float slope = b.x - start;
    float denominator = start + sqrt( max( 0.0, start * start + 2.0 * slope * area ) );
    float t = denominator > 0.0 ? 2.0 * area / denominator : 0.0;
    return lerp( radiusA, radiusB, saturate( t ) ) / channel.mExtinction;
}

float EvaluateTabulatedBssrdfProfile( Surface surface, BssrdfChannel channel, float radius, bool shouldNormalizeAsPDF ) {
    float extinction = channel.mExtinction;
    float optical = radius * extinction;
    if ( extinction <= 0.0 || optical > GetBssrdfRadius( surface, BSSRDF_SAMPLES - 1 ) ) {
        return 0.0;
    }
    uint low = 0;
    uint high = BSSRDF_SAMPLES - 2;
    while ( low < high ) {
        uint mid = ( low + high + 1 ) / 2;
        if ( GetBssrdfRadius( surface, mid ) <= optical ) {
            low = mid;
        }
        else {
            high = mid - 1;
        }
    }
    float radiusA = GetBssrdfRadius( surface, low );
    float radiusB = GetBssrdfRadius( surface, low + 1 );
    float2 a = GetBssrdfEntry( surface, channel, low );
    float2 b = GetBssrdfEntry( surface, channel, low + 1 );
    float value = lerp( a.x, b.x, ( optical - radiusA ) / ( radiusB - radiusA ) );
    // The first interval has profile(0)=0, so its area density has this finite limit.
    value = optical > 0.0 ? value / ( 2.0 * PI * optical ) : b.x / ( 2.0 * PI * radiusB );
    if ( shouldNormalizeAsPDF ) {
        float total = GetBssrdfEntry( surface, channel, BSSRDF_SAMPLES - 1 ).y;
        value = total > 0.0 ? value / total : 0.0;
    }
    return value * extinction * extinction;
}

// Candidate surface crossings visited by one exit probe.
static const uint kBssrdfProbeCrossingLimit = 256;

// The farthest 0.1% of the radial CDF is never probed.
static const float kBssrdfProbeQuantile = 0.999;

// PBRT's projected-axis mixture: tangent 1/4, bitangent 1/4, normal 1/2.
static const float kBssrdfTangentAxisProbability = 0.25;
static const float kBssrdfNormalAxisProbability = 0.5;

// PCG sequence of the probe reservoir's RNG.
static const uint64_t kBssrdfReservoirSequence = 0x6273737264ull;

// Finds where light that entered at `entry` leaves the object (PBRT's probe-ray
// BSSRDF sampling): sample a radius r from the diffusion profile and a projection
// axis, cast a probe through the disk of radius r and pick one crossing. The exit
// is weighted by
//
//   S( r ) / ( pdf( r ) * P( axis ) * P( crossing ) )
//
// and transport resumes from the exit with the normalized Fresnel exit lobe.
//
// RGB rendering probes one of the three colour channels of the material's profile; spectral rendering
// one of its wavelengths, each at its own albedo ( BssrdfChannel ), as PBRT's BSSRDFTable does
// ( 11.4.3 ). The pdf averages over the channels the probe could have used.
bool SampleBssrdf( Surface entry, inout PathSampler random, SampledWavelengths lambda, out Surface exit, out SampledSpectrum weight ) {
    exit = ( Surface )0;
    weight = SampledSpectrum( 0 );
    bool isSpectral = lambda.IsSpectral();
    uint channelCount = isSpectral ? kSpectrumSamples : kRgbChannelCount;
    BssrdfChannel channel = MakeBssrdfChannel( entry, min( uint( random.Get1D() * float( channelCount ) ), channelCount - 1u ), lambda );
    float choose = random.Get1D();
    float3 tangent = Tangent( entry.mNormal );
    float3 bitangent = cross( entry.mNormal, tangent );
    float3 axis = choose < kBssrdfTangentAxisProbability ? tangent : choose < ( 1.0 - kBssrdfNormalAxisProbability ) ? bitangent : entry.mNormal;
    float radius = SampleTabulatedBssrdfRadius( entry, channel, random.Get1D() );
    float maximum = SampleTabulatedBssrdfRadius( entry, channel, kBssrdfProbeQuantile );
    if ( maximum <= 0.0 || radius >= maximum ) {
        return false;
    }
    float phi = 2.0 * PI * random.Get1D();
    float halfLength = sqrt( maximum * maximum - radius * radius );
    float3 start = entry.mPosition + ToWorld( float3( radius * cos( phi ), radius * sin( phi ), -halfLength ), axis );
    RayDesc ray = { start, 0.0, axis, 2.0 * halfLength };

    // Raw geometry hits preserve outward normals and include both sides of a closed mesh.
    // A reservoir avoids storing a variable-length list of intersected surface points. As in PBRT
    // ( WeightedReservoirSampler seeded from one sample ), the reservoir draws from its own RNG,
    // so the number of crossings does not shift the path's sample dimensions.
    PcgRng reservoir = MakePcgRng( uint64_t( asuint( random.Get1D() ) ), kBssrdfReservoirSequence );
    uint count = 0;
    for ( uint crossing = 0; crossing < kBssrdfProbeCrossingLimit; ++crossing ) {
        Hit hit = ( Hit )0;
        hit.mDistance = -1.0;
#if defined( MKT_PATH_COMPUTE )
        TraceInlineRay( ray, RAY_FLAG_NONE, RAY_VISIBLE_INSTANCES, hit );
#else
        TraceRay( LoadRayScene( Parameters.mSceneIndex ), RAY_FLAG_NONE, RAY_VISIBLE_INSTANCES, kSurfaceHitGroupOffset, kGeometryHitGroupStride, kSurfaceMissShaderIndex, ray, hit );
#endif
        if ( hit.mDistance < 0.0 ) {
            break;
        }
        Surface candidate = EvaluateSurface( hit.mInstance, hit.mTriangle, hit.mBarycentrics );
        bool hasAlphaCoverage = candidate.mAlphaMode == kAlphaModeOpaque ||
            ( candidate.mAlphaMode == kAlphaModeMask ? candidate.mAlpha >= candidate.mCutoff : HashFloat( ray.Origin, ray.Direction, hit.mDistance ) < candidate.mAlpha );
        if ( hasAlphaCoverage && candidate.mMaterial == entry.mMaterial ) {
            ++count;
            if ( reservoir.Uniform() * count < 1.0 ) {
                exit = candidate;
            }
        }
        ray.TMin = NextFloat( hit.mDistance, true );
        if ( ray.TMin >= ray.TMax ) {
            break;
        }
        if ( crossing == kBssrdfProbeCrossingLimit - 1u ) {
            return false;
        }
    }
    if ( count == 0 ) {
        return false;
    }

    float3 delta = exit.mPosition - entry.mPosition;
    float distance = length( delta );
    float3 local = ToLocal( delta, entry.mNormal );
    float3 normal = abs( ToLocal( exit.mGeometricNormal, entry.mNormal ) );
    float3 projected = sqrt( max( float3( 0 ), dot( local, local ) - local * local ) );
    float pdf = 0.0;
    SampledSpectrum profile = SampledSpectrum( 0 );
    for ( uint c = 0; c < channelCount; ++c ) {
        BssrdfChannel candidate = MakeBssrdfChannel( entry, c, lambda );
        if ( distance <= SampleTabulatedBssrdfRadius( entry, candidate, kBssrdfProbeQuantile ) ) {
            pdf += ( kBssrdfTangentAxisProbability * normal.x * EvaluateTabulatedBssrdfProfile( entry, candidate, projected.x, true ) +
                     kBssrdfTangentAxisProbability * normal.y * EvaluateTabulatedBssrdfProfile( entry, candidate, projected.y, true ) +
                     kBssrdfNormalAxisProbability * normal.z * EvaluateTabulatedBssrdfProfile( entry, candidate, projected.z, true ) ) / float( channelCount );
        }
        profile[c] = EvaluateTabulatedBssrdfProfile( entry, candidate, distance, false );
    }
    if ( pdf <= 0.0 ) {
        return false;
    }
    // Spectral lanes carry their own wavelengths' profiles; RGB channels become a spectrum as colours do.
    weight = isSpectral ? profile * float( count ) / pdf : lambda.Unbounded( profile.xyz * float( count ) / pdf );
    exit.mIsSubsurfaceExit = true;
    return true;
}
