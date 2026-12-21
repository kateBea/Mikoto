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

// Path guiding for the reference mode, the simple version: in each voxel of a world-space hash grid
// ( HashGrid.slang ), a histogram of the light arriving from each direction, learned from the
// renderer's own paths, and sampled beside the BSDF ( Müller et al., "Practical Path Guiding",
// 2017, with a fixed directional grid in place of their adaptive tree; Open PGL plays this part
// in Cycles ).
//
//   directions: 8 × 8 bins over Clarberg's equal-area square ( EqualAreaSquareToSphere ), so every
//               bin covers 4π / 64 steradians and a direction drawn uniformly within its bin has
//               density p_g( ω ) = ( w_bin / Σ w ) · 64 / 4π
//   training:   each guided-or-not bounce from an eligible surface adds L_i( ω ) / p( ω ), the
//               incident luminance over the density that drew ω, to its bin: a Monte Carlo
//               estimate of the light through that bin. The sums only grow while the view holds
//               still ( reference accumulation ); the resolve pass adds each frame's to the totals
//   sampling:   once a voxel has kPathGuidingMinSamples, a bounce draws from the guide with
//               probability α = kPathGuidingProbability and from the BSDF otherwise; either way its
//               density is the mixture α p_g + ( 1 − α ) p_bsdf, and next-event estimation weighs
//               its light samples against that same mixture ( GetGuidedScatteringPdf ), so the
//               estimator stays unbiased while the guide learns.
//
// Only rough, opaque surfaces are guided: a mirror's or a dielectric's delta lobes cannot be mixed
// with a density, and the BSDF alone samples them well.
// https://tom94.net/data/publications/mueller17practical/mueller17practical.pdf
// https://github.com/RenderKit/openpgl

#pragma once

#include "HashGrid.slang"

// CPU layout: RayTracingModule::PathGuidingFrame.
struct PathGuidingFrame {
    float4 mCamera;   // xyz the camera position the voxel levels follow
    uint64_t mKeys;    // the hash grid's keys
    uint64_t mSums;    // this frame's training: kPathGuidingBins fixed-point sums and a sample count per slot
    uint64_t mBins;    // the totals: kPathGuidingBins floats, their sum and the sample count per slot
    uint mCapacity;
    uint mFrameIndex;
    uint mReset;       // nonzero: the resolve pass clears every slot, and nothing guides or trains
    uint mPadding;
};

static const uint kPathGuidingResolution = 8;
static const uint kPathGuidingBins = kPathGuidingResolution * kPathGuidingResolution;
static const uint kPathGuidingSumWords = kPathGuidingBins + 1;  // the bins, then the sample count
static const uint kPathGuidingTotalWords = kPathGuidingBins + 2;// the bins, their sum, the sample count

// Coarser voxels than the radiance cache's: 1/4 m near the camera, about 1/8 of the distance, so
// each gathers enough samples to learn from.
static const float kPathGuidingMinVoxel = 0.25;
static const float kPathGuidingVoxelRatio = 1.0 / 8.0;

static const float kPathGuidingProbability = 0.5;
static const float kPathGuidingMinSamples = 256.0;

// Training values are summed as fixed point, each clamped so a frame's sums stay within 32 bits.
static const float kPathGuidingScale = 100.0;
static const float kPathGuidingMaxSample = 1.0e3;

// Surfaces rougher than this, with no transmission, subsurface or smooth coat, have no delta lobe.
static const float kPathGuidingMinRoughness = 0.25;

static const float3 kPathGuidingLuminance = float3( 0.2126, 0.7152, 0.0722 );// Rec. 709

PathGuidingFrame LoadPathGuidingFrame( uint64_t address ) {
    return LoadBufferValue<PathGuidingFrame>( address, 0 );
}

// The resolve pass ( PathGuiding_Comp ) needs only the layout above; the rest is the path tracer's.
#if !defined( MKT_PATH_GUIDING_RESOLVE )

HashGrid GetPathGuidingGrid( PathGuidingFrame frame ) {
    HashGrid grid;
    grid.mCamera = frame.mCamera.xyz;
    grid.mCapacity = frame.mCapacity;
    grid.mKeys = frame.mKeys;
    grid.mMinVoxel = kPathGuidingMinVoxel;
    grid.mVoxelRatio = kPathGuidingVoxelRatio;
    return grid;
}

uint GetPathGuidingBin( float3 direction ) {
    uint2 cell = min( uint2( EqualAreaSphereToSquare( direction ) * float( kPathGuidingResolution ) ), kPathGuidingResolution - 1u );
    return cell.y * kPathGuidingResolution + cell.x;
}

// The guide of the vertex being shaded. It is active from the vertex's next-event estimation to its
// bounce, so ConnectLightSample can weigh against it; a slot without enough samples only trains.
struct PathGuide {
    PathGuidingFrame mFrame;
    uint mSlot;
    float mTotal;
    bool mActive;
};

static PathGuide gPathGuide;

// Whether the beauty output guides its paths ( PathTracing_Pixel ); other outputs never do.
static bool gPathGuiding = false;

bool IsPathGuidingSurface( Surface surface ) {
    OpenPbrPoint material = surface.mOpenPbr;
    bool isSmoothCoat = material.mCoatWeight > 0.0 && material.mCoatRoughness < kPathGuidingMinRoughness;
    return surface.mModel != MATERIAL_MEDIUM && material.mSpecularRoughness >= kPathGuidingMinRoughness &&
           material.mTransmissionWeight <= 0.0 && material.mSubsurfaceWeight <= 0.0 && !isSmoothCoat;
}

// The vertex's guide: its voxel's slot ( claimed for training ) and, with enough samples, its totals.
void BeginPathGuide( PathGuidingFrame frame, float3 position, float3 normal ) {
    HashGrid grid = GetPathGuidingGrid( frame );
    gPathGuide.mFrame = frame;
    gPathGuide.mSlot = InsertHashGridSlot( grid, GetHashGridKey( grid, position, normal ) );
    gPathGuide.mTotal = 0.0;
    gPathGuide.mActive = false;

    if ( gPathGuide.mSlot == kHashGridInvalid ) {
        return;
    }

    uint offset = gPathGuide.mSlot * kPathGuidingTotalWords * sizeof( float );
    float2 totals = LoadRWBufferValue<float2>( frame.mBins, offset + kPathGuidingBins * sizeof( float ) );
    gPathGuide.mTotal = totals.x;
    gPathGuide.mActive = totals.x > 0.0 && totals.y >= kPathGuidingMinSamples;
}

void EndPathGuide() {
    gPathGuide.mActive = false;
    gPathGuide.mSlot = kHashGridInvalid;
}

float GetPathGuidePdf( float3 direction ) {
    uint offset = ( gPathGuide.mSlot * kPathGuidingTotalWords + GetPathGuidingBin( direction ) ) * sizeof( float );
    float weight = LoadRWBufferValue<float>( gPathGuide.mFrame.mBins, offset );
    return weight / gPathGuide.mTotal * float( kPathGuidingBins ) / ( 4.0 * PI );
}

// A bin in proportion to its total, then a uniform point within it.
float3 SamplePathGuide( float choice, float2 u ) {
    float target = choice * gPathGuide.mTotal;
    uint base = gPathGuide.mSlot * kPathGuidingTotalWords;
    uint bin = kPathGuidingBins - 1u;
    float sum = 0.0;

    for ( uint index = 0; index < kPathGuidingBins; ++index ) {
        sum += LoadRWBufferValue<float>( gPathGuide.mFrame.mBins, ( base + index ) * sizeof( float ) );

        if ( target < sum ) {
            bin = index;
            break;
        }
    }

    float2 cell = float2( bin % kPathGuidingResolution, bin / kPathGuidingResolution );
    return EqualAreaSquareToSphere( ( cell + u ) / float( kPathGuidingResolution ) );
}

// The density a guided vertex's bounce has in a direction ( next-event estimation's MIS weight ).
float GetGuidedScatteringPdf( float bsdfPdf, float3 direction ) {
    if ( !gPathGuide.mActive ) {
        return bsdfPdf;
    }

    return kPathGuidingProbability * GetPathGuidePdf( direction ) + ( 1.0 - kPathGuidingProbability ) * bsdfPdf;
}

// One-sample mixture of the guide and the BSDF's own sample.
BSDFSample GuideScatteringSample( Surface surface, float3 view, BSDFSample bsdf, inout PathSampler random, SampledWavelengths lambda ) {
    float strategy = random.Get1D();
    float choice = random.Get1D();
    float2 u = random.Get2D();

    if ( !gPathGuide.mActive || bsdf.mIsDelta ) {
        return bsdf;
    }

    BSDFSample result = bsdf;

    if ( strategy < kPathGuidingProbability ) {
        float bsdfPdf;
        result.mDirection = SamplePathGuide( choice, u );
        result.mValue = EvaluateBSDF( surface, view, result.mDirection, lambda, bsdfPdf );
        result.mPDF = GetGuidedScatteringPdf( bsdfPdf, result.mDirection );
        result.mIsTransmitted = dot( surface.mGeometricNormal, result.mDirection ) * dot( surface.mGeometricNormal, view ) < 0.0;
        result.mIsSubsurface = false;
        result.mEta = 1.0;
    }
    else {
        result.mPDF = GetGuidedScatteringPdf( bsdf.mPDF, bsdf.mDirection );
    }

    return result;
}

// Training: the bounces a path took from guided-eligible surfaces, and what it had gathered before
// each, so the light that came back along each is known at the path's end.
static const uint kPathGuidingTrainVertices = 4;

struct PathGuidingTraining {
    uint mSlots[kPathGuidingTrainVertices];
    uint mBins[kPathGuidingTrainVertices];
    float mInversePdf[kPathGuidingTrainVertices];
    SampledSpectrum mThroughput[kPathGuidingTrainVertices];// after the bounce
    SampledSpectrum mRadianceBefore[kPathGuidingTrainVertices];
    uint mCount;
};

void RecordPathGuidingBounce( inout PathGuidingTraining training, BSDFSample sample, SampledSpectrum throughput, SampledSpectrum radiance ) {
    if ( gPathGuide.mSlot == kHashGridInvalid || training.mCount >= kPathGuidingTrainVertices || sample.mIsDelta || sample.mPDF <= 0.0 ) {
        return;
    }

    training.mSlots[training.mCount] = gPathGuide.mSlot;
    training.mBins[training.mCount] = GetPathGuidingBin( sample.mDirection );
    training.mInversePdf[training.mCount] = 1.0 / sample.mPDF;
    training.mThroughput[training.mCount] = throughput;
    training.mRadianceBefore[training.mCount] = radiance;
    ++training.mCount;
}

void FinishPathGuidingTraining( PathGuidingFrame frame, PathGuidingTraining training, SampledSpectrum radiance, SampledWavelengths lambda ) {
    [unroll]
    for ( uint vertex = 0; vertex < kPathGuidingTrainVertices; ++vertex ) {
        if ( vertex < training.mCount ) {
            SampledSpectrum gathered = radiance - training.mRadianceBefore[vertex];
            SampledSpectrum incident = select( training.mThroughput[vertex] > 0.0, gathered / max( training.mThroughput[vertex], 1e-20 ), 0.0 );
            float luminance = max( dot( lambda.ToRgb( incident ), kPathGuidingLuminance ), 0.0 ) * training.mInversePdf[vertex];
            uint value = uint( min( luminance, kPathGuidingMaxSample ) * kPathGuidingScale + 0.5 );
            uint base = training.mSlots[vertex] * kPathGuidingSumWords;

            if ( value != 0u ) {
                InterlockedAddBufferUint( frame.mSums, ( base + training.mBins[vertex] ) * sizeof( uint ), value );
            }

            InterlockedAddBufferUint( frame.mSums, ( base + kPathGuidingBins ) * sizeof( uint ), 1u );
        }
    }
}
#endif
