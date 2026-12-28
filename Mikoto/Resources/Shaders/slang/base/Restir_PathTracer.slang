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

// ReSTIR PT, Mikoto's own ( Lin et al., "Generalized Resampled Importance Sampling: Foundations of
// ReSTIR", SIGGRAPH 2022; the design of RTXDI's PT: hybrid shift, reconnection, mixed measure ).
// RTXDI's PT headers are HLSL 2021 ( templates, mutating methods ) that Slang does not compile.
//
// A pixel's sample is a path from its first surface, traced by RGB path tracing over Mikoto's own
// pieces ( SampleBSDF, IntersectSurface, the light tree ), up to kRestirPtMaxBounces bounces of
// reflection ( transmission, subsurface walks and media stay with the main path, which also keeps
// the first bounce's emitter and sky hit, PathTracing_Integrator ):
//
//   light       next-event estimation at every vertex after the first ( the first one's direct light
//               belongs to ReSTIR DI or the main path ), and emission and sky reached through a delta
//               bounce after the first, which next-event estimation cannot reach; the two never
//               overlap, so no MIS
//   reconnection the first vertex x_k ( k ≥ 2 ) whose predecessor scattered through a rough lobe, lies
//               at least kRestirPtReconnectDistance away and is rough itself. A path borrowed by
//               another pixel re-traces its prefix up to x_k−1 from there with the same random numbers
//               ( random replay ), then connects straight to x_k and keeps the light x_k sent along the
//               original path ( the hybrid shift ). A path whose light comes from next-event estimation
//               at a vertex before any such x_k reconnects to the light point itself
//   measure     the prefix's bounces in primary sample space ( f / p ), the reconnecting bounce in
//               solid angle ( f, no p ), the suffix folded into the light it sends. So the target is
//                 p̂ = T_prefix · f( x_k−1 → x_k ) · cos · L_k,
//               the change of solid angle at a reconnection has the Jacobian
//                 |J| = ( cos θ'_k / d'² ) / ( cos θ_k / d² ),
//               and a light endpoint is fixed by its light and random numbers u, whose density is one
//
// Initial candidates are streamed by RIS with weight luminance( f / p ), whatever their measure,
// since p̂ / p is the path's ordinary estimate.
//
// https://research.nvidia.com/publication/2022-07_generalized-resampled-importance-sampling-foundations-restir
// https://github.com/NVIDIA-RTX/RTXDI ( Doc/RestirPT.md )

#pragma once

#include "Restir_Bridge.slang"

// Path length and reconnection, after RTXDI's defaults: up to 3 bounces from the first surface; a
// vertex reconnects only from a rough lobe ( perceptual roughness ≥ 0.2 at both ends ) over at
// least 10 cm, where the borrowed light barely depends on the direction it is seen from.
static const uint kRestirPtMaxBounces = 3;
static const float kRestirPtReconnectRoughness = 0.2;
static const float kRestirPtReconnectDistance = 0.1;

// The reservoir's layout word.
static const uint kRestirPtNoReconnection = 0;  // the whole path is replayed
static const uint kRestirPtSurfaceReconnection = 1;
static const uint kRestirPtLightReconnection = 2;// to the light point of next-event estimation
static const uint kRestirPtEndNee = 0;          // the path's light: next-event estimation
static const uint kRestirPtEndEmission = 1;     // emission behind a delta bounce
static const uint kRestirPtEndSky = 2;          // the sky behind a delta bounce
static const uint kRestirPtKindShift = 0;
static const uint kRestirPtEndShift = 2;
static const uint kRestirPtRcShift = 4;         // the reconnection vertex's index ( first surface: 1 )
static const uint kRestirPtLengthShift = 8;     // the light's vertex index
static const uint kRestirPtFieldMask = 0xfu;
static const uint kRestirPtTwoBits = 0x3u;

// Light randoms are kept in 16 bits each.
static const float kRestirPtUnitScale = 65535.0;

static const uint kRestirPtVertexSalt = 0x5054564bu;// "PTVK"

// 64 bytes. CPU layout: four uint4 a reservoir ( RayTracingRestir.cc ).
struct RestirPtReservoir {
    float3 mTarget;     // p̂ at the pixel the path belongs to, RGB
    float mWeight;      // W, the unbiased contribution weight
    float3 mRcPosition;
    float mM;
    float3 mRadiance;   // surface reconnection: the light x_k sends towards x_k−1; light endpoint:
                        // asfloat of the light word, the packed u and the third random
    float mRcGeometry;  // cos θ_k / d² seen from x_k−1 ( surface reconnection )
    uint mRcNormal;     // octahedral, 16:16
    uint mSeed;         // the bounces' random replay
    uint mLayout;
    uint mPadding;
};

uint GetRestirPtField( RestirPtReservoir reservoir, uint shift, uint mask ) {
    return ( reservoir.mLayout >> shift ) & mask;
}

uint MakeRestirPtLayout( uint kind, uint end, uint rcVertex, uint length ) {
    return ( kind << kRestirPtKindShift ) | ( end << kRestirPtEndShift ) | ( rcVertex << kRestirPtRcShift ) | ( length << kRestirPtLengthShift );
}

uint PackRestirPtUnit2( float2 value ) {
    uint2 bits = uint2( saturate( value ) * kRestirPtUnitScale + 0.5 );
    return bits.x | ( bits.y << 16 );
}

float2 UnpackRestirPtUnit2( uint value ) {
    return float2( value & 0xffffu, value >> 16 ) / kRestirPtUnitScale;
}

uint PackRestirPtNormal( float3 normal ) {
    return PackRestirPtUnit2( EncodeRestirDirection( normal ) );
}

float3 UnpackRestirPtNormal( uint value ) {
    return DecodeRestirDirection( UnpackRestirPtUnit2( value ) );
}

bool IsRestirPtValid( RestirPtReservoir reservoir ) {
    return reservoir.mM > 0.0 && reservoir.mWeight > 0.0;
}

// ---------------------------------------------------------------------------------------------
// Vertices
// ---------------------------------------------------------------------------------------------

// A bounce's sampler: the path's seed and the bounce's index, so replay draws the same numbers.
PathSampler MakeRestirPtSampler( uint seed, uint bounce ) {
    return StartPixelSample( uint2( 0 ), uint2( 1 ), 1, 0, HashRestirPt( seed ^ ( bounce * kRestirPtVertexSalt ) ) );
}

// PCG hash ( Jarzynski and Olano 2020 ).
uint HashRestirPt( uint value ) {
    uint state = value * 747796405u + 2891336453u;
    uint word = ( ( state >> ( ( state >> 28u ) + 4u ) ) ^ state ) * 277803737u;
    return ( word >> 22u ) ^ word;
}

bool IsRestirPtRough( Surface surface ) {
    return surface.mOpenPbr.mSpecularRoughness >= kRestirPtReconnectRoughness;
}

float3 GetRestirPtFacingNormal( Surface surface, float3 direction ) {
    return dot( surface.mGeometricNormal, direction ) > 0.0 ? -surface.mGeometricNormal : surface.mGeometricNormal;
}

// f · cos towards direction for light leaving along view.
float3 EvaluateRestirPtScattering( Surface surface, float3 view, float3 direction ) {
    float pdf;
    return EvaluateBSDF( surface, view, direction, RgbWavelengths(), pdf ).xyz * GetScatteringCosine( surface, direction );
}

// The light through a straight segment from surface to target: a shadow ray, no media.
bool IsRestirPtSegmentClear( Surface surface, float3 target ) {
    float3 direction;
    float maximum;

    if ( !GetShadowSegment( surface, target, direction, maximum ) ) {
        return false;
    }

    PathSampler random = StartPixelSample( uint2( 0 ), uint2( 1 ), 1, 0, kRestirPtVertexSalt );
    return any( ShadowTransmittance( surface, direction, maximum, LoadCameraMedia(), random, RgbWavelengths() ).xyz > 0.0 );
}

// ---------------------------------------------------------------------------------------------
// Light endpoints
// ---------------------------------------------------------------------------------------------

struct RestirPtLight {
    uint mWord;   // EncodeRestirLight
    float2 mU;    // the point's randoms, quantized
    float mChoice;// the sky table's cell choice, quantized
};

float3 PackRestirPtLight( RestirPtLight light ) {
    return float3( asfloat( light.mWord ), asfloat( PackRestirPtUnit2( light.mU ) ), asfloat( PackRestirPtUnit2( float2( light.mChoice, 0.0 ) ) ) );
}

RestirPtLight UnpackRestirPtLight( float3 packed ) {
    RestirPtLight light;
    light.mWord = asuint( packed.x );
    light.mU = UnpackRestirPtUnit2( asuint( packed.y ) );
    light.mChoice = UnpackRestirPtUnit2( asuint( packed.z ) ).x;
    return light;
}

// The light's point for its randoms, as seen from surface, and its contribution in the light's
// measure: f · cos · L · V / p_ω, p_ω the density of that direction for those randoms.
float3 EvaluateRestirPtLight( Surface surface, float3 view, RestirPtLight light ) {
    RAB_LightInfo info = RAB_LoadLightInfo( light.mWord, false );
    float2 uv = light.mU;

    if ( info.mKind == kSampledLightEnvironment ) {
        float directionPdf;
        uv = EncodeRestirDirection( SampleSkyDirection( Parameters.mEnvironmentDistribution, light.mChoice, light.mU, directionPdf ) );
    }
    else if ( info.mKind == kSampledLightEmitter ) {
        uv = SampleUniformTriangle( light.mU ).yz;
    }

    RAB_Surface receiver;
    receiver.mRecord = ( RestirSurface )0;
    receiver.mRecord.mPositionDepth.xyz = surface.mPosition;
    receiver.mRecord.mNormalRoughness.xyz = surface.mNormal;
    RAB_LightSample sample = RAB_SamplePolymorphicLight( info, receiver, uv );

    if ( sample.mGeometry <= 0.0 || sample.mSolidAnglePdf <= 0.0 || !any( sample.mRadiance > 0.0 ) ) {
        return 0.0;
    }

    float3 reflected = EvaluateRestirPtScattering( surface, view, sample.mDirection );

    if ( !any( reflected > 0.0 ) || !IsRestirLightVisible( surface, sample ) ) {
        return 0.0;
    }

    return reflected * sample.mRadiance / sample.mSolidAnglePdf;
}

// Next-event estimation: a light from the tree and randoms for its point, quantized first so a
// shift finds the same point. Returns the light's contribution over its tree probability.
float3 SampleRestirPtLight( Surface surface, float3 view, inout RTXDI_RandomSamplerState rng, out RestirPtLight light, out float pmf ) {
    light = ( RestirPtLight )0;
    pmf = 0.0;
    SampledLight picked = SampleLight( surface.mPosition, GetLightContextNormal( surface ), RTXDI_GetNextRandom( rng ), true );
    float choice = RTXDI_GetNextRandom( rng );
    float2 u = float2( RTXDI_GetNextRandom( rng ), RTXDI_GetNextRandom( rng ) );

    if ( picked.mKind == kSampledLightNone || picked.mPmf <= 0.0 ) {
        return 0.0;
    }

    light.mWord = EncodeRestirLight( picked.mKind, picked.mIndex );
    light.mU = UnpackRestirPtUnit2( PackRestirPtUnit2( u ) );
    light.mChoice = UnpackRestirPtUnit2( PackRestirPtUnit2( float2( choice, 0.0 ) ) ).x;
    pmf = picked.mPmf;
    return EvaluateRestirPtLight( surface, view, light ) / pmf;
}

// ---------------------------------------------------------------------------------------------
// Initial paths
// ---------------------------------------------------------------------------------------------

// The reconnection the path has found so far, and what candidates after it need.
struct RestirPtPrefix {
    uint mVertex;             // x_k's index, zero while none
    float3 mPosition;
    float3 mNormal;
    float mGeometry;          // cos θ_k / d²
    float3 mThroughputAtVertex;// T_prefix · f / p up to x_k: a later candidate's light over it is L_k
    float mBouncePdf;         // p( x_k−1 → x_k ), solid angle
};

struct RestirPtStream {
    RestirPtReservoir mSelected;
    float mWeightSum;
};

// Streams one candidate: its estimate f / p ( RGB ), its light endpoint and the reconnection it has.
void StreamRestirPtCandidate( inout RestirPtStream stream, inout RTXDI_RandomSamplerState rng, float3 estimate, uint end, uint length,
    RestirPtPrefix prefix, bool canReconnectToLight, RestirPtLight light, float lightPmf, uint seed ) {
    float weight = GetLuminance( estimate );

    if ( !( weight > 0.0 ) || !isfinite( weight ) ) {
        return;
    }

    stream.mWeightSum += weight;

    if ( RTXDI_GetNextRandom( rng ) * stream.mWeightSum >= weight ) {
        return;
    }

    RestirPtReservoir candidate = ( RestirPtReservoir )0;
    candidate.mSeed = seed;

    if ( prefix.mVertex != 0 ) {
        // p̂ = T_prefix · f · cos · L_k = ( f / p estimate ) · p( x_k−1 → x_k ).
        candidate.mTarget = estimate * prefix.mBouncePdf;
        candidate.mRcPosition = prefix.mPosition;
        candidate.mRcNormal = PackRestirPtNormal( prefix.mNormal );
        candidate.mRcGeometry = prefix.mGeometry;
        candidate.mRadiance = select( prefix.mThroughputAtVertex > 0.0, estimate / max( prefix.mThroughputAtVertex, 1e-20 ), 0.0 );
        candidate.mLayout = MakeRestirPtLayout( kRestirPtSurfaceReconnection, end, prefix.mVertex, length );
    }
    else if ( canReconnectToLight ) {
        // The light point is fixed by its randoms ( density one ): p̂ = estimate · P.
        candidate.mTarget = estimate * lightPmf;
        candidate.mRadiance = PackRestirPtLight( light );
        candidate.mLayout = MakeRestirPtLayout( kRestirPtLightReconnection, end, length, length );
    }
    else {
        // Replayed whole: the prefix in primary sample space and the light by its randoms.
        candidate.mTarget = estimate * ( end == kRestirPtEndNee ? lightPmf : 1.0 );
        candidate.mRadiance = end == kRestirPtEndNee ? PackRestirPtLight( light ) : float3( 0.0 );
        candidate.mLayout = MakeRestirPtLayout( kRestirPtNoReconnection, end, 0, length );
    }

    stream.mSelected = candidate;
}

// What the first surface mirrors may be a drawn character, so the traced path keeps that light ( TracePathWithHitDistance ).
bool IsRestirPtMirror( BSDFSample sample, uint bounce ) {
    return kPathDrawn && bounce == 1 && sample.mIsDelta;
}

// One path from the pixel's first surface, its light candidates streamed into a reservoir ( M = 1 ).
RestirPtReservoir GenerateRestirPtPath( RAB_Surface first, uint seed, inout RTXDI_RandomSamplerState rng ) {
    SampledWavelengths lambda = RgbWavelengths();
    Surface surface = EvaluateRestirSurface( first );
    float3 view = first.mRecord.mViewValid.xyz;
    float3 throughput = 1.0;

    RestirPtPrefix prefix = ( RestirPtPrefix )0;
    RestirPtStream stream = ( RestirPtStream )0;

    for ( uint bounce = 1; bounce <= kRestirPtMaxBounces; ++bounce ) {
        PathSampler random = MakeRestirPtSampler( seed, bounce );
        BSDFSample sample = SampleBSDF( surface, view, random, lambda );

        if ( sample.mPDF <= 0.0 || !any( sample.mValue > 0.0 ) || sample.mIsTransmitted || sample.mIsSubsurface || IsRestirPtMirror( sample, bounce ) ) {
            break;
        }

        float3 scattering = sample.mValue.xyz * GetScatteringCosine( surface, sample.mDirection );
        float3 before = throughput;
        throughput *= scattering / sample.mPDF;
        bool isRoughBounce = !sample.mIsDelta && IsRestirPtRough( surface );

        Surface hitSurface;
        Hit hit;
        float3 origin = GetOffsetRayOrigin( surface, sample.mDirection );

        if ( !IntersectSurface( origin, sample.mDirection, RAY_MAX_DISTANCE, random, hitSurface, hit ) ) {
            if ( sample.mIsDelta && bounce > 1 ) {
                StreamRestirPtCandidate( stream, rng, throughput * EvaluateEnvironmentRadiance( sample.mDirection ), kRestirPtEndSky, bounce + 1, prefix,
                    false, ( RestirPtLight )0, 0.0, seed );
            }

            break;
        }

        uint vertex = bounce + 1;
        view = -sample.mDirection;

        if ( prefix.mVertex == 0 && isRoughBounce && hit.mDistance >= kRestirPtReconnectDistance && IsRestirPtRough( hitSurface ) ) {
            float3 normal = GetRestirPtFacingNormal( hitSurface, sample.mDirection );
            prefix.mVertex = vertex;
            prefix.mPosition = hitSurface.mPosition;
            prefix.mNormal = normal;
            prefix.mGeometry = abs( dot( normal, view ) ) / ( hit.mDistance * hit.mDistance );
            prefix.mThroughputAtVertex = throughput;
            prefix.mBouncePdf = sample.mPDF;
        }

        surface = hitSurface;

        if ( sample.mIsDelta && bounce > 1 && any( surface.mEmission > 0.0 ) ) {
            float3 emission = lambda.Illuminant( GetSurfaceEmission( surface, view ) ).xyz;
            StreamRestirPtCandidate( stream, rng, throughput * emission, kRestirPtEndEmission, vertex, prefix, false, ( RestirPtLight )0, 0.0, seed );
        }

        RestirPtLight light;
        float lightPmf;
        float3 nee = SampleRestirPtLight( surface, view, rng, light, lightPmf );

        if ( any( nee > 0.0 ) ) {
            StreamRestirPtCandidate( stream, rng, throughput * nee, kRestirPtEndNee, vertex + 1, prefix, IsRestirPtRough( surface ), light, lightPmf, seed );
        }
    }

    RestirPtReservoir reservoir = stream.mSelected;
    float target = GetLuminance( reservoir.mTarget );
    reservoir.mM = target > 0.0 ? 1.0 : 0.0;
    reservoir.mWeight = target > 0.0 ? stream.mWeightSum / target : 0.0;
    return reservoir;
}

// ---------------------------------------------------------------------------------------------
// The shift
// ---------------------------------------------------------------------------------------------

// A path moved to another first surface: its target there and the Jacobian of the move; a zero
// target where it cannot move ( the replay misses, finds a reconnection earlier than the original,
// or the reconnection is hidden or not rough and far enough ).
struct RestirPtShift {
    float3 mTarget;
    float mJacobian;
};

RestirPtShift ShiftRestirPtPath( RestirPtReservoir reservoir, RAB_Surface destination ) {
    RestirPtShift result = ( RestirPtShift )0;
    SampledWavelengths lambda = RgbWavelengths();
    uint kind = GetRestirPtField( reservoir, kRestirPtKindShift, kRestirPtTwoBits );
    uint end = GetRestirPtField( reservoir, kRestirPtEndShift, kRestirPtTwoBits );
    uint rcVertex = GetRestirPtField( reservoir, kRestirPtRcShift, kRestirPtFieldMask );
    uint length = GetRestirPtField( reservoir, kRestirPtLengthShift, kRestirPtFieldMask );

    // Replay up to x_k−1 ( or the whole path ); the last replayed vertex is where it reconnects.
    uint lastVertex = kind == kRestirPtSurfaceReconnection ? rcVertex - 1 : ( kind == kRestirPtLightReconnection ? length - 1 : length );

    if ( kind == kRestirPtNoReconnection && end == kRestirPtEndNee ) {
        lastVertex = length - 1;
    }

    Surface surface = EvaluateRestirSurface( destination );
    float3 view = destination.mRecord.mViewValid.xyz;
    float3 throughput = 1.0;
    bool isLastBounceDelta = false;

    for ( uint vertex = 1; vertex < lastVertex; ++vertex ) {
        PathSampler random = MakeRestirPtSampler( reservoir.mSeed, vertex );
        BSDFSample sample = SampleBSDF( surface, view, random, lambda );

        if ( sample.mPDF <= 0.0 || !any( sample.mValue > 0.0 ) || sample.mIsTransmitted || sample.mIsSubsurface || IsRestirPtMirror( sample, vertex ) ) {
            return result;
        }

        throughput *= sample.mValue.xyz * GetScatteringCosine( surface, sample.mDirection ) / sample.mPDF;
        bool isRoughBounce = !sample.mIsDelta && IsRestirPtRough( surface );
        isLastBounceDelta = sample.mIsDelta;

        Surface hitSurface;
        Hit hit;
        float3 origin = GetOffsetRayOrigin( surface, sample.mDirection );

        if ( !IntersectSurface( origin, sample.mDirection, RAY_MAX_DISTANCE, random, hitSurface, hit ) ) {
            // A replayed sky endpoint: the original path ended in the sky behind this delta bounce.
            if ( kind == kRestirPtNoReconnection && end == kRestirPtEndSky && vertex + 1 == length && sample.mIsDelta ) {
                result.mTarget = throughput * EvaluateEnvironmentRadiance( sample.mDirection );
                result.mJacobian = 1.0;
            }

            return result;
        }

        // The shifted path must not find a reconnection before the original's: its inverse would
        // then reconnect elsewhere ( the shift would not be invertible ).
        bool wouldReconnect = isRoughBounce && hit.mDistance >= kRestirPtReconnectDistance && IsRestirPtRough( hitSurface );

        if ( wouldReconnect ) {
            return result;
        }

        surface = hitSurface;
        view = -sample.mDirection;
    }

    if ( kind == kRestirPtSurfaceReconnection ) {
        if ( !IsRestirPtRough( surface ) ) {
            return result;
        }

        float3 delta = reservoir.mRcPosition - surface.mPosition;
        float distance2 = dot( delta, delta );

        if ( distance2 < kRestirPtReconnectDistance * kRestirPtReconnectDistance ) {
            return result;
        }

        float3 direction = delta * rsqrt( distance2 );
        float3 normal = UnpackRestirPtNormal( reservoir.mRcNormal );
        float geometry = abs( dot( normal, direction ) ) / distance2;

        if ( geometry <= 0.0 || reservoir.mRcGeometry <= 0.0 || !IsRestirPtSegmentClear( surface, reservoir.mRcPosition ) ) {
            return result;
        }

        result.mTarget = throughput * EvaluateRestirPtScattering( surface, view, direction ) * reservoir.mRadiance;
        result.mJacobian = geometry / reservoir.mRcGeometry;
        return result;
    }

    if ( kind == kRestirPtLightReconnection || end == kRestirPtEndNee ) {
        if ( kind == kRestirPtLightReconnection && !IsRestirPtRough( surface ) ) {
            return result;
        }

        result.mTarget = throughput * EvaluateRestirPtLight( surface, view, UnpackRestirPtLight( reservoir.mRadiance ) );
        result.mJacobian = 1.0;
        return result;
    }

    // Emission behind the last replayed delta bounce.
    if ( end == kRestirPtEndEmission && isLastBounceDelta && any( surface.mEmission > 0.0 ) ) {
        result.mTarget = throughput * lambda.Illuminant( GetSurfaceEmission( surface, view ) ).xyz;
        result.mJacobian = 1.0;
    }

    return result;
}

// ---------------------------------------------------------------------------------------------
// Pairwise resampling
// ---------------------------------------------------------------------------------------------

// Two pixels that pick each other need each path moved once instead of twice ( reciprocal neighbors: Lin, Kettunen
// and Wyman, "ReSTIR PT Enhanced", 2026,
// https://research.nvidia.com/labs/rtr/publication/lin2026restirptenhanced/ ). So the moves may be made elsewhere.
//
// Combines the canonical reservoir ( this pixel's ) with one other ( last frame's, or a neighbour's ),
// with the generalized balance heuristic over the two domains ( GRIS, section 7 ):
//
//   m_c = M_c p̂_c( x_c ) / ( M_c p̂_c( x_c ) + M_o p̂_o( T_c→o x_c ) |J_c→o| )
//   m_o = M_o p̂_o( x_o ) / ( M_o p̂_o( x_o ) + M_c p̂_c( T_o→c x_o ) |J_o→c| )
//
// weights w = m · p̂_c( y ) · W · |J| for y the sample moved here, one chosen in proportion, and
// W = Σ w / p̂_c( chosen ). Each sample is shifted into the other's domain once, so both weights
// are exact. M is capped at maxHistory.
RestirPtReservoir CombineRestirPtReservoirs( RestirPtReservoir canonical, RestirPtShift toOther, RestirPtReservoir other, RestirPtShift toCanonical,
    float maxHistory, inout RTXDI_RandomSamplerState rng ) {
    if ( !IsRestirPtValid( other ) ) {
        return canonical;
    }

    other.mM = min( other.mM, maxHistory );
    float targetCanonical = GetLuminance( canonical.mTarget );
    float targetOther = GetLuminance( other.mTarget );

    float canonicalThere = GetLuminance( toOther.mTarget ) * toOther.mJacobian;
    float otherHere = GetLuminance( toCanonical.mTarget );

    float canonicalShare = canonical.mM * targetCanonical;
    float canonicalMis = canonicalShare > 0.0 ? canonicalShare / ( canonicalShare + other.mM * canonicalThere ) : 0.0;
    float otherShare = other.mM * targetOther;
    float otherMis = otherShare > 0.0 ? otherShare / ( otherShare + canonical.mM * otherHere * toCanonical.mJacobian ) : 0.0;

    float canonicalWeight = canonicalMis * targetCanonical * canonical.mWeight;
    float otherWeight = otherMis * otherHere * other.mWeight * toCanonical.mJacobian;
    canonicalWeight = isfinite( canonicalWeight ) ? canonicalWeight : 0.0;
    otherWeight = isfinite( otherWeight ) ? otherWeight : 0.0;
    float weightSum = canonicalWeight + otherWeight;

    RestirPtReservoir result = canonical;

    if ( weightSum <= 0.0 ) {
        result.mM = min( canonical.mM + other.mM, maxHistory );
        result.mWeight = 0.0;
        return result;
    }

    if ( RTXDI_GetNextRandom( rng ) * weightSum < otherWeight ) {
        // The other path, moved here: its reconnection now seen from this pixel's prefix.
        result = other;
        result.mTarget = toCanonical.mTarget;

        if ( GetRestirPtField( other, kRestirPtKindShift, kRestirPtTwoBits ) == kRestirPtSurfaceReconnection ) {
            result.mRcGeometry = other.mRcGeometry * toCanonical.mJacobian;
        }
    }

    float target = GetLuminance( result.mTarget );
    result.mM = min( canonical.mM + other.mM, maxHistory );
    result.mWeight = target > 0.0 ? weightSum / target : 0.0;
    return result;
}
