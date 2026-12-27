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


// The last step of the sun's visibility ( renderer/SunShadowModule ): smooths what the disk filter or a single ray left
// grainy, exactly as wide as the shadow's edge is there and only over the same surface, and adds the shadows that maps are
// too coarse for, from a short walk through the depth buffer towards the sun.
//
// R the depth that the value belongs to, G the visibility: shading takes it where its own depth is the same
// ( LoadSunLayer ). Blades of grass are drawn later and stand in front of the depth buffer, so what falls on them has an
// image of its own.

#include "base/Camera_Helpers.slang"
#include "base/DepthSurface.slang"
#include "base/Memory_Helpers.slang"
#include "base/Noise_Helpers.slang"

struct Parameters {
    uint64_t mCamera;
    uint mVisibility;
    uint mDepth;
    uint mOutput;
    uint mGrassDepth;   // with blades; kNoGrass without
    uint mGrassCoverage;// 1 where a blade is in front
    uint mGrassOutput;  // kNoGrass where nothing can grow
    uint mFlags;
    uint mNoise;
    float3 mToLight;
    float mContactLength;// meters
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;

static const uint kNoGrass = 0xffffffffu;
static const uint kSmoothBit = 1u << 0;

// ---------------------------------------------------------------------------------------------
// Smoothing
// ---------------------------------------------------------------------------------------------

static const uint kSmoothTaps = 12;
static const float kSmallestEdge = 1.0;  // pixels
static const float kLargestEdge = 24.0;
static const float kGoldenAngle = 2.39996323;
// A neighbor may lie this far beside the surface's plane, in pixels at its distance.
static const float kPlaneTolerance = 1.5;

float SmoothVisibility( int2 pixel, int2 size, CameraInfo camera, DepthSurface surface, float2 center, float turn ) {
    float radius = min( center.g, kLargestEdge );
    if ( radius < kSmallestEdge ) {
        return center.r;
    }

    float tolerance = kPlaneTolerance / GetPixelsPerMeter( camera, surface.mDistance );
    float sum = center.r;
    float total = 1.0;

    for ( uint tap = 0; tap < kSmoothTaps; ++tap ) {
        float share = sqrt( ( float( tap ) + 0.5 ) / float( kSmoothTaps ) );
        float angle = turn + float( tap ) * kGoldenAngle;
        int2 place = pixel + int2( round( radius * share * float2( cos( angle ), sin( angle ) ) ) );
        if ( any( place < 0 ) || any( place >= size ) ) {
            continue;
        }

        float depth = textures[parameters.mDepth].Load( int3( place, 0 ) ).r;
        float3 world = CameraWorldFromDepth( camera, GetPixelNdc( place, size ), depth );
        if ( depth >= 1.0 || abs( dot( world - surface.mWorld, surface.mNormal ) ) > tolerance ) {
            continue;
        }

        float weight = 1.0 - 0.5 * share;
        sum += weight * textures[parameters.mVisibility].Load( int3( place, 0 ) ).r;
        total += weight;
    }

    return sum / total;
}

// ---------------------------------------------------------------------------------------------
// Contact
// ---------------------------------------------------------------------------------------------

static const uint kContactSteps = 16;
static const float kContactBias = 0.0015;     // of the distance: the depth buffer's own steps and low-poly curves
static const float kContactThickness = 0.35;  // of the walk's length: how deep things behind their front are taken to be
static const float kShortestContact = 2.0;    // pixels; below that there is nothing to find
static const float kLongestContact = 96.0;

struct ScreenWalk {
    float3 mStart;    // in view space
    float3 mDirection;
    float mLength;    // meters
    float mPixels;    // that it takes on the screen
};

float2 ProjectToScreen( CameraInfo camera, float3 view, out float w ) {
    float4 clip = mul( camera.mProjection, float4( view, 1.0 ) );
    w = clip.w;
    return clip.xy / max( abs( clip.w ), 1e-6 ) * float2( 0.5, -0.5 ) + 0.5;
}

/** A walk from a surface towards the sun, cut where it leaves the camera's front or gets longer than is worth it. */
ScreenWalk StartWalk( CameraInfo camera, int2 size, float3 world, float meters, float longest ) {
    ScreenWalk walk;
    walk.mStart = mul( camera.mViewMatrix, float4( world, 1.0 ) ).xyz;
    walk.mDirection = mul( ( float3x3 )camera.mViewMatrix, parameters.mToLight );
    walk.mLength = meters;

    // Not past the near plane, which lies along +z.
    float room = -walk.mStart.z - camera.mPlanes.x;
    if ( walk.mDirection.z * walk.mLength > room * 0.9 ) {
        walk.mLength = max( room * 0.9, 0.0 ) / walk.mDirection.z;
    }

    float w;
    float2 first = ProjectToScreen( camera, walk.mStart, w );
    float2 last = ProjectToScreen( camera, walk.mStart + walk.mDirection * walk.mLength, w );
    walk.mPixels = length( ( last - first ) * float2( size ) );
    float share = min( 1.0, longest / max( walk.mPixels, 1.0 ) );
    walk.mLength *= share;
    walk.mPixels *= share;
    return walk;
}

// What a short walk through the depth buffer finds between a surface and the sun.
float TraceContact( int2 pixel, int2 size, CameraInfo camera, DepthSurface surface, float noise ) {
    if ( parameters.mContactLength <= 0.0 || dot( surface.mNormal, parameters.mToLight ) <= 0.0 ) {
        return 1.0;
    }

    ScreenWalk walk = StartWalk( camera, size, surface.mWorld, parameters.mContactLength, kLongestContact );
    if ( walk.mPixels < kShortestContact ) {
        return 1.0;
    }

    float bias = surface.mDistance * kContactBias;
    float thickness = max( walk.mLength * kContactThickness, 2.0 * bias );

    for ( uint step = 0; step < kContactSteps; ++step ) {
        float share = ( float( step ) + noise ) / float( kContactSteps );
        float3 view = walk.mStart + walk.mDirection * ( walk.mLength * share );
        float w;
        float2 uv = ProjectToScreen( camera, view, w );
        int2 place = int2( floor( uv * float2( size ) ) );
        if ( any( place < 0 ) || any( place >= size ) ) {
            break;
        }
        if ( all( abs( place - pixel ) <= 1 ) ) {
            continue;
        }

        float depth = textures[parameters.mDepth].Load( int3( place, 0 ) ).r;
        float behind = -view.z - CameraDistanceFromDepth( camera, depth );
        if ( depth < 1.0 && behind > bias && behind < thickness ) {
            // It ends softly, so that a caster doesn't pop in at the walk's end.
            return smoothstep( 0.6, 1.0, share );
        }
    }

    return 1.0;
}

// Blades are thin and stand in the way for longer.
static const uint kGrassSteps = 32;
static const float kGrassLength = 2.0;
static const float kGrassLongest = 64.0;
static const float kGrassFadeStart = 35.0;
static const float kGrassFadeEnd = 50.0;
static const float kGrassFirstTravel = 0.02;
static const float kGrassBias = 0.01;
static const float kGrassThickness = 0.04;

// Blades of grass between a surface and the sun. The coverage image tells them from the solid depth copied beneath, so
// that walls and hidden blades don't count.
float TraceGrass( int2 pixel, int2 size, CameraInfo camera, float3 world, float distance ) {
    if ( distance <= 0.0 || distance >= kGrassFadeEnd ) {
        return 1.0;
    }

    ScreenWalk walk = StartWalk( camera, size, world, kGrassLength, kGrassLongest );
    float occlusion = 0.0;

    for ( uint step = 0; step < kGrassSteps; ++step ) {
        float3 view = walk.mStart + walk.mDirection * lerp( kGrassFirstTravel, walk.mLength, ( float( step ) + 0.5 ) / float( kGrassSteps ) );
        float w;
        float2 uv = ProjectToScreen( camera, view, w );
        int2 place = int2( floor( uv * float2( size ) ) );
        if ( w <= 0.0 || any( place < 0 ) || any( place >= size ) ) {
            break;
        }
        if ( all( abs( place - pixel ) <= 1 ) ) {
            continue;
        }

        float coverage = textures[parameters.mGrassCoverage].Load( int3( place, 0 ) ).r;
        if ( coverage == 0.0 ) {
            continue;
        }

        float blade = CameraDistanceFromDepth( camera, textures[parameters.mGrassDepth].Load( int3( place, 0 ) ).r );
        float behind = -view.z - blade;
        float thickness = max( kGrassThickness, blade * 0.002 );
        if ( behind > kGrassBias && behind < thickness ) {
            occlusion = max( occlusion, coverage * saturate( 1.0 - behind / thickness ) );
        }
    }

    return 1.0 - occlusion * ( 1.0 - smoothstep( kGrassFadeStart, kGrassFadeEnd, distance ) );
}

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    int2 size;
    images[parameters.mOutput].GetDimensions( size.x, size.y );
    int2 pixel = int2( thread.xy );
    if ( any( pixel >= size ) ) {
        return;
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    DepthSurface surface = LoadDepthSurface( textures[parameters.mDepth], pixel, size, camera );
    float visibility = 1.0;

    if ( !surface.mIsSky ) {
        float noise = InterleavedGradientNoise( float2( pixel ), parameters.mNoise );
        float2 found = textures[parameters.mVisibility].Load( int3( pixel, 0 ) ).rg;
        visibility = ( parameters.mFlags & kSmoothBit ) != 0 ? SmoothVisibility( pixel, size, camera, surface, found, noise * 6.2831853 ) : found.r;

        // The stronger of the two instead of both: a map holds the same caster.
        if ( visibility > 0.0 ) {
            visibility = min( visibility, TraceContact( pixel, size, camera, surface, noise ) );
        }
        if ( visibility > 0.0 && parameters.mGrassDepth != kNoGrass ) {
            visibility = min( visibility, TraceGrass( pixel, size, camera, surface.mWorld, surface.mDistance ) );
        }
    }

    images[parameters.mOutput][pixel] = float4( surface.mDepth, visibility, 0.0, 0.0 );

    if ( parameters.mGrassOutput == kNoGrass ) {
        return;
    }
    // No depth is the same as this one.
    if ( parameters.mGrassDepth == kNoGrass ) {
        images[parameters.mGrassOutput][pixel] = float4( -1.0, 1.0, 0.0, 0.0 );
        return;
    }

    float depth = textures[parameters.mGrassDepth].Load( int3( pixel, 0 ) ).r;
    float seen = 1.0;
    if ( textures[parameters.mGrassCoverage].Load( int3( pixel, 0 ) ).r > 0.0 ) {
        float3 view = CameraViewFromDepth( camera, GetPixelNdc( pixel, size ), depth );
        seen = TraceGrass( pixel, size, camera, CameraWorldFromView( camera, view ), -view.z );
    }

    images[parameters.mGrassOutput][pixel] = float4( depth, seen, 0.0, 0.0 );
}
