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

// Path state, deterministic random sampling and local-frame transforms. A path carries its
// random state so successive decisions consume a reproducible sample sequence.

#pragma once

// Shared transport records, random numbers and local shading coordinates.

#include "PathTracing_Types.slang"

SceneRecord GetSceneData() {
    return LoadBufferValue<SceneRecord>( Parameters.mData, 0 );
}

float MaxComponent( float3 value ) {
    return max( value.x, max( value.y, value.z ) );
}

// PCG's GPU permutation; each pixel sample starts its own deterministic stream.
// https://www.jcgt.org/published/0009/03/02/
// https://pbr-book.org/4ed/Sampling_and_Reconstruction/Independent_Sampler
// PCG RXS-M-XS permutation constants (32-bit state, upper 24 random bits).
static const uint kPcgStateMultiplier = 747796405u;
static const uint kPcgStateIncrement = 2891336453u;
static const uint kPcgOutputMultiplier = 277803737u;
static const uint kPcgDynamicShift = 28u;
static const uint kPcgMinimumShift = 4u;
static const uint kPcgOutputShift = 22u;
static const uint kPcgDiscardBits = 8u;
static const float kPcgUint24ToUnitFloat = 1.0 / 16777216.0;

float SamplePCG1D( inout uint state ) {
    state = state * kPcgStateMultiplier + kPcgStateIncrement;
    uint word = ( ( state >> ( ( state >> kPcgDynamicShift ) + kPcgMinimumShift ) ) ^ state ) * kPcgOutputMultiplier;
    word = ( word >> kPcgOutputShift ) ^ word;
    return float( word >> kPcgDiscardBits ) * kPcgUint24ToUnitFloat;
}

float2 SamplePCG2D( inout uint state ) {
    float x = SamplePCG1D( state );
    float y = SamplePCG1D( state );
    return float2( x, y );
}

// PBRT's shading frame keeps BSDF evaluation and sampling in the same coordinates.
// https://pbr-book.org/4ed/Reflection_Models/BSDF_Representation
float3 Tangent( float3 normal ) {
    return normalize( cross( abs( normal.z ) < kShadingFramePoleCosine ? float3( 0, 0, 1 ) : float3( 0, 1, 0 ), normal ) );
}

float3 ToWorld( float3 local, float3 normal ) {
    float3 tangent = Tangent( normal );
    return tangent * local.x + cross( normal, tangent ) * local.y + normal * local.z;
}

float3 ToLocal( float3 direction, float3 normal ) {
    float3 tangent = Tangent( normal );
    return float3( dot( direction, tangent ), dot( direction, cross( normal, tangent ) ), dot( direction, normal ) );
}

float3 Hemisphere( float3 normal, float cosine, float phi ) {
    float sine = sqrt( max( 0.0, 1.0 - cosine * cosine ) );
    return ToWorld( float3( sine * cos( phi ), sine * sin( phi ), cosine ), normal );
}

// Shared VolumeTracking_Helpers expects this callback name in raster and RT
// consumers. Keep the adapter here; the path tracer's sampler is named for PCG.
float Random( inout uint state ) {
    return SamplePCG1D( state );
}
