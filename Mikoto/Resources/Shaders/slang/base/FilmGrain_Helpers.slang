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

#ifndef MIKOTO_FILM_GRAIN_HELPERS
#define MIKOTO_FILM_GRAIN_HELPERS

#include "Luminance.slang"

// Newson, Faraj, Delon, Galerne, "Realistic Film Grain Rendering", IPOL 2017:
// https://www.ipol.im/pub/art/2017/192/article_lr.pdf
// Equations (1)-(2), (5) and Algorithm 2: Poisson-distributed discs, lognormal
// radii, repeatable cell seeds and Gaussian Monte Carlo reconstruction.
// Runtime adaptation: intensity is locally homogeneous across the grain
// footprint; radii truncate at three lognormal sigmas and sampling is bounded.
// Blend the zero-mean coverage residual to retain the scene's average brightness.
// This is an independent shader implementation of the model, not IPOL source.
struct FilmGrainData {
    float4 mShape;// amplitude, mean radius pixels, relative radius sigma, filter sigma pixels.
    float4 mSampling;// chromaticity, frames/sec, reconstruction samples, bit-cast uint seed.
};

static const uint kFilmGrainMaxCellGrains = 32;
static const uint kFilmGrainMaxSamples = 32;
static const float kFilmGrainRadiusSigmaCutoff = 3.0;
static const float kFilmGrainPi = 3.14159265358979323846;

// lowbias32 integer hash (Chris Wellons).
uint FilmGrainHash( uint value ) {
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;

    return value ^ ( value >> 16 );
}

// Uniform in ( 0, 1 ) from the top 24 bits of a Weyl-stepped hash; never exactly 0 or 1.
float GetFilmGrainUniform( inout uint state ) {
    state = FilmGrainHash( state + 0x9e3779b9u );

    return ( float( state >> 8 ) + 0.5 ) / 16777216.0;
}

// Box-Muller: two independent standard normals from two uniforms,
// ( sqrt( -2 ln u1 ) cos( 2 pi u2 ), sqrt( -2 ln u1 ) sin( 2 pi u2 ) ).
float2 GetFilmGrainGaussian( inout uint state ) {
    float radius = sqrt( -2.0 * log( GetFilmGrainUniform( state ) ) );
    float angle = 2.0 * kFilmGrainPi * GetFilmGrainUniform( state );

    return radius * float2( cos( angle ), sin( angle ) );
}

// Boolean model coverage at one point: 1 when any grain disc covers it.
//
// Radii are lognormal with mean r and relative deviation s. Matching those moments:
//
//   sigma^2 = ln( 1 + s^2 ),   mu = ln r - sigma^2 / 2,   E[ pi R^2 ] = pi r^2 ( 1 + s^2 )
//
// For grey level u the coverage probability must equal u, so ( Eq. 5 ) the Poisson
// intensity per cell of side delta is
//
//   lambda = -ln( 1 - u ) delta^2 / E[ pi R^2 ]
//
// u = 1 would need infinite intensity; exact black and white bypass the model.
float GetBooleanFilmCoverage( float2 pixel, float intensity, FilmGrainData settings, uint seed ) {
    float meanRadius = settings.mShape.y;
    float radiusVariance = settings.mShape.z * settings.mShape.z;
    float logSigma = sqrt( log( 1.0 + radiusVariance ) );
    float logMean = log( meanRadius ) - 0.5 * logSigma * logSigma;
    float maximumRadius = exp( logMean + kFilmGrainRadiusSigmaCutoff * logSigma );

    float cellSize = meanRadius;
    float expectedArea = kFilmGrainPi * meanRadius * meanRadius * ( 1.0 + radiusVariance );
    float lambda = -log( 1.0 - intensity ) * cellSize * cellSize / expectedArea;

    int reach = int( ceil( maximumRadius / cellSize ) );
    int2 cell = int2( floor( pixel / cellSize ) );

    for ( int y = -reach; y <= reach; ++y ) {
        for ( int x = -reach; x <= reach; ++x ) {
            int2 neighbor = cell + int2( x, y );
            // A disc cannot reach the reconstruction point when even the
            // nearest point of its cell lies outside the maximum radius.
            // Cell seeds are independent, so skipping these cells preserves
            // every random stream and the resulting grain image exactly.
            float2 nearest = clamp( pixel, float2( neighbor ) * cellSize, ( float2( neighbor ) + 1.0 ) * cellSize );
            float2 minimumOffset = nearest - pixel;
            if ( dot( minimumOffset, minimumOffset ) > maximumRadius * maximumRadius ) {
                continue;
            }

            uint state = FilmGrainHash( asuint( neighbor.x ) ^ FilmGrainHash( asuint( neighbor.y ) ) ^ seed );
            // Exponential arrival times generate a Poisson count without a
            // luminance-indexed lookup texture. For supported u, lambda < 3.
            float arrival = 0.0;
            for ( uint grain = 0; grain < kFilmGrainMaxCellGrains; ++grain ) {
                arrival -= log( GetFilmGrainUniform( state ) );
                if ( arrival >= lambda ) {
                    break;
                }

                float2 center = ( float2( neighbor ) + float2( GetFilmGrainUniform( state ), GetFilmGrainUniform( state ) ) ) * cellSize;
                float radius = min( exp( logMean + logSigma * GetFilmGrainGaussian( state ).x ), maximumRadius );
                if ( dot( center - pixel, center - pixel ) <= radius * radius ) {
                    return 1.0;
                }
            }
        }
    }

    return 0.0;
}

// Monte Carlo reconstruction ( Algorithm 2 ): average the coverage over Gaussian offsets of
// the filter sigma, then subtract the grey level so the residual is zero-mean:
//
//   residual = ( 1 / N ) sum( coverage( x + sigma g_k ) ) - u
float GetFilmGrainResidual( float2 pixel, float intensity, FilmGrainData settings, uint seed ) {
    if ( intensity <= 0.0001 || intensity >= 0.9999 ) {
        return 0.0;
    }

    uint samples = clamp( uint( settings.mSampling.z ), 1u, kFilmGrainMaxSamples );
    float coverage = 0.0;

    // Shared reconstruction offsets preserve spatial correlation between pixels.
    // Only the emulsion seed changes at the configured film frame rate.
    uint state = FilmGrainHash( seed );
    for ( uint sample = 0; sample < samples; ++sample ) {
        float2 point = pixel + GetFilmGrainGaussian( state ) * settings.mShape.w;
        coverage += GetBooleanFilmCoverage( point, intensity, settings, seed );
    }

    return coverage / samples - intensity;
}

// color' = max( color + amplitude * scale * residual, 0 ), where the residual is a
// luminance grain lerped towards independent per-channel grains by the chromaticity.
float3 ApplyBooleanFilmGrain( float3 color, float2 pixel, float elapsedSeconds, FilmGrainData settings ) {
    if ( settings.mShape.x == 0.0 ) {
        return color;
    }

    uint frame = uint( floor( elapsedSeconds * settings.mSampling.y ) );
    uint seed = FilmGrainHash( asuint( settings.mSampling.w ) ^ frame );

    // Display color is already [0,1]. HDR before-tone materials use a bounded
    // intensity and a relative residual, preserving HDR headroom.
    float scale = max( 1.0, max( color.r, max( color.g, color.b ) ) );
    float3 intensity = saturate( color / scale );
    float grey = GetLuminance( intensity );

    float3 residual = GetFilmGrainResidual( pixel, grey, settings, seed ).xxx;
    if ( settings.mSampling.x > 0 ) {
        float3 layers;
        layers.r = GetFilmGrainResidual( pixel, intensity.r, settings, seed ^ 0x68bc21ebu );
        layers.g = GetFilmGrainResidual( pixel, intensity.g, settings, seed ^ 0x02e5be93u );
        layers.b = GetFilmGrainResidual( pixel, intensity.b, settings, seed ^ 0x967a889bu );
        residual = lerp( residual, layers, settings.mSampling.x );
    }

    return max( color + residual * settings.mShape.x * scale, 0.0 );
}

#endif
