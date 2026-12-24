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

// Lateral chromatic aberration, integrated over the spectrum. A simple lens bends short wavelengths
// more than long ones, so each wavelength's image is scaled about the optical axis ( the frame's
// centre ) by a slightly different magnification. The fringe grows with the distance from the
// centre, and every wavelength keeps a sharp image of its own, so an edge spreads into a smooth
// rainbow rather than three separate copies.
//
// Each of kChromaticAberrationSamples wavelengths λ_i, spread evenly over the visible band, reads
// the image displaced radially by
//
//   d_i = w · D( λ_i ),   D( λ ) = ( 1/λ_ref² − 1/λ² ) / ( 1/λ_short² − 1/λ_long² )
//
// D follows Cauchy's dispersion, n( λ ) = A + B/λ²: a thin lens's power, and so its magnification
// change, is proportional to n − 1. D is zero at λ_ref ( green stays in place ), negative for blue
// ( pulled towards the centre ), positive for red ( pushed outwards ), and spans 1 across the band,
// so w is the whole fringe's width. w grows linearly with the field height h ( 0 at the centre, 1 at
// a corner ) past a start offset s:  w = width · saturate( ( h − s ) / ( 1 − s ) ).
//
// Each sample adds its colour weighted by the RGB the wavelength looks like: the CIE 1931 colour
// matching functions ( Wyman, Sloan and Shirley's fit ) taken to linear Rec.709, negative lobes
// dropped. Every channel is divided by its weights' sum, so a flat region keeps its colour exactly
// and the effect only moves light around.
//
// https://en.wikipedia.org/wiki/Cauchy%27s_equation
// https://jcgt.org/published/0002/02/01/ ( Simple Analytic Approximations to the CIE XYZ Color Matching Functions )

#pragma once

static const uint kChromaticAberrationSamples = 16;
static const float kChromaticAberrationShortest = 400.0;// nm
static const float kChromaticAberrationLongest = 700.0;
static const float kChromaticAberrationReference = 550.0;
static const float kChromaticAberrationPercent = 0.01;

// Where an aberrated image is read: implemented by each pass over its own textures.
interface IChromaticAberrationSource {
    float3 Sample( float2 uv );
};

// One side of a piecewise Gaussian lobe: g( λ ) = exp( −½ ( ( λ − μ ) / σ )² ), σ = σ₁ below μ, σ₂ above.
float ChromaticAberrationLobe( float wavelength, float mean, float below, float above ) {
    float t = ( wavelength - mean ) / ( wavelength < mean ? below : above );
    return exp( -0.5 * t * t );
}

// The CIE 1931 2° observer, Wyman, Sloan and Shirley's multi-lobe fit ( 2013, table 1 ).
float3 GetChromaticAberrationXyz( float wavelength ) {
    float x = 1.056 * ChromaticAberrationLobe( wavelength, 599.8, 37.9, 31.0 ) + 0.362 * ChromaticAberrationLobe( wavelength, 442.0, 16.0, 26.7 ) -
              0.065 * ChromaticAberrationLobe( wavelength, 501.1, 20.4, 26.2 );
    float y = 0.821 * ChromaticAberrationLobe( wavelength, 568.8, 46.9, 40.5 ) + 0.286 * ChromaticAberrationLobe( wavelength, 530.9, 16.3, 31.1 );
    float z = 1.217 * ChromaticAberrationLobe( wavelength, 437.0, 11.8, 36.0 ) + 0.681 * ChromaticAberrationLobe( wavelength, 459.0, 26.0, 13.8 );
    return float3( x, y, z );
}

// XYZ to linear Rec.709 ( D65 ), the working space's primaries.
float3 GetChromaticAberrationWeight( float wavelength ) {
    float3 xyz = GetChromaticAberrationXyz( wavelength );
    float3 rgb = float3( dot( float3( 3.2404542, -1.5371385, -0.4985314 ), xyz ),
                         dot( float3( -0.9692660, 1.8760108, 0.0415560 ), xyz ),
                         dot( float3( 0.0556434, -0.2040259, 1.0572252 ), xyz ) );
    return max( rgb, 0.0 );
}

float GetChromaticAberrationDispersion( float wavelength ) {
    float reference = 1.0 / ( kChromaticAberrationReference * kChromaticAberrationReference );
    float span = 1.0 / ( kChromaticAberrationShortest * kChromaticAberrationShortest ) - 1.0 / ( kChromaticAberrationLongest * kChromaticAberrationLongest );
    return ( reference - 1.0 / ( wavelength * wavelength ) ) / span;
}

// The whole fringe as a displacement in UV: radial, width percent of the half-diagonal wide at a
// corner, measured in pixels so it stays round on any aspect ratio.
float2 GetChromaticAberrationFringe( float2 uv, float2 dimensions, float widthPercent, float startOffset ) {
    float2 fromCentre = ( uv - 0.5 ) * dimensions;
    float halfDiagonal = 0.5 * length( dimensions );
    float distance = length( fromCentre );
    float field = distance / halfDiagonal;
    float ramp = saturate( ( field - startOffset ) / max( 1.0 - startOffset, 1e-4 ) );

    if ( distance <= 0.0 || ramp <= 0.0 ) {
        return 0.0;
    }

    float width = widthPercent * kChromaticAberrationPercent * halfDiagonal * ramp;
    return fromCentre / distance * width / dimensions;
}

// The source as the lens shows it at uv. A zero width reads the source once.
float3 SampleChromaticAberration<Source : IChromaticAberrationSource>( Source source, float2 uv, float2 dimensions, float widthPercent, float startOffset ) {
    float2 fringe = GetChromaticAberrationFringe( uv, dimensions, widthPercent, startOffset );

    if ( all( fringe == 0.0 ) ) {
        return source.Sample( uv );
    }

    float3 sum = 0.0;
    float3 weights = 0.0;

    [unroll]
    for ( uint index = 0; index < kChromaticAberrationSamples; ++index ) {
        float wavelength = lerp( kChromaticAberrationShortest, kChromaticAberrationLongest, ( float( index ) + 0.5 ) / float( kChromaticAberrationSamples ) );
        float3 weight = GetChromaticAberrationWeight( wavelength );
        sum += weight * source.Sample( uv + fringe * GetChromaticAberrationDispersion( wavelength ) );
        weights += weight;
    }

    return sum / weights;
}
