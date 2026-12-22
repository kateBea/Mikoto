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

// March camera rays through the clouds up to the first opaque surface. Writes radiance with the
// opacity-weighted cloud distance in alpha ( for reprojection ), and rgb transmittance with the
// surface distance in alpha. Traced in two layers, the near march ends at the layer distance and
// the far one starts there.
//
// Each segment is integrated analytically for constant extinction sigma_t and source S over its
// length l ( Hillaire, "Physically Based Sky, Atmosphere and Cloud Rendering in Frostbite", 2016 ):
//
//   L += T S ( 1 - exp( -sigma_t l ) ) / sigma_t,   T *= exp( -sigma_t l )
//
// which conserves energy at any step length, unlike adding S l per step.

#include "Clouds_Common.slang"

static const float kCloudMaxRadiance = 60000.0;// Keeps the half-float history finite.
static const float kCloudMinimumExtinction = 1e-7;

// Jitter. Golden-ratio rotation: each pixel's random offset advances by 0.618 per frame,
// a low-discrepancy sequence in time. Interleaved gradient noise ( Jimenez, "Next Generation
// Post Processing in Call of Duty: Advanced Warfare", SIGGRAPH 2014 ) is blue-noise-like in
// space and shifts by 5.588238 pixels per frame, which the 3x3 temporal filter resolves faster.
// Spatiotemporal blue noise ( Wolfe et al., "Spatiotemporal Blue Noise Masks", EGSR 2022 ) is
// blue in space and in time: its error is all high frequency for both filters. Every 64 frames
// the noise repeats; a golden-ratio shift keeps it blue and gives each turn new offsets.
static const uint kCloudJitterPeriod = 1024u;
static const float kCloudGoldenRatio = 0.61803398875;
static const float3 kCloudInterleavedGradient = float3( 0.06711056, 0.00583715, 52.9829189 );
static const float kCloudInterleavedFrameShift = 5.588238;
static const uint kCloudJitterGolden = 0u;
static const uint kCloudJitterBlueNoise = 2u;
static const uint kCloudBlueNoiseSide = 128u;
static const uint kCloudBlueNoiseSlices = 64u;
static const uint kCloudBlueNoiseBits = 8u;// A byte a texel, four to a word.
static const uint kCloudBlueNoiseValues = 1u << kCloudBlueNoiseBits;
static const uint2 kCloudPixelSeed = uint2( 1973u, 9277u );

// Empty-space skipping: a voxel-field distance more than two steps ahead skips whole segments,
// keeping 0.8 of the distance as margin. Cloudscapes have no distance field and march every
// segment: skipping empty samples there missed thin clouds and left holes.
static const float kCloudSkipThresholdSteps = 2.0;
static const float kCloudSkipMargin = 0.8;

// Past the split distance segments are twice as long: distant clouds cover few pixels.
static const float kCloudFarSpacingScale = 2.0;

// Debug views.
static const uint kCloudDebugDensity = 1u;
static const uint kCloudDebugDistance = 2u;
static const uint kCloudDebugSteps = 3u;
static const float kCloudDebugDistanceSteps = 8.0;
static const float kCloudDebugBlueTint = 0.3;

static const uint kCloudAerialPerSegment = 1u;

float CloudBlueNoise( CloudsFrameData frame, uint2 pixel ) {
    uint2 tile = pixel % kCloudBlueNoiseSide;
    uint slice = frame.mFrameIndex % kCloudBlueNoiseSlices;
    uint turn = frame.mFrameIndex / kCloudBlueNoiseSlices;

    uint texel = tile.x + kCloudBlueNoiseSide * ( tile.y + kCloudBlueNoiseSide * slice );
    uint word = LoadBufferValue<uint>( frame.mBlueNoise, texel & ~3u );
    uint value = ( word >> ( ( texel & 3u ) * kCloudBlueNoiseBits ) ) & ( kCloudBlueNoiseValues - 1 );

    return frac( ( float( value ) + 0.5 ) / float( kCloudBlueNoiseValues ) + float( turn % kCloudJitterPeriod ) * kCloudGoldenRatio );
}

float CloudJitter( CloudsFrameData frame, uint2 pixel, float staticOffset ) {
    if ( frame.mJitterModel == kCloudJitterBlueNoise && frame.mBlueNoise != 0 ) {
        return CloudBlueNoise( frame, pixel );
    }

    if ( frame.mJitterModel == kCloudJitterGolden ) {
        return frac( staticOffset + float( frame.mFrameIndex % kCloudJitterPeriod ) * kCloudGoldenRatio );
    }

    float2 shifted = float2( pixel ) + kCloudInterleavedFrameShift * float( frame.mFrameIndex % kCloudJitterPeriod );

    return frac( kCloudInterleavedGradient.z * frac( dot( shifted, kCloudInterleavedGradient.xy ) ) );
}

// The far march is skipped behind a near layer that is opaque all around the pixel.
bool IsHiddenByNearClouds( CloudsFrameData frame, uint2 pixel ) {
    int2 center = int2( pixel / kCloudNearBlock );

    for ( int y = -1; y <= 1; ++y ) {
        for ( int x = -1; x <= 1; ++x ) {
            int2 tap = clamp( center + int2( x, y ), int2( 0 ), int2( frame.mNearTraceSize ) - 1 );

            if ( any( cloudImages2D[parameters.mNearMetadata].Load( int3( tap, 0 ) ).rgb > 0 ) ) {
                return false;
            }
        }
    }

    return true;
}

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    CloudsFrameData frame = LoadFrame();
    uint2 pixel = thread.xy;

    bool nearLayer = parameters.mLayer == kCloudLayerNear;

    if ( any( pixel >= uint2( nearLayer ? frame.mNearTraceSize : frame.mTraceSize ) ) ) {
        return;
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float2 uv = nearLayer ? ( float2( CloudNearSamplePixel( frame, pixel ) ) + 0.5 ) / frame.mScreenSize
                          : ( float2( pixel ) + 0.5 ) / frame.mTraceSize;
    float3 origin;
    float3 direction;
    CloudCameraRay( camera, uv, origin, direction );

    int2 fullPixel = clamp( int2( uv * frame.mScreenSize ), int2( 0 ), int2( frame.mScreenSize ) - 1 );
    float depth = cloudImages2D[parameters.mDepth].Load( int3( fullPixel, 0 ) ).r;
    float surface = CloudSurfaceDistance( frame, camera, uv, depth );

    // The union of the clouds' intervals, clipped to the opaque surface.
    float start = surface;
    float end = 0;

    for ( uint index = 0; index < frame.mCloudCount; ++index ) {
        float2 interval;

        if ( CloudInterval( LoadCloud( frame, index ), origin, direction, interval ) ) {
            start = min( start, max( interval.x, 0 ) );
            end = max( end, min( interval.y, surface ) );
        }
    }

    float3 radiance = 0;
    float3 transmittance = 1;

    // Debug views come from the far march alone, over the whole ray.
    if ( frame.mDebugView != 0 ) {
        end = nearLayer ? start : end;
    }
    else if ( nearLayer ) {
        end = min( end, frame.mLayerDistance );
    }
    else if ( parameters.mLayer == kCloudLayerFar ) {
        start = max( start, frame.mLayerDistance );

        if ( IsHiddenByNearClouds( frame, pixel ) ) {
            end = start;
            transmittance = 0;
        }
    }

    float weightedDistance = 0;
    float totalWeight = 0;

    float minimumStep = CloudMinimumStep( frame );
    float staticOffset = CloudRandom( pixel.x * kCloudPixelSeed.x + pixel.y * kCloudPixelSeed.y );
    float animatedOffset = CloudJitter( frame, pixel, staticOffset );
    bool aerialPerSegment = frame.mAerialEnabled != 0 && frame.mAerialModel == kCloudAerialPerSegment;

    // Every segment sits on one grid along the ray, so skipping whole segments never moves samples.
    float nominalSpacing = max( minimumStep, max( end - start, 0 ) / max( frame.mViewSteps, 1u ) );
    float distance = start;
    uint iterations = 0;
    float nearestSurface = 1e20;

    for ( ; iterations < frame.mViewSteps && distance < end; ++iterations ) {
        float spacing = nominalSpacing;

        if ( frame.mSplitDistance > 0 && distance > frame.mSplitDistance ) {
            spacing *= kCloudFarSpacingScale;
        }

        // Skip by the clouds' distance at the segment start, never at a jittered point ahead. A
        // cloudscape gives its box distance outside and 0 inside; only voxel fields give a
        // distance inside the box. Every cloud must count: a point a rounding error outside a
        // cloudscape's box, with no voxel cloud near, would otherwise skip the whole ray.
        float3 current = origin + direction * distance;
        float emptyDistance = 1e20;

        for ( uint index = 0; index < frame.mCloudCount; ++index ) {
            CloudRecord cloud = LoadCloud( frame, index );
            float4 field = CloudField( frame, cloud, current );
            emptyDistance = min( emptyDistance, field.x );

            if ( HasCloudField( cloud ) ) {
                nearestSurface = min( nearestSurface, abs( field.x ) );
            }
        }

        if ( emptyDistance > minimumStep * kCloudSkipThresholdSteps ) {
            distance += max( floor( emptyDistance * kCloudSkipMargin / spacing ), 1 ) * spacing;
            continue;
        }

        float segmentLength = min( spacing, end - distance );
        // The golden-ratio jitter animates only near the camera, so distant clouds do not shimmer.
        // The other noises animate everywhere: the temporal filter resolves them, and a
        // fixed offset would leave the step pattern ( rings when looking up ) in place for good.
        bool animated = frame.mJitterModel != kCloudJitterGolden || distance < frame.mAnimatedJitterDistance;
        float jitter = animated ? animatedOffset : staticOffset;
        float3 position = origin + direction * ( distance + segmentLength * jitter );

        float3 sigmaT = 0;
        float3 source = 0;

        for ( uint index = 0; index < frame.mCloudCount; ++index ) {
            CloudRecord cloud = LoadCloud( frame, index );
            float4 field = CloudField( frame, cloud, position );
            float density = CloudDensity( frame, cloud, position, field, segmentLength );

            if ( density <= 0 ) {
                continue;
            }

            sigmaT += cloud.mExtinction.rgb * density;
            source += GetCloudScattering( cloud, position, density ) * density * CloudReceiverLighting( frame, cloud, index, position, direction, field );
        }

        if ( all( sigmaT <= 0 ) ) {
            distance += spacing;
            continue;
        }

        float3 segment = exp( -min( sigmaT * segmentLength, kCloudMaxOpticalDepth ) );
        float3 scattered = source * ( 1 - segment ) / max( sigmaT, kCloudMinimumExtinction );
        float middle = distance + segmentLength * 0.5;

        // Aerial perspective per segment: the air in front of the segment dims its light
        // and adds its own in-scattering where the segment hides the background.
        if ( aerialPerSegment ) {
            float3 air;
            float3 airTransmittance;
            CloudAerialPerspective( frame, uv, middle, air, airTransmittance );
            radiance += transmittance * ( scattered * airTransmittance + air * ( 1 - segment ) );
        }
        else {
            radiance += transmittance * scattered;
        }

        float weight = dot( transmittance * ( 1 - segment ), float3( 1.0 / 3.0 ) );
        weightedDistance += middle * weight;
        totalWeight += weight;
        transmittance *= segment;
        distance += spacing;

        if ( all( transmittance < frame.mTransmittanceCutoff ) ) {
            transmittance = 0;
            break;
        }
    }

    if ( frame.mDebugView == kCloudDebugDensity ) {
        radiance = 1 - transmittance;
    }
    else if ( frame.mDebugView == kCloudDebugDistance ) {
        float v = exp( -nearestSurface / max( frame.mStepLength * kCloudDebugDistanceSteps, 1 ) );
        radiance = float3( v, v * kCloudDebugBlueTint, 1 - v );
    }
    else if ( frame.mDebugView == kCloudDebugSteps ) {
        float v = float( iterations ) / max( frame.mViewSteps, 1u );
        radiance = float3( v, 1 - abs( v * 2 - 1 ), 1 - v );
    }

    float meanDistance = totalWeight > kCloudEpsilon ? weightedDistance / totalWeight : -1;
    cloudOutputs[parameters.mOutput][pixel] = float4( min( radiance, kCloudMaxRadiance ), StoreCloudDistance( meanDistance ) );
    cloudOutputs[parameters.mMetadata][pixel] = float4( saturate( transmittance ), StoreCloudDistance( surface ) );
}
