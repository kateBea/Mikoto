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

// Layered BxDFs after PBRT v4, section 14.3: a Top interface over a Bottom one, separated by a slab
// of thickness d ( here a clear layer: no medium albedo ). Light that enters through the entry
// interface bounces between the two until it leaves, and the BxDF is the expected value of that
// random walk. f and PDF are estimated stochastically ( nSamples walks of at most maxDepth bounces,
// with Russian roulette ), seeded by the directions so the estimate is deterministic per pair.
//
// Transmittance through the slab along w ( 14.3.2 ): Tr( d, w ) = exp( -| d / w.z | ) for a unit
// extinction slab; d = 0 makes the layer an infinitely thin coat.
//
// CoatedDiffuseBxDF ( dielectric over diffuse ) is the coat over a glTF dielectric base;
// CoatedConductorBxDF ( dielectric over conductor ) is a clear-coated metal.

#pragma once

#include "BxDFs.slang"
#include "Sampling.slang"

// PBRT's LayeredBxDF defaults for coated materials ( maxdepth, nsamples ).
static const uint kLayeredMaxDepth = 10;
static const uint kLayeredSamples = 1;

// Russian roulette after this depth when the path weight falls below kLayeredRouletteThreshold.
static const uint kLayeredRouletteDepth = 3;
static const float kLayeredRouletteThreshold = 0.25;

// PDF estimates are mixed with the uniform-sphere density so they never vanish ( 14.3.3 ):
// pdf = lerp( 1 / ( 4 pi ), estimate, kLayeredPdfEstimateWeight ).
static const float kLayeredPdfEstimateWeight = 0.9;
static const float kUniformSpherePdf = 1.0 / ( 4.0 * kPi );

// Which parts of a layered BxDF to evaluate or sample. The path tracer's denoiser keeps the light
// reflected by the entry interface ( specular ) apart from the light that went through the slab
// ( diffuse for a coated diffuse base ).
static const uint kLayerEntryReflection = 1u << 0;
static const uint kLayerInterior = 1u << 1;
static const uint kLayerAll = kLayerEntryReflection | kLayerInterior;

// Below this thickness the slab is treated as having no extent.
static const float kLayerThicknessEpsilon = 1e-6;

// Keeps the power heuristic finite when both densities vanish.
static const float kMinHeuristicDenominator = 1e-30;



float LayerTransmittance( float thickness, float3 w ) {
    return abs( thickness ) <= kLayerThicknessEpsilon ? 1.0 : exp( -abs( thickness / w.z ) );
}

// Power heuristic with beta = 2 for one sample of each strategy ( 2.2.2 ).
float LayerPowerHeuristic( float f, float g ) {
    return f * f / max( f * f + g * g, kMinHeuristicDenominator );
}

bool IsSpecularFlags( uint flags ) { return ( flags & kBxDFSpecular ) != 0; }

/** LayeredBxDF ( 14.3 ) with a clear slab, one-sided: light enters through Top when wo is above,
 *  through Bottom when below. TwoSided coats ( PBRT's default for coated materials ) flip both
 *  directions below the surface so the coat faces the viewer from either side. */
struct LayeredBxDF<Top : IBxDF, Bottom : IBxDF> : IBxDF {
    Top mTop;
    Bottom mBottom;
    float mThickness;

    uint Flags() {
        uint flags = kBxDFReflection;

        if ( IsSpecularFlags( mTop.Flags() ) ) {
            flags |= kBxDFSpecular;
        }

        if ( ( mTop.Flags() & kBxDFDiffuse ) != 0 || ( mBottom.Flags() & kBxDFDiffuse ) != 0 ) {
            flags |= kBxDFDiffuse;
        }
        else if ( ( mTop.Flags() & kBxDFGlossy ) != 0 || ( mBottom.Flags() & kBxDFGlossy ) != 0 ) {
            flags |= kBxDFGlossy;
        }

        if ( ( mTop.Flags() & kBxDFTransmission ) != 0 && ( mBottom.Flags() & kBxDFTransmission ) != 0 ) {
            flags |= kBxDFTransmission;
        }

        return flags;
    }

    // Interface scattering at depth z: the bottom one at 0, the top one at the slab thickness.
    SampledSpectrum InterfaceF( bool atTop, float3 wo, float3 wi, uint mode ) { return atTop ? mTop.f( wo, wi, mode ) : mBottom.f( wo, wi, mode ); }
    BxDFSample InterfaceSample( bool atTop, float3 wo, float uc, float2 u, uint mode, uint sampleFlags ) {
        return atTop ? mTop.Sample_f( wo, uc, u, mode, sampleFlags ) : mBottom.Sample_f( wo, uc, u, mode, sampleFlags );
    }
    float InterfacePDF( bool atTop, float3 wo, float3 wi, uint mode, uint sampleFlags ) {
        return atTop ? mTop.PDF( wo, wi, mode, sampleFlags ) : mBottom.PDF( wo, wi, mode, sampleFlags );
    }
    uint InterfaceFlags( bool atTop ) { return atTop ? mTop.Flags() : mBottom.Flags(); }

    SampledSpectrum f( float3 wo, float3 wi, uint mode ) {
        return EvaluateLayers( wo, wi, mode, kLayerAll );
    }

    BxDFSample Sample_f( float3 wo, float uc, float2 u, uint mode, uint sampleFlags ) {
        return SampleLayers( wo, uc, u, mode, kLayerAll );
    }

    float PDF( float3 wo, float3 wi, uint mode, uint sampleFlags ) {
        return PDFLayers( wo, wi, mode, kLayerAll );
    }

    SampledSpectrum EvaluateLayers( float3 wo, float3 wi, uint mode, uint layers ) {
        // Two-sided: seen from below, flip both directions.
        if ( wo.z < 0.0 ) {
            wo = -wo;
            wi = -wi;
        }

        bool enteredTop = true;
        bool sameSide = SameHemisphere( wo, wi );

        // The walk leaves through the interface on wi's side; the other one only reflects.
        bool exitAtTop = !( sameSide ^ enteredTop );
        bool nonExitAtTop = !exitAtTop;
        float exitZ = exitAtTop ? mThickness : 0.0;

        bool entryReflection = ( layers & kLayerEntryReflection ) != 0;
        SampledSpectrum result = sameSide && entryReflection ? kLayeredSamples * InterfaceF( enteredTop, wo, wi, mode ) : SampledSpectrum( 0.0 );

        if ( ( layers & kLayerInterior ) == 0 ) {
            return result / kLayeredSamples;
        }

        PcgRng rng = MakePcgRng( HashDirection( wo ), HashDirection( wi ) );
        uint reverse = mode == kTransportRadiance ? kTransportImportance : kTransportRadiance;

        for ( uint s = 0; s < kLayeredSamples; ++s ) {
            BxDFSample wos = InterfaceSample( enteredTop, wo, rng.Uniform(), rng.Uniform2(), mode, kSampleTransmission );

            if ( wos.mPdf == 0.0 || !any( wos.mF > 0.0 ) || wos.mWi.z == 0.0 ) {
                continue;
            }

            SampledSpectrum beta = wos.mF * AbsCosTheta( wos.mWi ) / wos.mPdf;
            float z = enteredTop ? mThickness : 0.0;
            float3 w = wos.mWi;

            BxDFSample wis = InterfaceSample( exitAtTop, wi, rng.Uniform(), rng.Uniform2(), reverse, kSampleTransmission );

            if ( wis.mPdf == 0.0 || !any( wis.mF > 0.0 ) || wis.mWi.z == 0.0 ) {
                continue;
            }

            for ( uint depth = 0; depth < kLayeredMaxDepth; ++depth ) {
                if ( depth > kLayeredRouletteDepth && MaxComponent( beta ) < kLayeredRouletteThreshold ) {
                    float q = max( 0.0, 1.0 - MaxComponent( beta ) );

                    if ( rng.Uniform() < q ) {
                        break;
                    }

                    beta /= 1.0 - q;
                }

                // Clear slab: travel straight to the other interface.
                z = z == mThickness ? 0.0 : mThickness;
                beta *= LayerTransmittance( mThickness, w );

                if ( z == exitZ ) {
                    // Reflect off the exit interface back into the slab.
                    BxDFSample wes = InterfaceSample( exitAtTop, -w, rng.Uniform(), rng.Uniform2(), mode, kSampleReflection );

                    if ( wes.mPdf == 0.0 || !any( wes.mF > 0.0 ) || wes.mWi.z == 0.0 ) {
                        break;
                    }

                    beta *= wes.mF * AbsCosTheta( wes.mWi ) / wes.mPdf;
                    w = wes.mWi;
                    continue;
                }

                // At the non-exit interface: next-event connection through the exit interface ...
                if ( !IsSpecularFlags( InterfaceFlags( nonExitAtTop ) ) ) {
                    float weight = 1.0;

                    if ( !IsSpecularFlags( InterfaceFlags( exitAtTop ) ) ) {
                        weight = LayerPowerHeuristic( wis.mPdf, InterfacePDF( nonExitAtTop, -w, -wis.mWi, mode, kSampleAll ) );
                    }

                    result += beta * InterfaceF( nonExitAtTop, -w, -wis.mWi, mode ) * AbsCosTheta( wis.mWi ) * weight *
                              LayerTransmittance( mThickness, wis.mWi ) * wis.mF / wis.mPdf;
                }

                // ... and continuation by sampling the non-exit interface's reflection.
                BxDFSample bs = InterfaceSample( nonExitAtTop, -w, rng.Uniform(), rng.Uniform2(), mode, kSampleReflection );

                if ( bs.mPdf == 0.0 || !any( bs.mF > 0.0 ) || bs.mWi.z == 0.0 ) {
                    break;
                }

                beta *= bs.mF * AbsCosTheta( bs.mWi ) / bs.mPdf;
                w = bs.mWi;

                if ( !IsSpecularFlags( InterfaceFlags( exitAtTop ) ) ) {
                    SampledSpectrum exitF = InterfaceF( exitAtTop, -w, wi, mode );

                    if ( any( exitF > 0.0 ) ) {
                        float weight = 1.0;

                        if ( !IsSpecularFlags( InterfaceFlags( nonExitAtTop ) ) ) {
                            weight = LayerPowerHeuristic( bs.mPdf, InterfacePDF( exitAtTop, -w, wi, mode, kSampleTransmission ) );
                        }

                        result += beta * LayerTransmittance( mThickness, bs.mWi ) * exitF * weight;
                    }
                }
            }
        }

        return result / kLayeredSamples;
    }

    // Entry reflection alone is the top interface's reflection lobe, sampled exactly. The interior
    // alone starts with a transmission through the top; its weight is that of the walk.
    BxDFSample SampleLayers( float3 wo, float uc, float2 u, uint mode, uint layers ) {
        bool flip = wo.z < 0.0;
        wo = flip ? -wo : wo;

        uint entryFlags = layers == kLayerEntryReflection ? kSampleReflection : layers == kLayerInterior ? kSampleTransmission : kSampleAll;
        BxDFSample bs = mTop.Sample_f( wo, uc, u, mode, entryFlags );

        if ( bs.mPdf == 0.0 || !any( bs.mF > 0.0 ) || bs.mWi.z == 0.0 ) {
            return InvalidBxDFSample();
        }

        // Reflected at the coat: done.
        if ( !bs.IsTransmission() ) {
            bs.mWi = flip ? -bs.mWi : bs.mWi;
            bs.mPdfIsProportional = layers != kLayerEntryReflection;
            return bs;
        }

        float3 w = bs.mWi;
        bool specularPath = bs.IsSpecular();
        SampledSpectrum value = bs.mF * AbsCosTheta( bs.mWi );
        float pdf = bs.mPdf;
        float z = mThickness;
        PcgRng rng = MakePcgRng( HashDirection( wo ), MixBits( uint64_t( asuint( uc ) ) ^ ( uint64_t( asuint( u.x ) ) << kHashHighWordShift ) ^ uint64_t( asuint( u.y ) ) ) );

        for ( uint depth = 0; depth < kLayeredMaxDepth; ++depth ) {
            float rrBeta = MaxComponent( value ) / pdf;

            if ( depth > kLayeredRouletteDepth && rrBeta < kLayeredRouletteThreshold ) {
                float q = max( 0.0, 1.0 - rrBeta );

                if ( rng.Uniform() < q ) {
                    return InvalidBxDFSample();
                }

                pdf *= 1.0 - q;
            }

            if ( w.z == 0.0 ) {
                return InvalidBxDFSample();
            }

            z = z == mThickness ? 0.0 : mThickness;
            value *= LayerTransmittance( mThickness, w );

            BxDFSample interfaceSample = InterfaceSample( z != 0.0, -w, rng.Uniform(), rng.Uniform2(), mode, kSampleAll );

            if ( interfaceSample.mPdf == 0.0 || !any( interfaceSample.mF > 0.0 ) || interfaceSample.mWi.z == 0.0 ) {
                return InvalidBxDFSample();
            }

            value *= interfaceSample.mF;
            pdf *= interfaceSample.mPdf;
            specularPath = specularPath && interfaceSample.IsSpecular();
            w = interfaceSample.mWi;

            if ( interfaceSample.IsTransmission() ) {
                uint flags = SameHemisphere( wo, w ) ? kBxDFReflection : kBxDFTransmission;
                flags |= specularPath ? kBxDFSpecular : kBxDFGlossy;
                BxDFSample result = MakeBxDFSample( value, flip ? -w : w, pdf, flags );
                result.mPdfIsProportional = true;
                return result;
            }

            value *= AbsCosTheta( interfaceSample.mWi );
        }

        return InvalidBxDFSample();
    }

    float PDFLayers( float3 wo, float3 wi, uint mode, uint layers ) {
        if ( wo.z < 0.0 ) {
            wo = -wo;
            wi = -wi;
        }

        // The entry reflection alone is sampled exactly from the top's reflection lobe.
        if ( layers == kLayerEntryReflection ) {
            return SameHemisphere( wo, wi ) ? mTop.PDF( wo, wi, mode, kSampleReflection ) : 0.0;
        }

        PcgRng rng = MakePcgRng( HashDirection( wi ), HashDirection( wo ) );
        uint reverse = mode == kTransportRadiance ? kTransportImportance : kTransportRadiance;
        float sum = 0.0;

        if ( SameHemisphere( wo, wi ) && ( layers & kLayerEntryReflection ) != 0 ) {
            sum += kLayeredSamples * mTop.PDF( wo, wi, mode, kSampleReflection );
        }

        for ( uint s = 0; s < kLayeredSamples; ++s ) {
            if ( SameHemisphere( wo, wi ) ) {
                // Transmit through the top, reflect at the bottom, transmit back out ( TRT ).
                BxDFSample wos = mTop.Sample_f( wo, rng.Uniform(), rng.Uniform2(), mode, kSampleTransmission );
                BxDFSample wis = mTop.Sample_f( wi, rng.Uniform(), rng.Uniform2(), reverse, kSampleTransmission );

                if ( wos.mPdf > 0.0 && any( wos.mF > 0.0 ) && wos.IsTransmission() && wis.mPdf > 0.0 && any( wis.mF > 0.0 ) && wis.IsTransmission() ) {
                    if ( IsSpecularFlags( mTop.Flags() ) ) {
                        sum += mBottom.PDF( -wos.mWi, -wis.mWi, mode, kSampleAll );
                    }
                    else {
                        BxDFSample rs = mBottom.Sample_f( -wos.mWi, rng.Uniform(), rng.Uniform2(), mode, kSampleAll );

                        if ( rs.mPdf > 0.0 && any( rs.mF > 0.0 ) && rs.mWi.z != 0.0 ) {
                            if ( !IsSpecularFlags( mBottom.Flags() ) ) {
                                float rPdf = mBottom.PDF( -wos.mWi, -wis.mWi, mode, kSampleAll );
                                sum += LayerPowerHeuristic( wis.mPdf, rPdf ) * rPdf;
                            }

                            float tPdf = mTop.PDF( -rs.mWi, wi, mode, kSampleAll );
                            sum += LayerPowerHeuristic( rs.mPdf, tPdf ) * tPdf;
                        }
                    }
                }
            }
            else {
                // Transmission through both interfaces ( TT ).
                BxDFSample wos = mTop.Sample_f( wo, rng.Uniform(), rng.Uniform2(), mode, kSampleAll );
                BxDFSample wis = mBottom.Sample_f( wi, rng.Uniform(), rng.Uniform2(), reverse, kSampleAll );

                if ( wos.mPdf == 0.0 || !wos.IsTransmission() || wis.mPdf == 0.0 || !wis.IsTransmission() ) {
                    continue;
                }

                if ( IsSpecularFlags( mTop.Flags() ) ) {
                    sum += mBottom.PDF( -wos.mWi, wi, mode, kSampleAll );
                }
                else if ( IsSpecularFlags( mBottom.Flags() ) ) {
                    sum += mTop.PDF( wo, -wis.mWi, mode, kSampleAll );
                }
                else {
                    sum += 0.5 * ( mTop.PDF( wo, -wis.mWi, mode, kSampleAll ) + mBottom.PDF( -wos.mWi, wi, mode, kSampleAll ) );
                }
            }
        }

        return lerp( kUniformSpherePdf, sum / kLayeredSamples, kLayeredPdfEstimateWeight );
    }
};

typealias CoatedDiffuseBxDF = LayeredBxDF<DielectricBxDF, DiffuseBxDF>;
typealias CoatedConductorBxDF = LayeredBxDF<DielectricBxDF, ConductorBxDF>;
