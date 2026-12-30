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

// What the denoisers get from a path beside its light ( PathTracing_DenoiserOutput ): which surface a pixel
// shows, the ray that found it, and the light split into what that surface scattered diffusely, what it
// reflected, and the rest.
//
// A flat mirror or clear glass has no detail of its own; what matters is what it shows. A path goes through
// such surfaces to the first one that has a look, and so do the guides.
// https://developer.nvidia.com/blog/rendering-perfect-reflections-and-refractions-in-path-traced-games/

#pragma once

static const uint kSurfaceWithLook = 0;
static const uint kClearGlass = 1;
static const uint kFlatMirror = 2;

static const float kClearWeight = 0.9;
static const float kClearRoughness = 0.05;
static const float kClearOpacity = 0.99;
static const float kFlatNormalCosine = 0.9999;

/** Whether a surface only shows others. A curved mirror bends what it shows, so it counts as a surface with
 *  a look: its shading normal differs from its triangle's. */
uint GetClearSurfaceKind( Surface surface ) {
    OpenPbrPoint p = surface.mOpenPbr;

    if ( surface.mModel == MATERIAL_MEDIUM || surface.mModel == MATERIAL_HAIR || ( kPathDrawn && IsDrawnModel( surface.mModel ) ) || surface.mIsEmissionOnly ||
         p.mSpecularRoughness >= kClearRoughness || surface.mAlpha < kClearOpacity ) {
        return kSurfaceWithLook;
    }

    if ( kPathTransmission && p.mTransmissionWeight > kClearWeight && !any( surface.mScattering > 0.0 ) ) {
        return kClearGlass;
    }

    bool isCovered = ( kPathCoat && p.mCoatWeight > 0.0 ) || ( kPathFuzz && p.mFuzzWeight > 0.0 );
    bool isFlat = dot( surface.mNormal, surface.mGeometricNormal ) > kFlatNormalCosine;
    return kPathMetal && p.mMetalness > kClearWeight && isFlat && !isCovered ? kFlatMirror : kSurfaceWithLook;
}

#if defined( MKT_KNOWN_FIRST_HIT )
/** The camera ray's hit when the guides have found it already: the path starts from it instead of tracing
 *  the same ray again. */
struct KnownHit {
    Surface mSurface;
    Hit mHit;
    bool mHasSurface;
    bool mIsKnown;
};

static KnownHit gFirstHit = {};
#endif

#if defined( MKT_SPLIT_SIGNALS )
/** A path's light in parts: its sum is mDiffuse + mBase and the rest, which is specular. */
struct PathSignals {
    float3 mDiffuse;
    float3 mBase;            // unfiltered: emission, the background, fog
    float mDiffuseDistance;  // how far the bounce went, zero when it was not of this kind
    float mSpecularDistance;
};

static PathSignals gPathSignals = {};

// Set by ray generation: whether paths look through clear surfaces, as the guides do.
static bool gFollowsClearSurfaces = false;

/** Splits a path's light where the guides describe its surface: at the first vertex that has a look. */
struct SignalSplitter {
    SampledSpectrum mDiffuse;
    SampledSpectrum mBase;
    SampledSpectrum mShare;               // how much of the bounce's light is diffuse
    SampledSpectrum mRadianceBeforeBounce;
    float mDiffuseDistance;
    float mSpecularDistance;
    uint mClearKind;                      // of the clear surface the path is at
    bool mIsSplit;
    bool mIsDecided;                      // no later vertex can split the path anymore
    bool mAwaitsDistance;

    /** Whether the path is split at this vertex. Fog in front scatters light that no surface describes: such a
     *  path is left as it is. */
    [mutating] bool BeginVertex( Surface surface, bool isMediumVertex, SampledSpectrum radiance ) {
        mClearKind = kSurfaceWithLook;

        if ( mIsDecided ) {
            return false;
        }

        if ( isMediumVertex ) {
            mIsDecided = true;
            return false;
        }

        mClearKind = gFollowsClearSurfaces ? GetClearSurfaceKind( surface ) : kSurfaceWithLook;

        if ( mClearKind != kSurfaceWithLook ) {
            return false;
        }

        Split( radiance );
        return true;
    }

    [mutating] void BeginBounce( SampledSpectrum share, SampledSpectrum radiance ) {
        mShare = share;
        mRadianceBeforeBounce = radiance;
        mAwaitsDistance = true;
    }

    /** Leaves the vertex. Glass that reflected sent the path another way than the guides went: its light
     *  counts as a reflection of what the pixel shows. */
    [mutating] void EndVertex( bool isTransmitted, SampledSpectrum radiance ) {
        if ( mClearKind == kClearGlass && !isTransmitted ) {
            Split( radiance );
        }
    }

    [mutating] void RecordHitDistance( float distance ) {
        if ( !mAwaitsDistance ) {
            return;
        }

        mAwaitsDistance = false;

        if ( MaxComponent( mShare ) > 0.5 ) {
            mDiffuseDistance = distance;
        }
        else {
            mSpecularDistance = distance;
        }
    }

    PathSignals Finish( SampledSpectrum radiance, SampledWavelengths lambda ) {
        PathSignals signals;
        signals.mDiffuse = lambda.ToRgb( mIsSplit ? mDiffuse + mShare * ( radiance - mRadianceBeforeBounce ) : SampledSpectrum( 0.0 ) );
        signals.mBase = lambda.ToRgb( mIsSplit ? mBase : radiance );
        signals.mDiffuseDistance = mDiffuseDistance;
        signals.mSpecularDistance = mSpecularDistance;
        return signals;
    }

    [mutating] void Split( SampledSpectrum radiance ) {
        mBase = radiance;
        mRadianceBeforeBounce = radiance;
        mIsSplit = true;
        mIsDecided = true;
    }
};
#endif
