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

// The sRGB transfer function ( IEC 61966-2-1 ): piecewise, not a pure gamma.
//
//   decode   c <= 0.04045:     c / 12.92,   otherwise ( ( c + 0.055 ) / 1.055 )^2.4
//   encode   c <= 0.0031308:   c × 12.92,   otherwise 1.055 c^( 1 / 2.4 ) - 0.055

#pragma once

static const float kSrgbSlope = 12.92;
static const float kSrgbOffset = 0.055;
static const float kSrgbExponent = 2.4;
static const float kSrgbEncodedLimit = 0.04045;
static const float kSrgbLinearLimit = 0.0031308;

/** Stored color to linear light. */
float3 DecodeSrgb( float3 encoded ) {
    return select( encoded <= kSrgbEncodedLimit, encoded / kSrgbSlope, pow( ( encoded + kSrgbOffset ) / ( 1.0 + kSrgbOffset ), kSrgbExponent ) );
}

/** Linear light to the color a display or an image stores, clipped to 0..1. */
float3 EncodeSrgb( float3 color ) {
    color = saturate( color );
    return select( color <= kSrgbLinearLimit, color * kSrgbSlope, ( 1.0 + kSrgbOffset ) * pow( color, 1.0 / kSrgbExponent ) - kSrgbOffset );
}
