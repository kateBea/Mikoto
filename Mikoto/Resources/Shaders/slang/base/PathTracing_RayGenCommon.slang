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

// What every ray-generation shader shares; the entry points are in PathTracing_RayGen.slang and its neighbours. They own output/denoiser policy;
// transport helpers own intersection, material, lighting and scattering stages.
// Structure reference (not an imported integrator or new SDK dependency):
// https://github.com/nvpro-samples/vk_gltf_renderer/blob/8c0ef8357b19acd05f5ae988a6c9cb912f39909b/shaders/gltf_pathtrace.slang#L804
// https://github.com/nvpro-samples/vk_gltf_renderer/blob/8c0ef8357b19acd05f5ae988a6c9cb912f39909b/shaders/pathtrace_functions.h.slang

#pragma once

#include "HeightMapping_Helpers.slang"
#include "Memory_Helpers.slang"
#include "RayTracing_Bindings.slang"
#include "../PathTracing_Common.slang"

// Keep transport helpers eligible for inlining. Large out-parameter records
// made the forced-noinline path measurably slower on the GPU.
// https://developer.nvidia.com/blog/best-practices-for-using-nvidia-rtx-ray-tracing-updated/
#include "../pbrt/BSDF.slang"
#include "PathTracing_Camera.slang"
#include "PathTracing_Environment.slang"
#include "PathTracing_Integrator.slang"
#include "../pbrt/Lights.slang"
#include "PathTracing_Media.slang"
#include "PathTracing_Sampling.slang"
#include "PathTracing_Surface.slang"

// Transport and sampling are adapted from PBRT v4, spectral or RGB ( pbrt/Spectrum.slang ).
// PBRT-derived portions: Copyright (c) 1998-2020 Matt Pharr, Wenzel Jakob, Greg Humphreys.
// https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/cpu/integrators.cpp

// Use the frame graph's shared SRV, UAV and sampler bindings.
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) RayTextures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) RayImages;
MKT_DECLARE_SAMPLERS RaySamplers;

// Different rays in a wave can hit different materials.
Texture2D<float4> GetMaterialTexture( uint index ) {
    return RayTextures[NonUniformResourceIndex( index )];
}

SamplerState GetMaterialSampler() {
    return RaySamplers[Parameters.mMaterialSampler];
}

Texture2D<float4> AtmosphereMap( uint index ) {
    return RayTextures[NonUniformResourceIndex( Parameters.mAtmosphereTextures[index] )];
}

SamplerState GetAtmosphereSampler() {
    return RaySamplers[Parameters.mAtmosphereSampler];
}

#define MKT_ATMOSPHERE_RAY_TRACING
#include "../Atmosphere_Common.slang"

struct ViewEffectsRecord {
    AtmosphereData mAtmosphere;
    float4 mControl;
    float4 mBackground;
    ThinLens mLens;
};

ViewEffectsRecord GetViewEffects() {
    return LoadBufferValue<ViewEffectsRecord>( Parameters.mViewEffects, 0 );
}

#include "PathTracing_Hybrid.slang"

// The sampler of one camera path. globalSample counts this pixel's samples: accumulated samples
// for progressive path tracing ( one ZSobol sequence that restarts with accumulation ), or frame x
// samples per frame for the denoised and hybrid modes. The sequence has kPathSequenceLength samples;
// each later block of that length is scrambled with a fresh seed, so long runs stay well distributed.
PathSampler StartPathSampler( uint2 pixel, uint globalSample, uint salt = 0 ) {
    uint sampleIndex = globalSample & ( kPathSequenceLength - 1u );
    uint block = globalSample >> kPathSequenceLog2;
    return StartPixelSample( pixel, GetPathDimensions(), kPathSequenceLength, sampleIndex,
        uint( MixBits( uint64_t( block ) ^ uint64_t( salt ) ) ) );
}

/** The wavelengths of one camera sample. Spectral path tracing draws them first, as PBRT's
 *  RayIntegrator::EvaluatePixelSample does; RGB rendering draws nothing, so its sample dimensions
 *  stay where they were. */
SampledWavelengths StartWavelengths( inout PathSampler random ) {
    if ( Parameters.mSpectral == 0 || Parameters.mRgbToSpectrumTable == 0 ) {
        return RgbWavelengths();
    }

    return SampleVisibleWavelengths( random.Get1D(), Parameters.mRgbToSpectrumTable );
}

// Samples of this pixel before this frame's, for modes that do not accumulate.
uint GetFrameSampleBase() {
    return Parameters.mFrame.x * max( Parameters.mFrame.y, 1u );
}

#include "PathTracing_AmbientOcclusion.slang"
