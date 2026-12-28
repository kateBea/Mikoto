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

// Rays that find the light around a point ( base/AmbientLight ), for the live volume and for baked probes.

#pragma once

// What an image of half floats keeps.
static const float kMaxAmbientLight = 60000.0;
static const float kSphereDensity = 1.0 / ( 4.0 * PI );

float3 GetSphereDirection( float2 random ) {
    float height = 1.0 - 2.0 * random.x;
    float radius = sqrt( max( 1.0 - height * height, 0.0 ) );
    float angle = 2.0 * PI * random.y;
    return float3( radius * cos( angle ), height, radius * sin( angle ) );
}

struct AmbientRay {
    float3 mDirection;
    float3 mLight;
    float mSky;      // one where the ray reaches the sky, when it is kept apart
    float mValidity; // zero where the ray left from inside something
};

/** Sums of light and of light times direction ( base/AmbientLight ). */
struct AmbientMoments {
    float4 mColors[3];
    float4 mSky;
    float mValidity;

    [mutating] void Add( AmbientRay ray ) {
        for ( uint channel = 0; channel < 3; ++channel ) {
            mColors[channel] += float4( 1.0, ray.mDirection ) * ray.mLight[channel] * ray.mValidity;
        }

        mSky += float4( 1.0, ray.mDirection ) * ray.mSky * ray.mValidity;
        mValidity += ray.mValidity;
    }

    [mutating] void Scale( float scale ) {
        for ( uint channel = 0; channel < 3; ++channel ) {
            mColors[channel] *= scale;
        }

        mSky *= scale;
        mValidity *= scale;
    }
};

/** The light along one of the rays that cover all directions evenly.
 *  @param bounces how often the light may bounce again after the first surface.
 *  @param isSkyApart leaves the sky's light out where the ray meets nothing else. */
AmbientRay TraceAmbientRay( float3 origin, float3 direction, inout PathSampler random, uint bounces, bool isSkyApart ) {
    AmbientRay result = ( AmbientRay )0;
    result.mDirection = direction;

    // The back of a one-sided surface: the point is inside something, or under a floor. Paths go through such
    // surfaces, so it has to be asked first.
    RayDesc nearest = { origin, 0.0, direction, RAY_MAX_DISTANCE };
    Hit hit = ( Hit )0;
    hit.mDistance = RAY_MISS_DISTANCE;
    TraceInlineRay( nearest, RAY_FLAG_NONE, RAY_VISIBLE_INSTANCES, hit );

    if ( hit.mDistance >= 0.0 ) {
        Surface surface = EvaluateSurface( hit.mInstance, hit.mTriangle, hit.mBarycentrics, true, -direction );

        if ( !surface.mIsDoubleSided && !surface.mIsAreaLight && surface.mAlphaMode == kAlphaModeOpaque && dot( surface.mGeometricNormal, direction ) > 0.0 ) {
            return result;
        }
    }

    result.mValidity = 1.0;
    gFirstHit.mHasSurface = hit.mDistance >= 0.0 && IntersectSurface( origin, direction, RAY_MAX_DISTANCE, random, gFirstHit.mSurface, gFirstHit.mHit );
    gFirstHit.mIsKnown = true;

    if ( isSkyApart && !gFirstHit.mHasSurface ) {
        result.mSky = 1.0;
        return result;
    }

    // Light sources count in full: nothing else looks for them from here.
    PreviousVertex previous = ( PreviousVertex )0;
    previous.mPosition = origin;
    previous.mBSDFPDF = kSphereDensity;
    previous.mIsSpread = true;
    result.mLight = clamp( TracePath( origin, direction, random, bounces, false, previous, RgbWavelengths() ).xyz, 0.0, kMaxAmbientLight );
    return result;
}
