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

#ifndef MIKOTO_WATER_SCREEN_SPACE_HELPERS_SLANG
#define MIKOTO_WATER_SCREEN_SPACE_HELPERS_SLANG

#include "Camera_Helpers.slang"

static const uint kWaterScreenTraceSteps = 48;
static const uint kWaterScreenRefinementSteps = 5;
static const uint kWaterScreenCandidateLimit = 2;
static const float kWaterScreenOriginBias = .02;// Metres along the outgoing ray.
static const float kWaterScreenEdgeFade = .05;// Fraction of the viewport.
static const float kWaterScreenRoughFadeStart = .25;
static const float kWaterScreenRoughFadeEnd = .65;
// Matches the two appearance bits packed into WaterSurfaceGPU::mGeometry.w.
static const uint kWaterScreenReflections = 128u;
static const uint kWaterScreenRefraction = 256u;

struct WaterScreenHit {
    float2 mUv;
    float3 mViewPosition;
    float mDistance;
    float mConfidence;
};

// Exact unpolarized dielectric Fresnel for relative IOR eta = n_i / n_t:
//
//   sin_t^2 = eta^2 ( 1 - cos_i^2 )      ( >= 1: total internal reflection, F = 1 )
//   r_s     = ( eta cos_i - cos_t ) / ( eta cos_i + cos_t )
//   r_p     = ( cos_i - eta cos_t ) / ( cos_i + eta cos_t )
//   F       = ( r_s^2 + r_p^2 ) / 2
//
// Evaluated for the camera's side of the interface. In particular,
// water-to-air rays reach total internal reflection at Snell's window boundary.
// Monzon et al., Real-Time Underwater Spectral Rendering (2024), Fig. 1/6:
// https://graphics.unizar.es/projects/EG24Underwater/
// This adopts the interface optics only; Mikoto retains its RGB water medium,
// rather than implementing that paper's spectral multiple-scattering model.
float WaterDielectricFresnel( float cosine, float eta ) {
    float transmittedSineSquared = eta * eta * max( 1 - cosine * cosine, 0.0 );
    if ( transmittedSineSquared >= 1 ) {
        return 1;
    }

    float transmittedCosine = sqrt( 1 - transmittedSineSquared );
    float perpendicular = ( eta * cosine - transmittedCosine ) / max( eta * cosine + transmittedCosine, 1e-6 );
    float parallel = ( cosine - eta * transmittedCosine ) / max( cosine + eta * transmittedCosine, 1e-6 );

    return .5 * ( perpendicular * perpendicular + parallel * parallel );
}

float2 WaterScreenUv( float4 clip ) {
    return clip.xy / clip.w * float2( .5, -.5 ) + .5;
}

bool WaterScreenInside( float2 uv ) {
    return all( uv >= 0 ) && all( uv < 1 );
}

// Positive linear view depth of the scene at a UV; 0 for the sky ( clear depth ).
float WaterScreenDepth( Texture2D depth, CameraInfo camera, float2 uv, uint2 dimensions ) {
    int2 pixel = int2( uv * float2( dimensions ) );
    float raw = depth.Load( int3( pixel, 0 ) ).r;
    if ( raw >= 1 ) {
        return 0;
    }

    // Neither Z nor W of the inverse projection depends on where on the screen it is.
    float2 viewZ = camera.mInverseProjection[2].zw;
    float2 viewW = camera.mInverseProjection[3].zw;
    return -( viewZ.x * raw + viewZ.y ) / ( viewW.x * raw + viewW.y );
}

// Perspective-correct screen traversal, adapted from McGuire & Mara (2014), sections 2/3.
// Homogeneous view positions Q / w interpolate linearly in screen space, so at screen
// parameter s the ray's view point is
//
//   P( s ) = lerp( Q0 / w0, Q1 / w1, s ).xyz / lerp( 1 / w0, 1 / w1, s )
//
// The march, clipped to the viewport, takes at most @p maximumSteps ( a wider stride for long rays ).
// @p phase in ( 0, 1 ] shifts the samples along the ray: rays that are averaged fill each other's gaps.
// A step whose depth interval brackets the scene depth ( within the thickness ) is refined by
// bisection against the depth buffer, then solved exactly against that depth plane. At most
// two rejected candidates are retried. Thin/hidden/off-screen geometry can be missed; the
// caller supplies environment/refraction fallbacks, with no temporal history.
// https://jcgt.org/published/0003/04/04/paper.pdf
bool TraceWaterScreen( Texture2D depth, CameraInfo camera, float3 origin,
    float3 direction, float maximumDistance, float thickness, uint maximumSteps, float phase, out WaterScreenHit hit ) {
    hit = ( WaterScreenHit )0;
    origin += direction * kWaterScreenOriginBias;
    if ( origin.z >= -camera.mPlanes.x ) {
        return false;
    }

    float distance = maximumDistance;
    if ( direction.z > 0 ) {
        distance = min( distance, ( -camera.mPlanes.x * 1.01 - origin.z ) / direction.z );
    }

    if ( distance <= kWaterScreenOriginBias ) {
        return false;
    }

    float3 endpoint = origin + direction * distance;
    float4 clipStart = mul( camera.mProjection, float4( origin, 1 ) );
    float4 clipEnd = mul( camera.mProjection, float4( endpoint, 1 ) );
    float2 startUv = WaterScreenUv( clipStart );
    float2 deltaUv = WaterScreenUv( clipEnd ) - startUv;
    if ( !WaterScreenInside( startUv ) ) {
        return false;
    }

    // Clip the projected segment before choosing its stride, so near-plane
    // clipping cannot spend the whole sample budget beyond the viewport.
    float endTime = 1;
    for ( uint axis = 0; axis < 2; ++axis ) {
        if ( abs( deltaUv[axis] ) > 1e-8 ) {
            endTime = min( endTime, ( ( deltaUv[axis] > 0 ? 1 : 0 ) - startUv[axis] ) / deltaUv[axis] );
        }
    }

    uint width;
    uint height;
    depth.GetDimensions( width, height );
    uint2 dimensions = uint2( width, height );

    float2 pixelSpan = abs( deltaUv * endTime * float2( dimensions ) );
    uint steps = uint( clamp( ceil( max( pixelSpan.x, pixelSpan.y ) ), 1.0, float( maximumSteps ) ) );

    float4 startQ = float4( origin, 1 ) / clipStart.w;
    float4 endQ = float4( endpoint, 1 ) / clipEnd.w;
    float previousTime = 0;
    float previousDepth = -origin.z;
    uint candidates = 0;

    for ( uint step = 1; step <= steps; ++step ) {
        float time = endTime * ( float( step ) - 1 + phase ) / float( steps );
        float2 uv = startUv + deltaUv * time;
        if ( !WaterScreenInside( uv ) ) {
            break;
        }

        float4 q = lerp( startQ, endQ, time );
        float rayDepth = -q.z / q.w;
        float sceneDepth = WaterScreenDepth( depth, camera, uv, dimensions );

        if ( sceneDepth > 0 && max( previousDepth, rayDepth ) >= sceneDepth &&
             min( previousDepth, rayDepth ) <= sceneDepth + thickness ) {
            float low = previousTime;
            float high = time;
            // Refine against depth again, not just against the original sample's
            // plane. Discontinuities must not manufacture foreground intersections.
            for ( uint iteration = 0; iteration < kWaterScreenRefinementSteps; ++iteration ) {
                float middle = .5 * ( low + high );
                float2 middleUv = startUv + deltaUv * middle;
                float4 middleQ = lerp( startQ, endQ, middle );
                float middleDepth = WaterScreenDepth( depth, camera, middleUv, dimensions );
                if ( middleDepth > 0 && -middleQ.z / middleQ.w >= middleDepth ) {
                    high = middle;
                }
                else {
                    low = middle;
                }
            }

            float2 candidateUv = startUv + deltaUv * high;
            float candidateDepth = WaterScreenDepth( depth, camera, candidateUv, dimensions );
            // Where the scene jumps towards the camera, the ray goes behind an edge instead of meeting a face.
            float openDepth = WaterScreenDepth( depth, camera, startUv + deltaUv * low, dimensions );
            bool isEdge = openDepth <= 0 || openDepth - candidateDepth > thickness;
            float4 deltaQ = endQ - startQ;
            float planeDenominator = deltaQ.z + candidateDepth * deltaQ.w;
            // Solve the current depth plane exactly after refinement. This also
            // handles a nearly axial ray whose whole projection is one pixel.
            if ( abs( planeDenominator ) > 1e-8 ) {
                high = clamp( ( -candidateDepth * startQ.w - startQ.z ) / planeDenominator, previousTime, time );
            }

            candidateUv = startUv + deltaUv * high;
            float4 candidateQ = lerp( startQ, endQ, high );
            float3 candidate = candidateQ.xyz / candidateQ.w;
            candidateDepth = WaterScreenDepth( depth, camera, candidateUv, dimensions );
            float lengthToHit = length( candidate - origin );

            if ( !isEdge && candidateDepth > 0 && abs( -candidate.z - candidateDepth ) <= thickness && lengthToHit > kWaterScreenOriginBias ) {
                hit.mUv = candidateUv;
                hit.mViewPosition = candidate;
                hit.mDistance = lengthToHit;
                float edge = min( min( candidateUv.x, candidateUv.y ), min( 1 - candidateUv.x, 1 - candidateUv.y ) );
                hit.mConfidence = smoothstep( 0, kWaterScreenEdgeFade, edge ) *
                    ( 1 - smoothstep( .8, 1, lengthToHit / maximumDistance ) );
                return true;
            }

            // Silhouette discontinuities can reject a candidate. Bound retries
            // so they cannot multiply the full traversal cost on every pixel.
            if ( ++candidates == kWaterScreenCandidateLimit ) {
                break;
            }
        }

        previousDepth = rayDepth;
        previousTime = time;
    }

    return false;
}

#endif
