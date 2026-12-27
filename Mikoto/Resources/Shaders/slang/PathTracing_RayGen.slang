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
//   kPathOutputBeauty  the running HDR accumulation, for reference renders and views without a denoiser
//   kPathOutputFrame   the denoisers' noisy picture and its guides; MKT_SPLIT_SIGNALS adds the light in parts
//   kPathOutputHybrid  the same for indirect light over raster shading
//
// MKT_PATH_CAMERA says whether paths start at the camera ( path tracing ) or at raster's surfaces. MKT_PATH_OCCLUSION
// adds ambient occlusion beside the output, MKT_PATH_AOVS the first surface for reference renders: each traces rays
// of its own, and code for rays is what makes this shader large.
//
// MKT_PATH_COMPUTE builds the same transport as a compute shader that traces every ray inline
// ( RayQuery ) instead: no shader table, no hit or miss shaders, and no recursion state, which
// suits devices with ray queries but slow or missing ray-tracing pipelines. It writes the same
// outputs, so the two produce the same image.

#ifndef MKT_PATH_OUTPUT
#define MKT_PATH_OUTPUT 0
#endif

#ifndef MKT_PATH_CAMERA
#define MKT_PATH_CAMERA 1
#endif

#if defined( MKT_PATH_COMPUTE ) && !defined( MKT_INLINE_RAY_QUERIES )
#define MKT_INLINE_RAY_QUERIES 1
#endif

#define kPathOutputBeauty 0
#define kPathOutputFrame 1
#define kPathOutputHybrid 2

#if MKT_PATH_OUTPUT == kPathOutputFrame
#define MKT_KNOWN_FIRST_HIT 1
#elif MKT_PATH_OUTPUT == kPathOutputHybrid
#define MKT_HYBRID_SIGNALS 1
#endif

#include "base/PathTracing_RayGeneration.slang"

#if MKT_PATH_OUTPUT == kPathOutputBeauty
#include "base/PathTracing_Pixel.slang"
#else
#include "base/PathTracing_DenoiserOutput.slang"
#endif

// Every output writes the pixel from its own path; nothing is shared between threads.
void RenderPixel( uint2 pixel ) {
#if defined( MKT_PATH_OCCLUSION )
    RenderAmbientOcclusion( pixel );
#endif

#if MKT_PATH_OUTPUT == kPathOutputFrame
    RenderPathFrame( pixel );
#elif MKT_PATH_OUTPUT == kPathOutputHybrid
    RenderHybridFrame( pixel );
#else
    RenderRawLighting( pixel );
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
