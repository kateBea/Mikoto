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

// Ray-traced light over raster shading: where a pixel's rays start, and which pixels trace them.
//
// Raster has already found the surface, so the first ray only looks around the distance it drew at.
// Indirect light is smooth, so at half resolution one pixel of four gathers it; RayTracingUpscale_Comp
// spreads it over the others with the guides every pixel leaves here.

#pragma once

// How far a surface may be from where raster drew it: levels of detail, last frame's skinning.
static const float kRasterDistanceTolerance = 0.01;
static const float kRasterDistanceSlack = 0.01;

/** The first surface of a pixel's camera ray. Hybrid lighting has none where raster drew no mesh: nothing
 *  there would use the light. */
bool IntersectFirstSurface( uint2 pixel, float3 origin, float3 direction, inout PathSampler random, out Surface surface, out Hit hit,
    bool shouldSkipTranslucentSurfaces = true ) {
    float start = 0.0;
    float maximum = RAY_MAX_DISTANCE;
    bool isShort = false;

    if ( Parameters.mFrame.w == 0 ) {
        float drawn = RayTextures[Parameters.mRasterDistances].Load( int3( pixel, 0 ) ).r;
        if ( drawn <= 0.0 ) {
            surface = ( Surface )0;
            hit = ( Hit )0;
            return false;
        }

        // From along the view axis to along the ray. An orthographic ray starts on the near plane.
        float distance = Parameters.mCamera.w != 0.0 ? drawn - GetViewEffects().mControl.z
                                                     : drawn / dot( direction, GetViewEffects().mLens.mForward.xyz );
        float slack = distance * kRasterDistanceTolerance + kRasterDistanceSlack;
        start = max( distance - slack, 0.0 );
        maximum = distance + slack - start;
        isShort = true;
    }

    // One call site for both rays: the whole scene is searched where the short one meets nothing.
    while ( true ) {
        if ( IntersectSurface( origin + direction * start, direction, maximum, random, surface, hit, shouldSkipTranslucentSurfaces ) ) {
            hit.mDistance += start;
            return true;
        }

        if ( !isShort ) {
            return false;
        }

        start = 0.0;
        maximum = RAY_MAX_DISTANCE;
        isShort = false;
    }

    return false;
}

/** The size of indirect light's pixels, in pixels: 2 at half resolution, else 1. */
uint GetIndirectScale() {
    return max( Parameters.mIndirectScale, 1u );
}

/** Whether a pixel gathers indirect light; GetIndirectPixel is where it goes. */
bool IsIndirectPixel( uint2 pixel ) {
    return all( pixel % GetIndirectScale() == 0u );
}

uint2 GetIndirectPixel( uint2 pixel ) {
    return pixel / GetIndirectScale();
}

/** What the upscale divides out before it blends pixels: the share of light the surface reflects, and its normal. */
void WriteUpscaleGuides( uint2 pixel, bool hasSurface, Surface surface, float3 toEye ) {
    if ( GetIndirectScale() == 1u ) {
        return;
    }

    float3 diffuse = float3( 0.0 );
    float3 specular = float3( 0.0 );
    if ( hasSurface ) {
        GetSurfaceGuideAlbedos( surface, dot( surface.mNormal, toEye ), diffuse, specular );
    }

    RayImages[Parameters.mUpscaleGuides.x][pixel] = float4( diffuse + specular, 1.0 );
    RayImages[Parameters.mUpscaleGuides.y][pixel] = float4( hasSurface ? surface.mNormal : float3( 0.0 ), 0.0 );
}
