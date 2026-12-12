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

// Spectral transport after PBRT v4, chapter 4. A path carries radiance at four wavelengths
// ( SampledWavelengths, 4.5.4 ), drawn once per camera sample with the visible-range importance
// density of 5.4.2. Every colour the engine authors in linear sRGB becomes a spectrum through
// Jakob and Hanika's sigmoid polynomials ( 4.6.6 ):
//
//   s( lambda ) = S( c0 lambda^2 + c1 lambda + c2 ),   S( x ) = 1/2 + x / ( 2 sqrt( 1 + x^2 ) )
//
// with ( c0, c1, c2 ) looked up from a table indexed by the colour ( RgbToSpectrumTable_Comp
// builds it on the GPU ). Three kinds of spectra follow PBRT ( 4.6.3 ):
//
//   albedo       s( lambda )                       reflectances in [ 0, 1 ]
//   unbounded    2 m s( lambda ),  s for rgb / 2m  coefficients, m = max( r, g, b )
//   illuminant   2 m s( lambda ) D65( lambda )     emitters, scaled to unit luminance
//
// The film ( 5.4.2, PixelSensor with the CIE 1931 matching functions ) turns a path's spectral
// radiance back into linear sRGB, so tone mapping and the denoisers keep receiving RGB:
//
//   XYZ = 1/n sum_i xyz_bar( lambda_i ) L( lambda_i ) / p( lambda_i ),   rgb = M_XYZ->sRGB XYZ
//
// RGB rendering, kept for comparison, runs through the same code: its "wavelengths" are the
// three sRGB primaries, conversions are the identity, and the fourth lane repeats green. Every
// lane-wise operation then keeps lane 3 equal to lane 1, so maxima and zero tests over four lanes
// stay those of RGB; averages weight the lanes with AverageWeights().

#pragma once

#include "../base/BufferReference.slang"

// PBRT's NSpectrumSamples: the lanes of a SampledSpectrum.
static const uint kSpectrumSamples = 4;

// Radiance, throughput and reflectance at the path's wavelengths ( PBRT SampledSpectrum, 4.5.4 ).
typealias SampledSpectrum = float4;

// The visible range PBRT samples and integrates over ( 4.4.1 ), in nm.
static const float kVisibleLambdaMin = 360.0;
static const float kVisibleLambdaMax = 830.0;

// The CIE tables the conversions use: 5 nm steps over the visible range ( 95 samples ), as in
// Jakob and Hanika's optimizer.
static const uint kCieTableSamples = 95;
static const float kCieTableSpacing = 5.0;

// The RGB-to-spectrum table: kRgbToSpectrumResolution^3 cells for each of the three possible
// largest components, three sigmoid coefficients per cell ( PBRT RGBToSpectrumTable, 4.6.6 ).
static const uint kRgbToSpectrumResolution = 64;
static const uint kRgbToSpectrumCells = 3 * kRgbToSpectrumResolution * kRgbToSpectrumResolution * kRgbToSpectrumResolution;
static const uint kSigmoidCoefficientCount = 3;

// Byte layout of the table buffer: the coefficients ( float3 per cell ), then per CIE sample
// float4( x_bar, y_bar, z_bar, D65 ) with D65 scaled to unit luminance.
static const uint kRgbToSpectrumCoefficientBytes = kRgbToSpectrumCells * kSigmoidCoefficientCount * 4;
static const uint kRgbToSpectrumCieOffset = kRgbToSpectrumCoefficientBytes;
static const uint kRgbToSpectrumTableBytes = kRgbToSpectrumCieOffset + kCieTableSamples * 16;

// SampleVisibleWavelengths and VisibleWavelengthsPDF ( 5.4.2 ): PBRT's fit of a density close
// to the luminance response,
//
//   p( lambda ) = A / cosh^2( B ( lambda - lambda_c ) ),   lambda( u ) = lambda_c - atanh( C - D u ) / B
//
// normalized over [ 360, 830 ] nm.
static const float kVisibleCenter = 538.0;
static const float kVisiblePdfScale = 0.0039398042;
static const float kVisiblePdfSlope = 0.0072;
static const float kVisibleInverseSlope = 138.888889;
static const float kVisibleSampleOffset = 0.85691062;
static const float kVisibleSampleScale = 1.82750197;

// XYZ to linear sRGB ( D65 white ), the matrix the table was fitted with.
static const float3 kXyzToSrgbRow0 = float3( 3.240479, -1.537150, -0.498535 );
static const float3 kXyzToSrgbRow1 = float3( -0.969256, 1.875991, 0.041556 );
static const float3 kXyzToSrgbRow2 = float3( 0.055648, -0.204043, 1.057311 );

// RGB lanes average three channels; the fourth repeats green and has no weight.
static const float4 kRgbAverageWeights = float4( 1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0, 0.0 );
static const float4 kSpectralAverageWeights = float4( 1.0 / float( kSpectrumSamples ) );

// RGB colours whose largest component is below this are black.
static const float kMinSpectrumScale = 1e-12;

// The largest lane. Also correct for RGB lanes, whose fourth repeats the second.
float MaxComponent( SampledSpectrum value ) {
    return max( max( value.x, value.y ), max( value.z, value.w ) );
}

// An RGB triple as RGB lanes: green fills the fourth.
SampledSpectrum RgbLanes( float3 rgb ) {
    return SampledSpectrum( rgb, rgb.y );
}

// The sigmoid S( x ) = 1/2 + x / ( 2 sqrt( 1 + x^2 ) ). For |x| > 1 it is evaluated as
// 1/2 + sign( x ) / ( 2 sqrt( 1 + 1 / x^2 ) ), which stays finite for huge or infinite x
// ( the uniform colours 0 and 1 have c2 = -inf and +inf ).
float SigmoidOfPolynomial( float x ) {
    float ratio = abs( x ) > 1.0 ? sign( x ) * rsqrt( 1.0 + 1.0 / ( x * x ) ) : x * rsqrt( 1.0 + x * x );
    return 0.5 + 0.5 * ratio;
}

/** RGBSigmoidPolynomial ( 4.6.6 ) at each lane: S( ( c0 lambda + c1 ) lambda + c2 ), lambda in nm. */
SampledSpectrum EvaluateSigmoidPolynomial( float3 c, float4 lambda ) {
    float4 x = ( c.x * lambda + c.y ) * lambda + c.z;
    return SampledSpectrum( SigmoidOfPolynomial( x.x ), SigmoidOfPolynomial( x.y ), SigmoidOfPolynomial( x.z ), SigmoidOfPolynomial( x.w ) );
}

// The table's brightness nodes z_k = smoothstep( smoothstep( k / ( res - 1 ) ) ), denser near
// black and white, where the fit changes fastest.
float SmoothStepUnit( float x ) {
    return x * x * ( 3.0 - 2.0 * x );
}

float RgbToSpectrumNode( uint k ) {
    return SmoothStepUnit( SmoothStepUnit( float( k ) / float( kRgbToSpectrumResolution - 1 ) ) );
}

// The inverse of smoothstep on [ 0, 1 ]: x = 1/2 - sin( asin( 1 - 2 y ) / 3 ).
float InverseSmoothStepUnit( float y ) {
    return 0.5 - sin( asin( clamp( 1.0 - 2.0 * y, -1.0, 1.0 ) ) / 3.0 );
}

float3 LoadSigmoidCoefficients( uint64_t table, uint maxComponent, uint z, uint y, uint x ) {
    uint cell = ( ( maxComponent * kRgbToSpectrumResolution + z ) * kRgbToSpectrumResolution + y ) * kRgbToSpectrumResolution + x;
    return LoadBufferFloat3( table, cell * kSigmoidCoefficientCount * 4 );
}

/** RGBToSpectrumTable::operator() ( 4.6.6 ): the sigmoid coefficients of a colour in [ 0, 1 ]^3.
 *  The largest component m picks the table and is its z coordinate; the other two, divided by m,
 *  are x and y. The coefficients are interpolated trilinearly. Grey has a closed form,
 *  c = ( 0, 0, ( v - 1/2 ) / sqrt( v ( 1 - v ) ) ). */
float3 GetSigmoidCoefficients( uint64_t table, float3 rgb ) {
    rgb = saturate( rgb );

    if ( rgb.x == rgb.y && rgb.y == rgb.z ) {
        float v = rgb.x;
        return float3( 0.0, 0.0, ( v - 0.5 ) / sqrt( v * ( 1.0 - v ) ) );
    }

    uint maxComponent = rgb.x > rgb.y ? ( rgb.x > rgb.z ? 0u : 2u ) : ( rgb.y > rgb.z ? 1u : 2u );
    float z = rgb[maxComponent];
    float scale = float( kRgbToSpectrumResolution - 1 ) / z;
    float x = rgb[( maxComponent + 1u ) % 3u] * scale;
    float y = rgb[( maxComponent + 2u ) % 3u] * scale;

    uint xi = min( uint( x ), kRgbToSpectrumResolution - 2u );
    uint yi = min( uint( y ), kRgbToSpectrumResolution - 2u );

    // FindInterval over the nodes, through the closed-form inverse; one step fixes rounding.
    float nodePosition = InverseSmoothStepUnit( InverseSmoothStepUnit( z ) ) * float( kRgbToSpectrumResolution - 1 );
    uint zi = min( uint( max( nodePosition, 0.0 ) ), kRgbToSpectrumResolution - 2u );
    zi = zi > 0 && RgbToSpectrumNode( zi ) > z ? zi - 1u : zi;
    zi = zi < kRgbToSpectrumResolution - 2u && RgbToSpectrumNode( zi + 1u ) < z ? zi + 1u : zi;

    float dx = x - float( xi );
    float dy = y - float( yi );
    float z0 = RgbToSpectrumNode( zi );
    float dz = ( z - z0 ) / ( RgbToSpectrumNode( zi + 1u ) - z0 );

    float3 c00 = lerp( LoadSigmoidCoefficients( table, maxComponent, zi, yi, xi ), LoadSigmoidCoefficients( table, maxComponent, zi, yi, xi + 1u ), dx );
    float3 c10 = lerp( LoadSigmoidCoefficients( table, maxComponent, zi, yi + 1u, xi ), LoadSigmoidCoefficients( table, maxComponent, zi, yi + 1u, xi + 1u ), dx );
    float3 c01 = lerp( LoadSigmoidCoefficients( table, maxComponent, zi + 1u, yi, xi ), LoadSigmoidCoefficients( table, maxComponent, zi + 1u, yi, xi + 1u ), dx );
    float3 c11 = lerp( LoadSigmoidCoefficients( table, maxComponent, zi + 1u, yi + 1u, xi ), LoadSigmoidCoefficients( table, maxComponent, zi + 1u, yi + 1u, xi + 1u ), dx );
    return lerp( lerp( c00, c10, dy ), lerp( c01, c11, dy ), dz );
}

// One CIE sample row: float4( x_bar, y_bar, z_bar, D65 ).
float4 LoadCieRow( uint64_t table, uint index ) {
    return LoadBufferValue<float4>( table, kRgbToSpectrumCieOffset + index * 16 );
}

// The CIE rows linearly interpolated at lambda ( Jakob and Hanika's cie_interp ).
float4 SampleCieTable( uint64_t table, float lambda ) {
    float position = clamp( ( lambda - kVisibleLambdaMin ) / kCieTableSpacing, 0.0, float( kCieTableSamples - 1 ) );
    uint index = min( uint( position ), kCieTableSamples - 2u );
    return lerp( LoadCieRow( table, index ), LoadCieRow( table, index + 1u ), position - float( index ) );
}

// atanh( x ) = 1/2 ln( ( 1 + x ) / ( 1 - x ) ).
float InverseHyperbolicTangent( float x ) {
    return 0.5 * log( ( 1.0 + x ) / ( 1.0 - x ) );
}

float VisibleWavelengthsPDF( float lambda ) {
    if ( lambda < kVisibleLambdaMin || lambda > kVisibleLambdaMax ) {
        return 0.0;
    }

    float c = cosh( kVisiblePdfSlope * ( lambda - kVisibleCenter ) );
    return kVisiblePdfScale / ( c * c );
}

float SampleVisibleWavelength( float u ) {
    return kVisibleCenter - kVisibleInverseSlope * InverseHyperbolicTangent( kVisibleSampleOffset - kVisibleSampleScale * u );
}

/** The wavelengths a path carries ( PBRT SampledWavelengths, 4.5.4 ), with what converts colours
 *  at them: the table address ( zero for RGB rendering ) and D65 at each lane. */
struct SampledWavelengths {
    float4 mLambda;
    float4 mPdf;
    float4 mIlluminant;
    uint64_t mTable;

    bool IsSpectral() {
        return mTable != 0;
    }

    float4 AverageWeights() {
        return IsSpectral() ? kSpectralAverageWeights : kRgbAverageWeights;
    }

    // SampledSpectrum::Average ( 4.5.4 ).
    float Average( SampledSpectrum value ) {
        return dot( value, AverageWeights() );
    }

    /** RGBAlbedoSpectrum ( 4.6.3 ): a reflectance in [ 0, 1 ]. */
    // Out of line ( see the note on inlining in PathTracing_Common.slang ).
    [noinline]
    SampledSpectrum Albedo( float3 rgb ) {
        if ( !IsSpectral() ) {
            return RgbLanes( rgb );
        }

        return EvaluateSigmoidPolynomial( GetSigmoidCoefficients( mTable, rgb ), mLambda );
    }

    /** RGBUnboundedSpectrum ( 4.6.3 ): 2 m s( lambda ), s fitted to rgb / 2m, m = max( r, g, b ).
     *  Never above 2 m, which bounds media majorants. */
    // Out of line ( see the note on inlining in PathTracing_Common.slang ).
    [noinline]
    SampledSpectrum Unbounded( float3 rgb ) {
        if ( !IsSpectral() ) {
            return RgbLanes( rgb );
        }

        float scale = 2.0 * max( rgb.x, max( rgb.y, rgb.z ) );

        if ( scale <= kMinSpectrumScale ) {
            return SampledSpectrum( 0.0 );
        }

        return scale * EvaluateSigmoidPolynomial( GetSigmoidCoefficients( mTable, max( rgb, 0.0 ) / scale ), mLambda );
    }

    /** RGBIlluminantSpectrum ( 4.6.3 ): the unbounded spectrum times the colour space's
     *  illuminant, so rgb ( 1, 1, 1 ) is D65 at unit luminance and films back to ( 1, 1, 1 ). */
    // Out of line ( see the note on inlining in PathTracing_Common.slang ).
    [noinline]
    SampledSpectrum Illuminant( float3 rgb ) {
        if ( !IsSpectral() ) {
            return RgbLanes( rgb );
        }

        return Unbounded( rgb ) * mIlluminant;
    }

    /** RGBFilm with the CIE 1931 sensor ( 5.4.2 ): the Monte Carlo estimate of XYZ over the lanes,
     *  then linear sRGB. */
    float3 ToRgb( SampledSpectrum radiance ) {
        if ( !IsSpectral() ) {
            return radiance.xyz;
        }

        float3 xyz = float3( 0.0 );

        for ( uint lane = 0; lane < kSpectrumSamples; ++lane ) {
            if ( mPdf[lane] > 0.0 ) {
                xyz += SampleCieTable( mTable, mLambda[lane] ).xyz * ( radiance[lane] / mPdf[lane] );
            }
        }

        xyz /= float( kSpectrumSamples );
        return float3( dot( kXyzToSrgbRow0, xyz ), dot( kXyzToSrgbRow1, xyz ), dot( kXyzToSrgbRow2, xyz ) );
    }
};

// RGB rendering: no wavelengths, colours pass through.
SampledWavelengths RgbWavelengths() {
    SampledWavelengths lambda = ( SampledWavelengths )0;
    return lambda;
}

/** SampledWavelengths::SampleVisible ( 5.4.2 ): one sample u places the hero wavelength; the
 *  others follow at u + i / n ( mod 1 ), stratifying the visible range. */
SampledWavelengths SampleVisibleWavelengths( float u, uint64_t table ) {
    SampledWavelengths lambda = ( SampledWavelengths )0;
    lambda.mTable = table;

    for ( uint lane = 0; lane < kSpectrumSamples; ++lane ) {
        float up = frac( u + float( lane ) / float( kSpectrumSamples ) );
        lambda.mLambda[lane] = SampleVisibleWavelength( up );
        lambda.mPdf[lane] = VisibleWavelengthsPDF( lambda.mLambda[lane] );
        lambda.mIlluminant[lane] = SampleCieTable( table, lambda.mLambda[lane] ).w;
    }

    return lambda;
}
