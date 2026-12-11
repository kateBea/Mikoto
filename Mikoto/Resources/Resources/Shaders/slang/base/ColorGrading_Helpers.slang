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

#ifndef MIKOTO_COLOR_GRADING_HELPERS
#define MIKOTO_COLOR_GRADING_HELPERS

// Filament's correction -> tonal ranges -> ASC CDL -> log contrast -> vibrance/
// saturation ordering, adapted to Mikoto's linear Rec.709 working space rather
// than Filament's Rec.2020 LUT. Evaluated directly for editable per-volume stacks.
// https://github.com/google/filament/blob/main/filament/src/details/ColorGrading.cpp#L2913
// https://github.com/google/filament/blob/main/filament/include/filament/ColorGrading.h
struct ColorCorrectionData {
    float4 mWhiteBalance;// temperature, tint, exposure stops, enabled.
    float4 mRed;
    float4 mGreen;
    float4 mBlue;
};

struct ColorGradingData {
    float4 mSlope;
    float4 mOffset;
    float4 mPower;
    float4 mShadows;
    float4 mMidtones;
    float4 mHighlights;
    float4 mRanges;
    float4 mControls;// contrast, vibrance, saturation, enabled.
};

static const float3 kGradingLuminance = float3( 0.2126, 0.7152, 0.0722 );
static const float kGradingMiddleGrey = 0.18;

// White balance as a von Kries adaptation in CAT16 cone space, following Filament's
// adaptationTransform. The target white is a CIE daylight chromaticity:
//
//   x = 0.3127 - temperature * ( temperature < 0 ? 0.0214 : 0.066 )
//   y = 2.87 x - 3 x^2 - 0.27509507 + 0.066 tint
//
// and each cone response scales by LMS( D65 ) / LMS( white ):
//
//   rgb' = XYZ->RGB * CAT16^-1 * diag( LMS( D65 ) / LMS( white ) ) * CAT16 * RGB->XYZ * rgb
//
// Explicit row matrices match mul( matrix, vector ).
float3 ApplyVonKriesCat16( float3 color, float temperature, float tint ) {
    if ( temperature == 0 && tint == 0 ) {
        return color;
    }

    float x = 0.3127 - temperature * ( temperature < 0 ? 0.0214 : 0.066 );
    float y = 2.87 * x - 3.0 * x * x - 0.27509507 + tint * 0.066;
    float3 white = float3( x, y, 1.0 - x - y ) / y;
    float3 d65 = float3( 0.3127, 0.3290, 0.3583 ) / 0.3290;

    const float3x3 xyzToCat16 = float3x3(
        0.401288, 0.650173, -0.051461,
        -0.250268, 1.204414, 0.045854,
        -0.002079, 0.048952, 0.953127 );
    const float3x3 cat16ToXyz = float3x3(
        1.86206786, -1.01125463, 0.14918677,
        0.38752654, 0.62144744, -0.00897398,
        -0.01584150, -0.03412294, 1.04996444 );
    const float3x3 rgbToXyz = float3x3(
        0.4124564, 0.3575761, 0.1804375,
        0.2126729, 0.7151522, 0.0721750,
        0.0193339, 0.1191920, 0.9503041 );
    const float3x3 xyzToRgb = float3x3(
        3.2404542, -1.5371385, -0.4985314,
        -0.9692660, 1.8760108, 0.0415560,
        0.0556434, -0.2040259, 1.0572252 );

    float3 cones = mul( xyzToCat16, mul( rgbToXyz, color ) );
    cones *= mul( xyzToCat16, d65 ) / mul( xyzToCat16, white );

    return max( mul( xyzToRgb, mul( cat16ToXyz, cones ) ), 0.0 );
}

// Correction stage: exposure in stops, white balance, then the channel mixer
// rgb' = ( dot( rgb, red ), dot( rgb, green ), dot( rgb, blue ) ).
float3 ApplyColorCorrection( float3 color, ColorCorrectionData settings ) {
    if ( settings.mWhiteBalance.w == 0 ) {
        return color;
    }

    color *= exp2( settings.mWhiteBalance.z );
    color = ApplyVonKriesCat16( color, settings.mWhiteBalance.x, settings.mWhiteBalance.y );

    return max( float3( dot( color, settings.mRed.xyz ), dot( color, settings.mGreen.xyz ), dot( color, settings.mBlue.xyz ) ), 0.0 );
}

// ASC CDL in the positive domain: out = max( in * slope + offset, 0 )^power.
// Negative offsets clip at black before the power.
float3 ApplyAscColorDecisionList( float3 color, float3 slope, float3 offset, float3 power ) {
    return pow( max( color * slope + offset, 0.0 ), power );
}

// Grading stage, in order:
//
//   1. Tonal ranges: weights w_s = 1 - smoothstep( r.x, r.y, Y ), w_h = smoothstep( r.z, r.w, Y ),
//      w_m = 1 - w_s - w_h, and rgb *= w_s shadows + w_m midtones + w_h highlights
//   2. ASC CDL
//   3. Log contrast c about middle grey g: rgb' = g * ( rgb / g )^c
//   4. Vibrance v and saturation s: rgb' = lerp( Y, rgb, ( 1 + ( v - 1 )( 1 - sat ) ) s ),
//      where sat = ( max - min ) / max, so low-saturation colours receive more vibrance
//
// Y is Rec. 709 luminance. Neutral controls are the identity.
float3 ApplyColorGrading( float3 color, ColorGradingData settings ) {
    if ( settings.mControls.w == 0 ) {
        return color;
    }

    float luminance = dot( color, kGradingLuminance );
    float shadows = 1.0 - smoothstep( settings.mRanges.x, settings.mRanges.y, luminance );
    float highlights = smoothstep( settings.mRanges.z, settings.mRanges.w, luminance );
    float midtones = 1.0 - shadows - highlights;
    color *= shadows * settings.mShadows.xyz + midtones * settings.mMidtones.xyz + highlights * settings.mHighlights.xyz;

    color = ApplyAscColorDecisionList( color, settings.mSlope.xyz, settings.mOffset.xyz, settings.mPower.xyz );

    if ( settings.mControls.x != 1.0 ) {
        color = select( color > 0.0, kGradingMiddleGrey * exp2( log2( max( color / kGradingMiddleGrey, 1e-6 ) ) * settings.mControls.x ), 0.0 );
    }

    float maximum = max( color.r, max( color.g, color.b ) );
    float minimum = min( color.r, min( color.g, color.b ) );
    float saturation = maximum > 0 ? ( maximum - minimum ) / maximum : 0;
    luminance = dot( color, kGradingLuminance );

    float vibrance = 1.0 + ( settings.mControls.y - 1.0 ) * ( 1.0 - saturation );
    color = lerp( luminance.xxx, color, vibrance * settings.mControls.z );

    return max( color, 0.0 );
}

#endif
