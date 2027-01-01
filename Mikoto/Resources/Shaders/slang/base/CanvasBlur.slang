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

// The frosted blur: kCanvasBlurSamples taps on a Vogel spiral over a disk of radius R texels
// ( mDistanceRange ), tap i at r_i = R sqrt( ( i + ½ ) / N ) and angle i · the golden angle, the
// spiral turned per pixel by interleaved gradient noise so its pattern dithers into a smooth blur.
// Taps weigh exp( −2 ( r / R )² ), a Gaussian of σ = R / 2. One pass, no intermediate targets.
// https://www.iryoku.com/next-generation-post-processing-in-call-of-duty-advanced-warfare ( interleaved gradient noise )
static const uint kCanvasBlurSamples = 24;
static const float kCanvasGoldenAngle = 2.39996323;
static const float kCanvasTwoPi = 6.28318531;

float4 SampleCanvasBlur( Texture2D image, SamplerState sampler, float2 uv, float radius, float2 pixel ) {
    uint width;
    uint height;
    image.GetDimensions( width, height );
    float2 texel = 1.0 / float2( width, height );
    float rotation = kCanvasTwoPi * frac( 52.9829189 * frac( dot( pixel, float2( 0.06711056, 0.00583715 ) ) ) );

    float4 sum = 0.0;
    float weights = 0.0;

    for ( uint index = 0; index < kCanvasBlurSamples; ++index ) {
        float distance = sqrt( ( float( index ) + 0.5 ) / float( kCanvasBlurSamples ) );
        float angle = float( index ) * kCanvasGoldenAngle + rotation;
        float weight = exp( -2.0 * distance * distance );
        sum += weight * image.SampleLevel( sampler, uv + float2( cos( angle ), sin( angle ) ) * distance * radius * texel, 0 );
        weights += weight;
    }

    return sum / weights;
}
