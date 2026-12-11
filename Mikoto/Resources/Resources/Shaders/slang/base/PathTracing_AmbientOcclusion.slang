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

// Ray-traced ambient occlusion: short hemisphere rays from the first visible
// surface, accumulated progressively in a history of its own. It shares scene
// intersection and camera rays with the path tracer but never consumes the
// transport sample stream.
//
// Ref: PBRT-v4 AOIntegrator::Li
// https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/cpu/integrators.cpp#L1281
// https://pbrt.org/fileformat-v4#integrators (ambientocclusion: cossample, maxdistance)

#pragma once

// Monte Carlo estimate of the cosine-weighted visibility around the geometric normal n:
//
//   AO = 1/pi * Integral_H V( w ) ( n . w ) dw  ~=  V( w ) ( n . w ) / ( pi * pdf( w ) )
//
// so an unoccluded hemisphere evaluates to exactly one. Two sampling strategies:
//   cosine:  pdf = cos( theta ) / pi   (concentric disk lifted to the hemisphere)
//   uniform: pdf = 1 / ( 2 pi )        (cos( theta ) = u, phi = 2 pi v)
float AmbientOcclusion( Surface surface, float3 view, float2 sample, bool useCosineWeightedSampling,
    float maxDistance, inout uint random ) {
    float3 normal = dot( surface.mGeometricNormal, view ) >= 0.0 ? surface.mGeometricNormal : -surface.mGeometricNormal;

    float3 local;
    float pdf;
    if ( useCosineWeightedSampling ) {
        float2 disk = SampleConcentricDisk( sample );
        local = float3( disk, sqrt( max( 0.0, 1.0 - dot( disk, disk ) ) ) );
        pdf = local.z * INV_PI;
    }
    else {
        float sine = sqrt( max( 0.0, 1.0 - sample.x * sample.x ) );
        float phi = 2.0 * PI * sample.y;
        local = float3( sine * cos( phi ), sine * sin( phi ), sample.x );
        pdf = 1.0 / ( 2.0 * PI );
    }

    if ( pdf <= 0.0 ) {
        return 0.0;
    }

    float3 direction = ToWorld( local, normal );
    return IsDirectionVisible( surface, direction, maxDistance, random ) ? max( 0.0, dot( direction, normal ) ) / ( PI * pdf ) : 0.0;
}

// Adds this frame's samples to the running mean:
//   mean' = ( mean * previous + sum ) / ( previous + count )
// until MAX_OCCLUSION_HISTORY_SAMPLES have been accumulated.
void RenderAmbientOcclusion( uint2 pixel ) {
    if ( Parameters.mOcclusion.x == 0 ) {
        return;
    }

    uint previous = Parameters.mOcclusion.z;
    uint count = min( Parameters.mOcclusion.y, MAX_OCCLUSION_HISTORY_SAMPLES - min( previous, MAX_OCCLUSION_HISTORY_SAMPLES ) );
    if ( count == 0 ) {
        return;
    }

    // AO owns its sample stream/history and never perturbs the transport estimator.
    uint random = ( pixel.x + pixel.y * DispatchRaysDimensions().x + 1u ) ^
        ( Parameters.mFrame.x * SAMPLE_STREAMS_PER_FRAME * SAMPLE_SEED_STRIDE ) ^ OCCLUSION_SEED_SALT;

    float3 origin;
    float3 direction;
    GenerateCameraRay( pixel, kPixelCenter, origin, direction );

    Surface surface;
    Hit hit;
    float sum = 0.0;
    if ( IntersectSurface( origin, direction, RAY_MAX_DISTANCE, random, surface, hit, true ) ) {
        for ( uint index = 0; index < count; ++index ) {
            float2 sample = SamplePCG2D( random );
            sum += AmbientOcclusion( surface, -direction, sample, Parameters.mOcclusion.w != 0,
                Parameters.mOcclusionMaxDistance, random );
        }
    }

    float history = previous > 0 ? RayTextures[Parameters.mOcclusionHistory].Load( int3( pixel, 0 ) ).r : 0.0;
    float average = ( history * float( previous ) + sum ) / float( previous + count );
    RayImages[Parameters.mOcclusionOutput][pixel] = float4( average, average, average, 1.0 );
}
