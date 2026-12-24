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

// Ocean simulation layout, complex multiplication and FFT addressing. The spectrum, butterfly
// and gradient stages share the same flattened field indexing.

#pragma once

// Keep the workgroup size and patch resolution in sync with WaterSimulationModule.cc.
static const uint kWaterFftResolution = 256;
static const uint kWaterFftLogResolution = 8;
static const uint kWaterFftMask = kWaterFftResolution - 1;
static const uint kWaterFftTile = 8;
static const float kWaterFftTau = 6.28318530718;
static const uint kWaterFftSampleCount = kWaterFftResolution * kWaterFftResolution;
static const uint kWaterFftGradientComponents = 3;
static const uint kWaterFftGradientMipCount = kWaterFftLogResolution + 1;
static const uint kWaterFftMipReductionSamples = 4;// One 2x2 source footprint.
// Sum of the square power-of-two levels, including the 1x1 mean tangents.
static const uint kWaterFftGradientSampleCount = ( kWaterFftSampleCount * 4 - 1 ) / 3;

// Gradient mips are stored back to back, level 0 first. With N = 256 and r = N >> level,
// the levels before this one hold sum( 4^-i N^2 ) = ( N^2 - r^2 ) 4 / 3 samples.
uint GetWaterFftGradientMipOffset( uint level ) {
    uint resolution = kWaterFftResolution >> level;
    return ( kWaterFftSampleCount - resolution * resolution ) * 4 / 3;
}

// Patch p's gradient chain starts at p * ( samples in a full mip chain ); the gradient
// buffer interleaves kWaterFftGradientComponents values per sample.
uint GetWaterFftDisplacementPatchOffset( uint sampleOffset ) {
    return sampleOffset / kWaterFftSampleCount * kWaterFftGradientSampleCount;
}

uint GetWaterFftGradientPatchOffset( uint displacementOffset ) {
    return displacementOffset / kWaterFftSampleCount * kWaterFftGradientSampleCount * kWaterFftGradientComponents;
}

uint WaterFftIndex( uint2 coordinate ) {
    return coordinate.y * kWaterFftResolution + coordinate.x;
}

// ( a + i b )( c + i d ) = ( ac - bd ) + i ( ad + bc ).
float2 MultiplyWaterComplex( float2 a, float2 b ) {
    return float2( a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x );
}
