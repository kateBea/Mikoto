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

// Shared ray-generation environment. Entry points own output/denoiser policy;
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
#include "PathTracing_AmbientOcclusion.slang"
#include "PathTracing_Bsdf.slang"
#include "PathTracing_Camera.slang"
#include "PathTracing_Environment.slang"
#include "PathTracing_Integrator.slang"
#include "PathTracing_Lights.slang"
#include "PathTracing_Media.slang"
#include "PathTracing_Sampling.slang"
#include "PathTracing_Surface.slang"

// Transport and sampling are adapted from PBRT v4, in RGB for Mikoto's glTF materials.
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
    float4 mLensRight;
    float4 mLensUp;
    float4 mLensForward;
};

ViewEffectsRecord GetViewEffects() {
    return LoadBufferValue<ViewEffectsRecord>( Parameters.mViewEffects, 0 );
}

uint GetPixelSampleSeed( uint2 pixel, uint sample ) {
    // Reserve disjoint sample blocks even when samples per frame changes.
    // Camera edits clear accumulation while this independent stream continues.
    // https://pbr-book.org/4ed/Sampling_and_Reconstruction/Independent_Sampler
    uint sampleIndex = Parameters.mFrame.x * SAMPLE_STREAMS_PER_FRAME + sample;
    return ( pixel.x + pixel.y * DispatchRaysDimensions().x + 1u ) ^ ( sampleIndex * SAMPLE_SEED_STRIDE );
}

