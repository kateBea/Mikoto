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

// The tone mapping of Gran Turismo 7, after the sample that Polyphony Digital published with
// K. Yasutomi, K. Suzuki, H. Uchimura, "Driving Toward Reality: Physically Based Tone Mapping and
// Perceptual Fidelity in Gran Turismo 7", SIGGRAPH 2025:
// https://blog.selfshadow.com/publications/s2025-shading-course/pdi/supplemental/gt7_tone_mapping.cpp
//
//   MIT License
//
//   Copyright (c) 2025 Polyphony Digital Inc.
//
//   Permission is hereby granted, free of charge, to any person obtaining a copy of this software and
//   associated documentation files (the "Software"), to deal in the Software without restriction, including
//   without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
//   copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the
//   following conditions:
//
//   The above copyright notice and this permission notice shall be included in all copies or substantial
//   portions of the Software.
//
//   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT
//   LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO
//   EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
//   IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR
//   THE USE OR OTHER DEALINGS IN THE SOFTWARE.
//
// Every channel goes through a filmic curve on its own, which skews hues where a color gets bright. The
// same color is also worked out in ICtCp, which keeps its hue and only fades it as it nears white. The
// result is a mix of both. Values are in units of 100 nits, in Rec. 2020.

#pragma once

static const float kGt7Unit = 100.0;          // nits
static const float kGt7SdrPeak = 2.5;         // 250 nits, the white of an SDR screen in the paper
static const float kGt7Alpha = 0.25;
static const float kGt7MidPoint = 0.538;
static const float kGt7LinearSection = 0.444;
static const float kGt7ToeStrength = 1.280;
static const float kGt7FadeStart = 0.98;
static const float kGt7FadeEnd = 1.16;
static const float kGt7HueShare = 0.6;        // of the color that keeps its hue

// Middle grey on Mikoto's common grey ( Tonemap_Helpers.slang ).
static const float kGt7GreyScale = 1.517086;

static const float kGt7PqM1 = 0.1593017578125;
static const float kGt7PqM2 = 78.84375;
static const float kGt7PqC1 = 0.8359375;
static const float kGt7PqC2 = 18.8515625;
static const float kGt7PqC3 = 18.6875;
static const float kGt7PqPeak = 10000.0;

float3 Gt7EncodePq( float3 value ) {
    float3 y = pow( max( value, 0.0 ) * kGt7Unit / kGt7PqPeak, kGt7PqM1 );
    return pow( ( kGt7PqC1 + kGt7PqC2 * y ) / ( 1.0 + kGt7PqC3 * y ), kGt7PqM2 );
}

float3 Gt7DecodePq( float3 signal ) {
    float3 n = pow( saturate( signal ), 1.0 / kGt7PqM2 );
    return pow( max( n - kGt7PqC1, 0.0 ) / ( kGt7PqC2 - kGt7PqC3 * n ), 1.0 / kGt7PqM1 ) * kGt7PqPeak / kGt7Unit;
}

float3 Gt7ToICtCp( float3 color ) {
    float3 lms = float3(
        dot( color, float3( 1688.0, 2146.0, 262.0 ) ),
        dot( color, float3( 683.0, 2951.0, 462.0 ) ),
        dot( color, float3( 99.0, 309.0, 3688.0 ) ) ) / 4096.0;
    float3 signal = Gt7EncodePq( lms );
    return float3(
        dot( signal, float3( 2048.0, 2048.0, 0.0 ) ),
        dot( signal, float3( 6610.0, -13613.0, 7003.0 ) ),
        dot( signal, float3( 17933.0, -17390.0, -543.0 ) ) ) / 4096.0;
}

float3 Gt7FromICtCp( float3 value ) {
    float3 lms = Gt7DecodePq( float3(
        value.x + 0.00860904 * value.y + 0.11103 * value.z,
        value.x - 0.00860904 * value.y - 0.11103 * value.z,
        value.x + 0.560031 * value.y - 0.320627 * value.z ) );
    return max( float3(
        dot( lms, float3( 3.43661, -2.50645, 0.0698454 ) ),
        dot( lms, float3( -0.79133, 1.9836, -0.192271 ) ),
        dot( lms, float3( -0.0259499, -0.0989137, 1.12486 ) ) ), 0.0 );
}

// A toe, a straight part, and a shoulder that comes near the peak without ever reaching it.
float Gt7Curve( float x, float peak ) {
    float k = ( kGt7LinearSection - 1.0 ) / ( kGt7Alpha - 1.0 );

    if ( x >= kGt7LinearSection * peak ) {
        return peak * ( kGt7LinearSection + k ) - peak * k * exp( kGt7LinearSection / k - x / ( k * peak ) );
    }

    float straight = smoothstep( 0.0, kGt7MidPoint, x );
    float toe = kGt7MidPoint * pow( max( x, 0.0 ) / kGt7MidPoint, kGt7ToeStrength );
    return lerp( toe, x, straight );
}

/** @p color and the result are Rec. 2020 in units of 100 nits, @p peak is the brightest the screen shows. */
float3 ApplyGranTurismoCurve( float3 color, float peak ) {
    float3 skewed = float3( Gt7Curve( color.r, peak ), Gt7Curve( color.g, peak ), Gt7Curve( color.b, peak ) );
    float3 ucs = Gt7ToICtCp( color );
    float white = Gt7ToICtCp( float3( peak ) ).x;
    float chroma = 1.0 - smoothstep( kGt7FadeStart, kGt7FadeEnd, ucs.x / white );
    float3 kept = Gt7FromICtCp( float3( Gt7ToICtCp( skewed ).x, ucs.yz * chroma ) );
    return min( lerp( skewed, kept, kGt7HueShare ), peak );
}
