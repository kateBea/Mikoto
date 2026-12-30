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

// The camera path's first surface for ReSTIR ( Restir_Comp.slang ), written by
// the path tracer where the real-time mode resamples its light: one record per pixel, double-buffered
// so temporal reuse sees last frame's, and for ReSTIR GI the point its first bounce reached.
// CPU layout: RayTracingModule::RestirFrame.

#pragma once

// The ReSTIR frame: where this frame's and last frame's surface records and the reservoirs live.
// Zero in FrameParameters::mRestir when ReSTIR is off. CPU layout: RestirModule::RestirFrame.
struct RestirFrame {
    uint64_t mSurfaces;
    uint64_t mPreviousSurfaces;
    uint64_t mReservoirs;  // RTXDI's packed DI reservoirs, three arrays of the image's size
    uint64_t mGiSamples;   // this frame's first-bounce samples ( RestirGiSample )
    uint64_t mGiReservoirs;// RTXDI's packed GI reservoirs, three arrays
    uint2 mDimensions;
    uint mFrameIndex;
    uint mHistoryValid;// zero after a cut, a resize or a change of lights
    uint mColorImage;  // the denoisers' noisy color, where shading adds the resampled light
    uint mSamples;     // camera samples the colour averages: resampled light is added once, divided by it
    uint mLightCandidates;
    uint mFlags;       // kRestirDirect, kRestirIndirect, kRestirPath
    uint64_t mPtReservoirs;// RTXDI's packed PT reservoirs, three arrays
    uint mDiffuseImage; // the same light in parts, or zero ( PathTracing_DenoiserOutput )
    uint mSpecularImage;
    uint64_t mPtShifts;    // RestirPtShift, a row-major array: each pixel's path moved to its partner
};

static const uint kRestirDirect = 1u;  // ReSTIR DI owns the first surface's direct light
static const uint kRestirIndirect = 2u;// ReSTIR GI owns its first bounce's indirect light
static const uint kRestirPath = 4u;    // ReSTIR PT owns all the light after the first surface's bounce
static const uint kRestirDiffuse = 8u; // only what the first surface scatters diffusely ( raster's indirect light )
static const uint kRestirLamps = 16u;  // direct light comes from lamps alone: raster has the suns, the sky and glowing meshes

// Where the first surface's BSDF bounce arrived, and the light that came back from there ( ReSTIR GI's
// initial sample ). The pdf is zero where the bounce is not reused: a mirror, a transmission, a
// subsurface walk, a medium, or no path.
struct RestirGiSample {
    float4 mPositionPdf;// the second vertex; w the bounce's solid-angle pdf
    float4 mNormal;
    float4 mRadiance;   // RGB radiance arriving at the first surface from it
};

struct RestirSurface {
    float4 mPositionDepth;  // world position, distance along the camera ray
    float4 mNormalRoughness;// shading normal, specular alpha ( perceptual roughness squared )
    float4 mViewValid;      // towards the camera; w one where the pixel holds a surface
    float4 mDiffuse;        // the denoiser guides' diffuse albedo ( GetSurfaceGuideAlbedos ); w one without a path of its own
    float4 mSpecular;       // their specular albedo
    uint4 mHit;             // instance, triangle and barycentrics, to evaluate the exact surface again
};

// Set by the denoisers' frame for its first camera sample: that path's first surface vertex writes its
// record and leaves direct light to ReSTIR ( TracePathWithHitDistance ). It needs its start value, as every static here does:
// variants without a denoiser never set it, and an undefined one sent them to a frame that isn't there.
static bool gWritesRestirSurface = false;
// Where records go: the pixel being traced, or the pixel of indirect light it stands for.
static uint2 gRestirPixel = uint2( 0 );
#if defined( MKT_HYBRID_SIGNALS )
// Set by hybrid ray generation: the solid-angle density of the bounce a path starts with, whose light ReSTIR GI
// takes. Zero leaves it to the path.
static float gFirstBouncePdf = 0.0;
#endif

RestirFrame LoadRestirFrame() {
    return LoadBufferValue<RestirFrame>( Parameters.mRestir, 0 );
}

uint GetRestirSurfaceIndex( RestirFrame frame, uint2 pixel ) {
    return pixel.y * frame.mDimensions.x + pixel.x;
}

// A surface's record, seen along view at hit's distance along the ray that reached it.
RestirSurface MakeRestirSurfaceRecord( Surface surface, Hit hit, float3 view ) {
    float3 diffuse;
    float3 specular;
    GetSurfaceGuideAlbedos( surface, dot( surface.mNormal, view ), diffuse, specular );
    float roughness = surface.mOpenPbr.mSpecularRoughness;

    RestirSurface record;
    record.mPositionDepth = float4( surface.mPosition, hit.mDistance );
    record.mNormalRoughness = float4( surface.mNormal, roughness * roughness );
    record.mViewValid = float4( view, 1.0 );
    record.mDiffuse = float4( diffuse, 0.0 );
    record.mSpecular = float4( specular, 0.0 );
    record.mHit = uint4( hit.mInstance, hit.mTriangle, asuint( hit.mBarycentrics ) );
    return record;
}

void StoreRestirSurface( uint2 pixel, Surface surface, Hit hit, float3 view ) {
    RestirFrame frame = LoadRestirFrame();
    StoreBufferValue( frame.mSurfaces, GetRestirSurfaceIndex( frame, pixel ) * sizeof( RestirSurface ), MakeRestirSurfaceRecord( surface, hit, view ) );
}

// Limits of what counts as the same surface in the last frame.
static const float kRestirHistoryNormalCosine = 0.6;
static const float kRestirHistoryDepthChange = 0.1;

/** Whether the last frame has light for a surface that was motion pixels away. */
bool HasRestirHistory( RestirFrame frame, uint2 pixel, float2 motion, Surface surface, Hit hit ) {
    float2 place = float2( pixel ) + 0.5 + motion;

    if ( frame.mHistoryValid == 0 || any( place < 0.0 ) || any( place >= float2( frame.mDimensions ) ) ) {
        return false;
    }

    RestirSurface last = LoadBufferValue<RestirSurface>( frame.mPreviousSurfaces, GetRestirSurfaceIndex( frame, uint2( place ) ) * sizeof( RestirSurface ) );
    return last.mViewValid.w > 0.0 && dot( last.mNormalRoughness.xyz, surface.mNormal ) >= kRestirHistoryNormalCosine &&
           abs( last.mPositionDepth.w - hit.mDistance ) <= kRestirHistoryDepthChange * hit.mDistance;
}

/** The surface of a pixel that goes without a path in this frame ( base/SparsePaths.slang ): it lives on reused ones. */
void StoreRestirSurfaceWithoutPath( uint2 pixel, Surface surface, Hit hit, float3 view ) {
    RestirFrame frame = LoadRestirFrame();
    RestirSurface record = MakeRestirSurfaceRecord( surface, hit, view );
    record.mDiffuse.w = 1.0;
    StoreBufferValue( frame.mSurfaces, GetRestirSurfaceIndex( frame, pixel ) * sizeof( RestirSurface ), record );
}

// A pixel the path tracer leaves without a surface ( sky, media, the shadow catcher ) stays invalid.
void ClearRestirSurface( uint2 pixel ) {
    RestirFrame frame = LoadRestirFrame();
    StoreBufferValue( frame.mSurfaces, GetRestirSurfaceIndex( frame, pixel ) * sizeof( RestirSurface ), ( RestirSurface )0 );

    if ( ( frame.mFlags & kRestirIndirect ) != 0 ) {
        StoreBufferValue( frame.mGiSamples, GetRestirSurfaceIndex( frame, pixel ) * sizeof( RestirGiSample ), ( RestirGiSample )0 );
    }
}

void StoreRestirGiSample( uint2 pixel, float3 position, float3 normal, float3 radiance, float pdf ) {
    RestirFrame frame = LoadRestirFrame();
    RestirGiSample sample;
    sample.mPositionPdf = float4( position, pdf );
    sample.mNormal = float4( normal, 0.0 );
    sample.mRadiance = float4( radiance, 0.0 );
    StoreBufferValue( frame.mGiSamples, GetRestirSurfaceIndex( frame, pixel ) * sizeof( RestirGiSample ), sample );
}

// A sky hit stands as a point this far out along the bounce, facing back.
static const float kRestirSkyDistance = 1e6;

// Smooth surfaces keep their own bounce: a neighbour's point seen through a narrow lobe is almost
// never in it, so reconnection would only add noise ( Bevy Solari skips them alike ).
static const float kRestirGiMinimumRoughness = 0.2;
