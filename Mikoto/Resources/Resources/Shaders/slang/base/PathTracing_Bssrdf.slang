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

float4 GetBssrdfTableEntry( Surface surface, uint index, bool isCumulativeDistribution = false ) {
    return LoadBufferValue<float4>( Parameters.mData, surface.mProfile + ( index + ( isCumulativeDistribution ? BSSRDF_SAMPLES : 0 ) ) * sizeof( float4 ) );
}

// Sample a diffusion-profile radius from the uploaded table. The returned radius determines
// where to probe for a possible subsurface exit.
float SampleTabulatedBssrdfRadius( Surface surface, uint channel, float sample ) {
    float extinction = surface.mAbsorption[channel] + surface.mScattering[channel];
    float total = GetBssrdfTableEntry( surface, BSSRDF_SAMPLES - 1, true )[channel + 1];
    if ( extinction <= 0.0 || total <= 0.0 ) {
        return 0.0;
    }
    float target = sample * total;
    uint low = 0;
    uint high = BSSRDF_SAMPLES - 2;
    while ( low < high ) {
        uint mid = ( low + high + 1 ) / 2;
        if ( GetBssrdfTableEntry( surface, mid, true )[channel + 1] <= target ) {
            low = mid;
        }
        else {
            high = mid - 1;
        }
    }

    float4 a = GetBssrdfTableEntry( surface, low );
    float4 b = GetBssrdfTableEntry( surface, low + 1 );
    float area = ( target - GetBssrdfTableEntry( surface, low, true )[channel + 1] ) / ( b.x - a.x );
    float start = a[channel + 1];
    float slope = b[channel + 1] - start;
    float denominator = start + sqrt( max( 0.0, start * start + 2.0 * slope * area ) );
    float t = denominator > 0.0 ? 2.0 * area / denominator : 0.0;
    return lerp( a.x, b.x, saturate( t ) ) / extinction;
}

float EvaluateTabulatedBssrdfProfile( Surface surface, uint channel, float radius, bool shouldNormalizeAsPDF ) {
    float extinction = surface.mAbsorption[channel] + surface.mScattering[channel];
    float optical = radius * extinction;
    if ( extinction <= 0.0 || optical > GetBssrdfTableEntry( surface, BSSRDF_SAMPLES - 1 ).x ) {
        return 0.0;
    }
    uint low = 0;
    uint high = BSSRDF_SAMPLES - 2;
    while ( low < high ) {
        uint mid = ( low + high + 1 ) / 2;
        if ( GetBssrdfTableEntry( surface, mid ).x <= optical ) {
            low = mid;
        }
        else {
            high = mid - 1;
        }
    }
    float4 a = GetBssrdfTableEntry( surface, low );
    float4 b = GetBssrdfTableEntry( surface, low + 1 );
    float value = lerp( a[channel + 1], b[channel + 1], ( optical - a.x ) / ( b.x - a.x ) );
    // The first interval has profile(0)=0, so its area density has this finite limit.
    value = optical > 0.0 ? value / ( 2.0 * PI * optical ) : b[channel + 1] / ( 2.0 * PI * b.x );
    if ( shouldNormalizeAsPDF ) {
        float total = GetBssrdfTableEntry( surface, BSSRDF_SAMPLES - 1, true )[channel + 1];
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

// Finds where light that entered at `entry` leaves the object (PBRT's probe-ray
// BSSRDF sampling): sample a radius r from the diffusion profile and a projection
// axis, cast a probe through the disk of radius r and pick one crossing. The exit
// is weighted by
//
//   S( r ) / ( pdf( r ) * P( axis ) * P( crossing ) )
//
// and transport resumes from the exit with the normalized Fresnel exit lobe.
bool SampleBssrdf( Surface entry, inout uint random, out Surface exit, out float3 weight ) {
    exit = ( Surface )0;
    weight = float3( 0 );
    uint channel = min( uint( SamplePCG1D( random ) * float( kRgbChannelCount ) ), kRgbChannelCount - 1u );
    float choose = SamplePCG1D( random );
    float3 tangent = Tangent( entry.mNormal );
    float3 bitangent = cross( entry.mNormal, tangent );
    float3 axis = choose < kBssrdfTangentAxisProbability ? tangent : choose < ( 1.0 - kBssrdfNormalAxisProbability ) ? bitangent : entry.mNormal;
    float radius = SampleTabulatedBssrdfRadius( entry, channel, SamplePCG1D( random ) );
    float maximum = SampleTabulatedBssrdfRadius( entry, channel, kBssrdfProbeQuantile );
    if ( maximum <= 0.0 || radius >= maximum ) {
        return false;
    }
    float phi = 2.0 * PI * SamplePCG1D( random );
    float halfLength = sqrt( maximum * maximum - radius * radius );
    float3 start = entry.mPosition + ToWorld( float3( radius * cos( phi ), radius * sin( phi ), -halfLength ), axis );
    RayDesc ray = { start, 0.0, axis, 2.0 * halfLength };

    // Raw geometry hits preserve outward normals and include both sides of a closed mesh.
    // A reservoir avoids storing a variable-length list of intersected surface points.
    uint count = 0;
    for ( uint crossing = 0; crossing < kBssrdfProbeCrossingLimit; ++crossing ) {
        Hit hit = ( Hit )0;
        hit.mDistance = -1.0;
        TraceRay( LoadRayScene( Parameters.mSceneIndex ), RAY_FLAG_NONE, RAY_ALL_INSTANCES, kSurfaceHitGroupOffset, kGeometryHitGroupStride, kSurfaceMissShaderIndex, ray, hit );
        if ( hit.mDistance < 0.0 ) {
            break;
        }
        Surface candidate = EvaluateSurface( hit.mInstance, hit.mTriangle, hit.mBarycentrics );
        bool hasAlphaCoverage = candidate.mAlphaMode == kAlphaModeOpaque ||
            ( candidate.mAlphaMode == kAlphaModeMask ? candidate.mAlpha >= candidate.mCutoff : SamplePCG1D( random ) < candidate.mAlpha );
        if ( hasAlphaCoverage && candidate.mMaterial == entry.mMaterial ) {
            ++count;
            if ( SamplePCG1D( random ) * count < 1.0 ) {
                exit = candidate;
                exit.mPosition = hit.mPosition;
                exit.mPositionError = hit.mPositionError;
                exit.mGeometricNormal = hit.mGeometricNormal;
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
    for ( uint c = 0; c < kRgbChannelCount; ++c ) {
        if ( distance <= SampleTabulatedBssrdfRadius( entry, c, kBssrdfProbeQuantile ) ) {
            pdf += ( kBssrdfTangentAxisProbability * normal.x * EvaluateTabulatedBssrdfProfile( entry, c, projected.x, true ) +
                     kBssrdfTangentAxisProbability * normal.y * EvaluateTabulatedBssrdfProfile( entry, c, projected.y, true ) +
                     kBssrdfNormalAxisProbability * normal.z * EvaluateTabulatedBssrdfProfile( entry, c, projected.z, true ) ) / float( kRgbChannelCount );
        }
        weight[c] = EvaluateTabulatedBssrdfProfile( entry, c, distance, false );
    }
    if ( pdf <= 0.0 ) {
        return false;
    }
    weight *= float( count ) / pdf;
    exit.mIsSubsurfaceExit = true;
    return true;
}
