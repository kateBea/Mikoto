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

// Clouds as a path-traced medium: the same Nubis density the raster march reads ( Clouds_Density:
// the voxel field or the cloudscape, eroded by the detail noise, shaped by graphs and interaction
// shapes ), tracked with null collisions instead of marched with a fixed step, so multiple
// scattering, shadows and the sky's light come from the path tracer itself.
//
// Each cloud is a medium of its own with a constant majorant, the largest extinction it can reach:
//
//   sigma_maj = max_c sigma_t[c] * density multiplier
//
// since the eroded density is at most the multiplier. Free-flight candidates are drawn against it
// ( delta tracking, Woodcock et al. 1965 ) and shadow rays weigh each candidate by
// 1 - sigma_t( x ) / sigma_maj ( ratio tracking, Novák et al. 2014 ), stopped by Russian roulette
// once the transmittance is small ( PBRT 14.2.3 ). The fields' signed distances are lower bounds
// on the distance to any density, so a tracker skips such gaps without sampling: the density, and
// with it the majorant, is zero there.
//
// https://pbr-book.org/4ed/Volume_Scattering/Transmittance
// https://jannovak.info/publications/ResidualRatioTracking/index.html
// Schneider, "Nubis Cubed", SIGGRAPH 2023 Advances in Real-Time Rendering.

#pragma once

#include "Clouds_Density.slang"
#include "Clouds_Phase.slang"

// A medium event's index names a cloud with this bit, beside the fog volumes' own indices.
static const uint kCloudMediumBit = 1u << 30;

// Gaps shorter than this many mean free paths are tracked instead of skipped: near a cloud's
// surface the distance shrinks, and skipping would take many short steps for nothing.
static const float kCloudSkipMinimumFreePaths = 0.25;

// Bounds on one tracker's steps. Skips are cheap, candidates evaluate the density. A tracker
// that reaches its bound stops there ( a hard cap for pathological rays, never met in practice
// with the roulette below ).
static const uint kCloudSkipSteps = 64;
static const uint kCloudTrackingSteps = 4096;

// Ratio tracking's Russian roulette ( PBRT's SampleT_maj users ): below this transmittance a
// shadow ray is ended with the probability below, and survivors are divided by what remains.
static const float kCloudRouletteThreshold = 0.05;
static const float kCloudRouletteTermination = 0.75;

// The clouds' frame record, when the path tracer traces them; none in the specialized shader
// that leaves volumes out ( kPathVolumes ).
uint GetSceneCloudCount() {
    return kPathVolumes && Parameters.mClouds != 0 ? LoadCloudsFrame( Parameters.mClouds ).mCloudCount : 0;
}

CloudsFrameData GetSceneClouds() {
    return LoadCloudsFrame( Parameters.mClouds );
}

bool IsCloudMedium( uint mediumIndex ) {
    return mediumIndex != kInvalidVolumeIndex && ( mediumIndex & kCloudMediumBit ) != 0;
}

uint GetCloudMediumIndex( uint mediumIndex ) {
    return mediumIndex & ~kCloudMediumBit;
}

float GetCloudMajorant( CloudRecord cloud ) {
    return max( cloud.mExtinction.x, max( cloud.mExtinction.y, cloud.mExtinction.z ) ) * max( cloud.mDensity, 0.0 );
}

// The density at a point, as the raster march evaluates it for a point query, kept under the
// majorant's bound.
float GetCloudDensity( CloudsFrameData frame, CloudRecord cloud, float3 position ) {
    return min( CloudDensity( frame, cloud, position, CloudField( frame, cloud, position ) ), max( cloud.mDensity, 0.0 ) );
}

// Extinction and scattering per unit density: the record's are per metre at density one.
MediumCoefficients GetCloudCoefficients( CloudRecord cloud, SampledWavelengths lambda ) {
    return GetMediumCoefficients( max( cloud.mExtinction.xyz - cloud.mScattering.xyz, 0.0 ), cloud.mScattering.xyz, lambda );
}

// Moves t past the empty space ahead: by the field's distance while it spans enough free paths.
float SkipCloudGap( CloudsFrameData frame, CloudRecord cloud, float3 origin, float3 direction, float t, float exit, float majorant ) {
    for ( uint step = 0; step < kCloudSkipSteps && t < exit; ++step ) {
        float gap = CloudField( frame, cloud, origin + direction * t ).x;

        if ( gap * majorant < kCloudSkipMinimumFreePaths ) {
            break;
        }

        t += gap;
    }

    return t;
}

// The next tentative collision with one cloud in [ entry, exit ), against its majorant scaled
// for spectral lanes; false when the ray leaves the interval first.
bool SampleCloudCandidate( CloudsFrameData frame, CloudRecord cloud, float3 origin, float3 direction, float entry, float exit,
    inout PcgRng random, float majorantScale, out float candidate, out float majorant ) {
    majorant = GetCloudMajorant( cloud ) * majorantScale;
    candidate = exit;

    if ( majorant <= 0.0 ) {
        return false;
    }

    float t = SkipCloudGap( frame, cloud, origin, direction, entry, exit, majorant );
    candidate = t - log( 1.0 - random.Get1D() ) / majorant;

    return candidate < exit;
}

// Ratio-tracked transmittance through one cloud over [ entry, exit ).
SampledSpectrum TrackCloudTransmittance( CloudsFrameData frame, CloudRecord cloud, float3 origin, float3 direction, float entry, float exit,
    inout PcgRng random, SampledWavelengths lambda, float majorantScale ) {
    float majorant = GetCloudMajorant( cloud ) * majorantScale;
    SampledSpectrum transmittance = SampledSpectrum( 1 );

    if ( majorant <= 0.0 ) {
        return transmittance;
    }

    SampledSpectrum extinction = GetCloudCoefficients( cloud, lambda ).mExtinction;
    float t = entry;

    for ( uint step = 0; step < kCloudTrackingSteps; ++step ) {
        t = SkipCloudGap( frame, cloud, origin, direction, t, exit, majorant );
        t -= log( 1.0 - random.Get1D() ) / majorant;

        if ( t >= exit ) {
            break;
        }

        float density = GetCloudDensity( frame, cloud, origin + direction * t );
        transmittance *= max( 1.0 - extinction * ( density / majorant ), 0.0 );

        if ( MaxComponent( transmittance ) < kCloudRouletteThreshold ) {
            if ( random.Get1D() < kCloudRouletteTermination ) {
                return SampledSpectrum( 0 );
            }

            transmittance /= 1.0 - kCloudRouletteTermination;
        }
    }

    return transmittance;
}

// Transmittance through every cloud that casts shadows, along a shadow segment.
SampledSpectrum SceneCloudTransmittance( float3 origin, float3 direction, float maximum, inout PcgRng random, SampledWavelengths lambda ) {
    SampledSpectrum transmittance = SampledSpectrum( 1 );
    uint count = GetSceneCloudCount();

    if ( count == 0 ) {
        return transmittance;
    }

    CloudsFrameData frame = GetSceneClouds();
    float majorantScale = GetMediumMajorantScale( lambda );

    for ( uint index = 0; index < count; ++index ) {
        CloudRecord cloud = LoadCloud( frame, index );
        float2 interval;

        if ( !HasCloudFlag( cloud, kCloudCastsShadows ) || !CloudInterval( cloud, origin, direction, interval ) ) {
            continue;
        }

        float entry = max( interval.x, 0.0 );
        float exit = min( interval.y, maximum );

        if ( exit > entry ) {
            transmittance *= TrackCloudTransmittance( frame, cloud, origin, direction, entry, exit, random, lambda, majorantScale );

            if ( !any( transmittance > 0 ) ) {
                return SampledSpectrum( 0 );
            }
        }
    }

    return transmittance;
}

// A cloud's single-scattering phase as the raster march uses it ( CloudPhase at anisotropy scale
// one ), as two lobes for the medium vertex: the legacy model's 0.85 HG( g ) + 0.15 HG( -0.2 ),
// or the droplet fit's ( 1 - w ) HG( g_HG ) + w Draine( g_D, alpha ). Higher orders scatter for
// real here, so the raster's per-order anisotropy decay does not apply.
void SetCloudPhase( CloudsFrameData frame, CloudRecord cloud, inout Surface surface ) {
    if ( frame.mPhaseModel == kCloudPhaseDroplet ) {
        CloudDropletPhase phase = GetCloudDropletPhase( cloud.mWind.w );
        surface.mAnisotropy = clamp( phase.mForward, -kCloudMaxAnisotropy, kCloudMaxAnisotropy );
        surface.mPhaseLobe = float4( clamp( phase.mBackward, -kCloudMaxAnisotropy, kCloudMaxAnisotropy ), phase.mWeight, phase.mAlpha, 0 );
        return;
    }

    surface.mAnisotropy = clamp( cloud.mScattering.w, -kCloudMaxAnisotropy, kCloudMaxAnisotropy );
    surface.mPhaseLobe = float4( kCloudLegacyBackwardG, 1.0 - kCloudLegacyForwardWeight, 0, 0 );
}
