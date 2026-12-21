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

// RTXDI's application bridge ( RAB_* ) over the path tracer, for ReSTIR DI and GI ( Restir_Comp.slang ).
// Only RTXDI's reservoirs and its temporal and spatial resampling are used; initial candidates come
// from Mikoto's own light sampling ( SampleLight's light tree, the sky's importance table ) and, for
// GI, from the path tracer's own first bounce ( Restir_Surface ).
//
// ReSTIR DI:
// A reservoir's sample is a light and a UV that names a point on it independently of the surface,
// so a neighbour or the next frame resamples the very same point:
//   emissive triangle: the point's barycentrics; the sample lives in area measure, its target
//                      carries the geometry term |cos θ_l| / d²
//   sky:               the direction, octahedrally encoded; solid-angle measure
//   analytical lights: the UV handed to SampleAnalyticalLight. Point, spot and directional lights
//                      are deltas; a sized light maps the UV from the shading point, a small bias
//                      under reuse.
// Each candidate's source density is in its light's own measure; resampling only compares a
// sample with itself, so the measures never mix.
//
// ReSTIR GI: a reservoir's sample is the point the first bounce reached, its normal and the radiance
// that came back from it ( Ouyang et al., "ReSTIR GI", HPG 2021 ). Reuse at another surface reconnects
// to that point; RTXDI scales the reused weight by the Jacobian of the change of solid angle,
//   |J| = ( cos φ_new · d_old² ) / ( cos φ_old · d_new² ),
// φ the angle at the sample point, d the distance to it.
//
// Wyman et al., "A Gentle Introduction to ReSTIR", SIGGRAPH 2023 Courses;
// https://github.com/NVIDIA-RTX/RTXDI-Library

#pragma once

#include "Restir_Surface.slang"

#include "Rtxdi/Utils/RandomSamplerState.hlsli"
#include "Rtxdi/DI/Reservoir.hlsli"
#include "Rtxdi/GI/ReSTIRGIParameters.h"

// Reservoirs in device-address buffers; spatial neighbours from an R2 sequence mapped to the unit
// disk instead of RTXDI's precomputed offset buffer.
static RWBufferReference<RTXDI_PackedDIReservoir> gRestirReservoirs;
static RWBufferReference<RTXDI_PackedGIReservoir> gRestirGiReservoirs;

static const float2 kRestirR2Steps = float2( 0.7548776662, 0.5698402910 );

struct RestirNeighborOffsets {
    __subscript( uint index ) -> float2 {
        get {
            return SampleConcentricDisk( frac( 0.5 + float( index ) * kRestirR2Steps ) );
        }
    }
};

static RestirNeighborOffsets gRestirNeighborOffsets;

#define RTXDI_LIGHT_RESERVOIR_BUFFER gRestirReservoirs
#define RTXDI_GI_RESERVOIR_BUFFER gRestirGiReservoirs
#define RTXDI_NEIGHBOR_OFFSETS_BUFFER gRestirNeighborOffsets
// No visibility rays inside resampling: the final shading traces the one that counts.
#define RTXDI_ALLOWED_BIAS_CORRECTION RTXDI_BIAS_CORRECTION_BASIC
#define RTXDI_GI_ALLOWED_BIAS_CORRECTION RTXDI_BIAS_CORRECTION_BASIC

// Light kinds in a reservoir's light index: kind in the top bits under RTXDI's valid bit.
static const uint kRestirLightKindShift = 28;
static const uint kRestirLightIndexMask = ( 1u << kRestirLightKindShift ) - 1u;

uint EncodeRestirLight( uint kind, uint index ) {
    return ( kind << kRestirLightKindShift ) | ( index & kRestirLightIndexMask );
}

// ---------------------------------------------------------------------------------------------
// Surfaces
// ---------------------------------------------------------------------------------------------

struct RAB_Surface {
    RestirSurface mRecord;
};

struct RAB_Material {
    float3 mDiffuse;
    float3 mSpecular;
    float mRoughness;
};

RAB_Surface RAB_EmptySurface() {
    return ( RAB_Surface )0;
}

RAB_Surface RAB_GetGBufferSurface( int2 pixel, bool previousFrame ) {
    RestirFrame frame = LoadRestirFrame();

    if ( any( pixel < 0 ) || any( uint2( pixel ) >= frame.mDimensions ) ) {
        return RAB_EmptySurface();
    }

    RAB_Surface surface;
    surface.mRecord = LoadBufferValue<RestirSurface>( previousFrame ? frame.mPreviousSurfaces : frame.mSurfaces,
        GetRestirSurfaceIndex( frame, uint2( pixel ) ) * sizeof( RestirSurface ) );
    return surface;
}

bool RAB_IsSurfaceValid( RAB_Surface surface ) {
    return surface.mRecord.mViewValid.w > 0.0;
}

float3 RAB_GetSurfaceWorldPos( RAB_Surface surface ) {
    return surface.mRecord.mPositionDepth.xyz;
}

float3 RAB_GetSurfaceNormal( RAB_Surface surface ) {
    return surface.mRecord.mNormalRoughness.xyz;
}

float RAB_GetSurfaceLinearDepth( RAB_Surface surface ) {
    return surface.mRecord.mPositionDepth.w;
}

RAB_Material RAB_GetMaterial( RAB_Surface surface ) {
    RAB_Material material;
    material.mDiffuse = surface.mRecord.mDiffuse.rgb;
    material.mSpecular = surface.mRecord.mSpecular.rgb;
    material.mRoughness = surface.mRecord.mNormalRoughness.w;
    return material;
}

// Neighbours reuse each other's samples only on alike materials ( RTXDI's sample uses the same
// tolerances ): roughness and reflectances close in luminance.
static const float kRestirRoughnessTolerance = 0.5;
static const float3 kRestirLuminance = float3( 0.2126, 0.7152, 0.0722 );// Rec. 709
static const float kRestirReflectanceTolerance = 0.25;

bool RAB_AreMaterialsSimilar( RAB_Material a, RAB_Material b ) {
    return abs( a.mRoughness - b.mRoughness ) <= kRestirRoughnessTolerance &&
           abs( dot( a.mDiffuse - b.mDiffuse, kRestirLuminance ) ) <= kRestirReflectanceTolerance &&
           abs( dot( a.mSpecular - b.mSpecular, kRestirLuminance ) ) <= kRestirReflectanceTolerance;
}

// The exact surface a record names, as the path tracer evaluates it ( shading and ReSTIR PT ).
Surface EvaluateRestirSurface( RAB_Surface surface ) {
    float3 view = surface.mRecord.mViewValid.xyz;
    uint4 hit = surface.mRecord.mHit;
    Surface exact = EvaluateSurface( hit.x, hit.y, asfloat( hit.zw ), false, view );
    exact.mIsFrontFace = dot( exact.mGeometricNormal, view ) >= 0.0;
    return exact;
}

int2 RAB_ClampSamplePositionIntoView( int2 pixel, bool previousFrame ) {
    return clamp( pixel, int2( 0 ), int2( LoadRestirFrame().mDimensions ) - 1 );
}

// ---------------------------------------------------------------------------------------------
// Lights
// ---------------------------------------------------------------------------------------------

struct RAB_LightInfo {
    uint mKind;// kSampledLight*
    uint mIndex;
};

struct RAB_LightSample {
    float3 mPosition;    // on the light; kRestirSkyDistance along the direction for infinite lights
    float3 mDirection;   // from the surface towards the light
    float3 mRadiance;    // RGB radiance arriving along it, attenuation included
    float mGeometry;     // the measure's factor: |cos θ_l| / d² for triangles, one otherwise
    float mDistance;     // shadow ray length; zero for infinite lights
    float mSolidAnglePdf;// the density of this direction for the sample's UV ( ReSTIR PT's reconnection ):
                         // d² / ( |cos θ_l| A ) for triangles, the sky table's for the sky, the light's own
                         // for sized lights, one for deltas
    bool mIsInfinite;
};

RAB_LightInfo RAB_EmptyLightInfo() {
    return ( RAB_LightInfo )0;
}

RAB_LightSample RAB_EmptyLightSample() {
    return ( RAB_LightSample )0;
}

RAB_LightInfo RAB_LoadLightInfo( uint index, bool previousFrame ) {
    RAB_LightInfo light;
    light.mKind = index >> kRestirLightKindShift;
    light.mIndex = index & kRestirLightIndexMask;
    return light;
}

// The scene's lights keep their indices while they are unchanged; a change drops the history
// ( RestirFrame::mHistoryValid ).
int RAB_TranslateLightIndex( uint index, bool currentToPrevious ) {
    return int( index );
}

// A surface for the light functions that read only where the light is seen from.
Surface MakeRestirLightReceiver( RAB_Surface surface ) {
    Surface receiver = ( Surface )0;
    receiver.mPosition = RAB_GetSurfaceWorldPos( surface );
    receiver.mNormal = RAB_GetSurfaceNormal( surface );
    receiver.mGeometricNormal = receiver.mNormal;
    return receiver;
}

float2 EncodeRestirDirection( float3 direction ) {
    float3 n = direction / ( abs( direction.x ) + abs( direction.y ) + abs( direction.z ) );
    float2 folded = n.z >= 0.0 ? n.xy : ( 1.0 - abs( n.yx ) ) * float2( n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0 );
    return folded * 0.5 + 0.5;
}

float3 DecodeRestirDirection( float2 uv ) {
    float2 f = uv * 2.0 - 1.0;
    float3 n = float3( f, 1.0 - abs( f.x ) - abs( f.y ) );
    float t = saturate( -n.z );
    n.xy += float2( n.x >= 0.0 ? -t : t, n.y >= 0.0 ? -t : t );
    return normalize( n );
}

RAB_LightSample RAB_SamplePolymorphicLight( RAB_LightInfo light, RAB_Surface surface, float2 uv ) {
    RAB_LightSample result = RAB_EmptyLightSample();
    float3 position = RAB_GetSurfaceWorldPos( surface );

    if ( light.mKind == kSampledLightEnvironment ) {
        result.mDirection = DecodeRestirDirection( uv );
        result.mRadiance = EvaluateEnvironmentRadiance( result.mDirection );
        result.mGeometry = 1.0;
        result.mSolidAnglePdf = Parameters.mEnvironmentDistribution != 0 ? GetSkyDirectionPDF( Parameters.mEnvironmentDistribution, result.mDirection )
                                                                         : 1.0 / ( 4.0 * PI );
        result.mPosition = position + result.mDirection * kRestirSkyDistance;
        result.mIsInfinite = true;
        return result;
    }

    if ( light.mKind == kSampledLightEmitter ) {
        EmitterRecord emitter = LoadEmitter( light.mIndex );
        Surface source = EvaluateSurface( emitter.mInstance, emitter.mTriangle, uv );
        float3 delta = source.mPosition - position;
        float distance2 = dot( delta, delta );

        if ( distance2 <= 0.0 ) {
            return result;
        }

        result.mDistance = sqrt( distance2 );
        result.mDirection = delta / result.mDistance;
        float cosine = dot( source.mGeometricNormal, -result.mDirection );

        if ( ( !source.mIsEmissionTwoSided && cosine <= 0.0 ) || ( source.mAlphaMode == 1 && source.mAlpha < source.mCutoff ) ) {
            return result;
        }

        result.mPosition = GetOffsetRayOrigin( source, position - source.mPosition );
        result.mRadiance = GetSurfaceEmission( source, -result.mDirection ) * ( source.mAlphaMode == 2 ? source.mAlpha : 1.0 );
        result.mGeometry = abs( cosine ) / distance2;
        result.mSolidAnglePdf = emitter.mArea > 0.0 && result.mGeometry > 0.0 ? 1.0 / ( result.mGeometry * emitter.mArea ) : 0.0;
        return result;
    }

    if ( light.mKind == kSampledLightDirectional || light.mKind == kSampledLightAnalytical ) {
        LightSample sample = SampleAnalyticalLight( MakeRestirLightReceiver( surface ), light.mIndex, uv, RgbWavelengths() );

        if ( sample.mPDF <= 0.0 ) {
            return result;
        }

        result.mDirection = sample.mDirection;
        result.mRadiance = sample.mRadiance.xyz;
        result.mGeometry = sample.mIsDelta ? 1.0 : 1.0 / sample.mPDF;
        result.mSolidAnglePdf = sample.mIsDelta ? 1.0 : sample.mPDF;
        result.mIsInfinite = sample.mIsInfinite;
        result.mPosition = sample.mIsInfinite ? position + sample.mDirection * kRestirSkyDistance : sample.mTarget;
        result.mDistance = sample.mIsInfinite ? 0.0 : length( sample.mTarget - position );
    }

    return result;
}

// The target function: an RGB estimate of the light reflected towards the camera, Lambert plus a
// GGX lobe on the denoiser guides' albedos. It only steers resampling; shading evaluates the exact
// BSDF, so its approximations cost variance, never bias.
static const float kRestirMinimumAlpha = 1e-3;

float3 EvaluateRestirReflectance( RAB_Surface surface, float3 toLight ) {
    float3 n = RAB_GetSurfaceNormal( surface );
    float3 v = surface.mRecord.mViewValid.xyz;
    float cosLight = dot( n, toLight );
    float cosView = dot( n, v );

    if ( cosLight <= 0.0 || cosView <= 0.0 ) {
        return 0.0;
    }

    float alpha = max( surface.mRecord.mNormalRoughness.w, kRestirMinimumAlpha );
    float3 h = normalize( v + toLight );
    float cosHalf = saturate( dot( n, h ) );
    float alpha2 = alpha * alpha;
    float denominator = cosHalf * cosHalf * ( alpha2 - 1.0 ) + 1.0;
    float d = alpha2 / ( PI * denominator * denominator );

    return surface.mRecord.mDiffuse.rgb * INV_PI * cosLight + surface.mRecord.mSpecular.rgb * d / ( 4.0 * cosView );
}

float RAB_GetLightSampleTargetPdfForSurface( RAB_LightSample sample, RAB_Surface surface ) {
    if ( sample.mGeometry <= 0.0 ) {
        return 0.0;
    }

    return dot( EvaluateRestirReflectance( surface, sample.mDirection ) * sample.mRadiance, kRestirLuminance ) * sample.mGeometry;
}

static const uint kRestirVisibilitySalt = 0x52564953u;// "RVIS"

// Whether a light sample is seen from a surface: one shadow ray from the exact surface.
bool IsRestirLightVisible( Surface surface, RAB_LightSample sample ) {
    float3 direction = sample.mDirection;
    float maximum = RAY_MAX_DISTANCE;

    if ( !sample.mIsInfinite && !GetShadowSegment( surface, sample.mPosition, direction, maximum ) ) {
        return false;
    }

    PathSampler random = StartPixelSample( uint2( 0 ), uint2( 1 ), 1, 0, kRestirVisibilitySalt );
    return any( ShadowTransmittance( surface, direction, maximum, LoadCameraMedia(), random, RgbWavelengths() ).xyz > 0.0 );
}

// ReSTIR DI and GI resample without visibility rays ( RTXDI_BIAS_CORRECTION_BASIC ), so for them this
// never runs. ReSTIR PT's shifts reconnect to light samples through it, with the same test as its
// initial paths ( Restir_PathTracer ).
bool RAB_GetConservativeVisibility( RAB_Surface surface, RAB_LightSample sample ) {
#if defined( MKT_RESTIR_PT )
    return IsRestirLightVisible( EvaluateRestirSurface( surface ), sample );
#else
    return true;
#endif
}

bool RAB_GetTemporalConservativeVisibility( RAB_Surface currentSurface, RAB_Surface previousSurface, RAB_LightSample sample ) {
    return true;
}

// ---------------------------------------------------------------------------------------------
// ReSTIR GI
// ---------------------------------------------------------------------------------------------

// The light the first surface reflects towards the camera from the sample point, in luminance.
float RAB_GetGISampleTargetPdfForSurface( float3 samplePosition, float3 sampleRadiance, RAB_Surface surface ) {
    float3 toSample = samplePosition - RAB_GetSurfaceWorldPos( surface );
    float distanceSquared = dot( toSample, toSample );

    if ( distanceSquared <= 0.0 ) {
        return 0.0;
    }

    return dot( EvaluateRestirReflectance( surface, toSample * rsqrt( distanceSquared ) ) * sampleRadiance, kRestirLuminance );
}

// A reuse that stretches the sample's solid angle over tenfold either way is dropped, the rest
// clamped to threefold, as RTXDI's sample does: past that the weight is mostly noise.
static const float kRestirMaxJacobian = 10.0;
static const float kRestirClampedJacobian = 3.0;

bool RAB_ValidateGISampleWithJacobian( inout float jacobian ) {
    if ( jacobian > kRestirMaxJacobian || jacobian < 1.0 / kRestirMaxJacobian ) {
        return false;
    }

    jacobian = clamp( jacobian, 1.0 / kRestirClampedJacobian, kRestirClampedJacobian );
    return true;
}

#include "Rtxdi/DI/ReservoirStorage.hlsli"
#include "Rtxdi/DI/TemporalResampling.hlsli"
#include "Rtxdi/DI/SpatialResampling.hlsli"
#include "Rtxdi/GI/Reservoir.hlsli"
#include "Rtxdi/GI/TemporalResampling.hlsli"
#include "Rtxdi/GI/SpatialResampling.hlsli"
