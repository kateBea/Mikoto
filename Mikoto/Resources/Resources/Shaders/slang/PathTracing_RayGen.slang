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

// The path tracer's one ray generation entry. Every variant traces the same transport ( TracePath );
// what it writes is an output module chosen by MKT_PATH_OUTPUT ( RayTracingModule ):
//
//   kPathOutputBeauty  the running HDR accumulation, which OIDN and reference renders read
//   kPathOutputNrd     NRD's demodulated diffuse and specular signals with their guides
//   kPathOutputDlss    DLSS Ray Reconstruction's noisy colour and guides
//
// Ambient occlusion is written beside the beauty and NRD outputs; RR has no AO input.
//
// MKT_PATH_COMPUTE builds the same transport as a compute shader that traces every ray inline
// ( RayQuery ) instead: no shader table, no hit or miss shaders, and no recursion state, which
// suits devices with ray queries but slow or missing ray-tracing pipelines. It writes the same
// outputs, so the two produce the same image.

#ifndef MKT_PATH_OUTPUT
#define MKT_PATH_OUTPUT 0
#endif

#if defined( MKT_PATH_COMPUTE ) && !defined( MKT_INLINE_RAY_QUERIES )
#define MKT_INLINE_RAY_QUERIES 1
#endif

#define kPathOutputBeauty 0
#define kPathOutputNrd 1
#define kPathOutputDlss 2

#include "base/PathTracing_RayGeneration.slang"
#include "base/PathTracing_Pixel.slang"

#if MKT_PATH_OUTPUT == kPathOutputDlss
#include "base/PathTracing_DlssOutput.slang"
#elif MKT_PATH_OUTPUT == kPathOutputNrd && MKT_NRD_AVAILABLE
#include "base/Denoiser_Helpers.slang"
#endif

// Every output writes the pixel from its own path; nothing is shared between threads.
void RenderPixel( uint2 pixel ) {
#if MKT_PATH_OUTPUT == kPathOutputDlss
    RenderDlssInputs( pixel );
#else
    RenderAmbientOcclusion( pixel );
#if MKT_PATH_OUTPUT == kPathOutputNrd && MKT_NRD_AVAILABLE
    RenderDenoiserInputs( pixel );
#else
    RenderRawLighting( pixel );
#endif
#endif
}

#if defined( MKT_PATH_COMPUTE )
// Square groups keep a group's camera rays close together, so they walk the same BVH nodes.
static const uint kPathGroupSize = 8;

[shader( "compute" )]
[numthreads( kPathGroupSize, kPathGroupSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( any( thread.xy >= GetPathDimensions() ) ) {
        return;
    }

    gPathPixel = thread.xy;
    RenderPixel( thread.xy );
}
#else
[shader( "raygeneration" )]
void main() {
    RenderPixel( GetPathPixel() );
}
#endif
