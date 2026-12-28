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

// The path tracer's BSDF interface ( PBRT v4's BSDF class, 9.1.2 ): a hit's OpenPBR surface
// ( openpbr/OpenPbr_Surface.slang ) in its shading frame, called with world-space directions. view
// and light both point away from the surface. Hair scatters with the Chiang fibre BSDF, media with
// the Henyey-Greenstein phase function ( 11.3.1 ).
//
// The shading frame has z along the shading normal, which faces the viewer. PBRT trusts the
// shading frame alone; here a pair whose geometric side disagrees with its shading side is
// rejected, so normal maps cannot leak light through a surface:
//
//   reflection     ( n_s . l > 0 ):  n_g . v > 0 and n_g . l > 0
//   transmission   ( n_s . l < 0 ):  n_g . v > 0 and n_g . l < 0
//
// A solid object seen from inside is the exception: the OpenPBR surface takes its outward frame
// there ( wo below the surface ), where only the translucent interface remains.
//
// SampleBSDF returns f and pdf such that f |n_s . l| / pdf is the sample's weight. Values are
// spectra at the path's wavelengths lambda.

#pragma once

#include "../openpbr/OpenPbr_Surface.slang"
#include "Hair.slang"

// The medium phase ( EvaluateMediumPhase, GetMediumPhasePdf, SampleMediumPhase ) comes from
// base/PathTracing_Media.slang.

// Grazing samples: the cosine a weight is divided by when converted back into f.
static const float kMinReportedCosine = 1e-8;

// Lobe choices for the denoisers' signal split keep this much of either.
static const float kMinLobeProbability = 0.05;

// The F82-tint fit's angle: OpenPBR's metal matches its edge tint at mu = 1 / 7 ( cos 82 degrees ).
static const float kF82Cosine = 1.0 / 7.0;

// Cauchy's n( lambda ) = A + B / lambda^2 through specular_ior at the Fraunhofer d line, with
// OpenPBR's Abbe number V = dispersion_abbe_number / dispersion_scale:
//
//   B = ( n_d - 1 ) / ( V ( lambda_F^-2 - lambda_C^-2 ) ),   A = n_d - B / lambda_d^2
//
// https://academysoftwarefoundation.github.io/OpenPBR/#model/specularreflection/dispersion
static const float kFraunhoferC = 656.27;// nm
static const float kFraunhoferD = 587.56;
static const float kFraunhoferF = 486.13;

float GetDispersiveIor( float ior, float scale, float abbe, float wavelength ) {
    float v = abbe / max( scale, 1e-6 );
    float b = ( ior - 1.0 ) / ( v * ( 1.0 / ( kFraunhoferF * kFraunhoferF ) - 1.0 / ( kFraunhoferC * kFraunhoferC ) ) );
    float a = ior - b / ( kFraunhoferD * kFraunhoferD );
    return a + b / ( wavelength * wavelength );
}

bool IsSurfaceDispersive( Surface surface ) {
    OpenPbrPoint p = surface.mOpenPbr;
    return kPathDispersion && p.mDispersionScale > 0.0 && p.mTransmissionWeight > 0.0 && !p.mThinWalled;
}

/** A measured conductor's complex index as OpenPBR's F82-tint metal: F0 = F( 1 ) is the base colour,
 *  and the edge tint makes Schlick's curve meet the exact Fresnel at kF82Cosine:
 *
 *    t = F( mu ) / ( F0 + ( 1 - F0 ) ( 1 - mu )^5 ),   mu = 1 / 7
 */
void GetMeasuredConductorColors( SampledSpectrum eta, SampledSpectrum k, out SampledSpectrum baseColor, out SampledSpectrum edgeTint ) {
    baseColor = FrComplex( 1.0, eta, k );
    float grazing = pow( 1.0 - kF82Cosine, 5.0 );
    SampledSpectrum schlick = baseColor + ( 1.0 - baseColor ) * grazing;
    edgeTint = FrComplex( kF82Cosine, eta, k ) / max( schlick, SampledSpectrum( 1e-6 ) );
}

/** OpenPBR's inputs at the path's wavelengths, each layer kept only when the specialised shader
 *  carries it ( kPath* ). A solid object's transmission colour tints its interior medium when it
 *  has a depth, the interface otherwise. */
OpenPbrSurfaceInputs MakeSurfaceOpenPbrInputs( Surface surface, SampledWavelengths lambda ) {
    OpenPbrPoint p = surface.mOpenPbr;
    OpenPbrSurfaceInputs inputs;
    inputs.mBaseWeight = p.mBaseWeight;
    inputs.mBaseColor = lambda.Albedo( p.mBaseColor );
    inputs.mDiffuseRoughness = kPathDiffuseRoughness ? p.mDiffuseRoughness : 0.0;
    inputs.mMetalness = kPathMetal ? p.mMetalness : 0.0;

    inputs.mSpecularWeight = p.mSpecularWeight;
    inputs.mSpecularColor = lambda.Albedo( p.mSpecularColor );
    inputs.mSpecularRoughness = p.mSpecularRoughness;
    inputs.mSpecularAnisotropy = kPathAnisotropy ? p.mSpecularAnisotropy : 0.0;
    inputs.mSpecularIor = surface.mIOR;

    if ( kPathMeasuredConductor && surface.mHasMeasuredConductor ) {
        GetMeasuredConductorColors( lambda.Unbounded( surface.mConductorEta ), lambda.Unbounded( surface.mConductorK ),
            inputs.mBaseColor, inputs.mSpecularColor );
    }

    bool thinWalled = kPathThinWalled && p.mThinWalled;
    inputs.mTransmissionWeight = kPathTransmission ? p.mTransmissionWeight : 0.0;
    inputs.mTransmissionTint = thinWalled || p.mTransmissionDepth <= 0.0 ? lambda.Albedo( p.mTransmissionColor ) : SampledSpectrum( 1.0 );
    inputs.mThinWalled = thinWalled;

    inputs.mSubsurfaceWeight = kPathSubsurface ? p.mSubsurfaceWeight : 0.0;
    inputs.mSubsurfaceColor = lambda.Albedo( p.mSubsurfaceColor );

    inputs.mCoatWeight = kPathCoat ? p.mCoatWeight : 0.0;
    inputs.mCoatColor = lambda.Albedo( p.mCoatColor );
    inputs.mCoatRoughness = p.mCoatRoughness;
    inputs.mCoatAnisotropy = kPathAnisotropy ? p.mCoatAnisotropy : 0.0;
    inputs.mCoatIor = p.mCoatIor;
    inputs.mCoatDarkening = p.mCoatDarkening;
    inputs.mCoatRotation = kPathAnisotropy ? p.mCoatRotation - p.mSpecularRotation : 0.0;
    inputs.mCoatNormal = float3( 0.0 );
    if ( kPathCoat && dot( surface.mCoatNormal, surface.mCoatNormal ) > 0.0 ) {
        float3 coatNormal = ToShadingLocal( surface, surface.mCoatNormal );
        inputs.mCoatNormal = coatNormal.z < 0.0 ? -coatNormal : coatNormal;
    }

    inputs.mIrisWeight = kPathCoat ? p.mIrisWeight : 0.0;
    inputs.mFuzzWeight = kPathFuzz ? p.mFuzzWeight : 0.0;
    inputs.mFuzzColor = lambda.Albedo( p.mFuzzColor );
    inputs.mFuzzRoughness = p.mFuzzRoughness;

    inputs.mThinFilmWeight = kPathThinFilm ? p.mThinFilmWeight : 0.0;
    inputs.mThinFilmThickness = p.mThinFilmThickness;
    inputs.mThinFilmIor = p.mThinFilmIor;
    inputs.mLambda = lambda.IsSpectral() ? lambda.mLambda : float4( 0.0 );

    inputs.mExteriorIor = surface.mExteriorIor;
    return inputs;
}

// Hair scatters all around the fibre, through it as well as off it, so its directions are not
// tested against the strip's sides. Its frame: x along the fibre, z the shading normal.
HairBSDF MakeSurfaceHairBSDF( Surface surface, SampledWavelengths lambda ) {
    return MakeHairBSDF( surface.mHair.x, surface.mIOR, lambda.Unbounded( surface.mAbsorption ), surface.mHair.y, surface.mHair.z, surface.mHair.w );
}

// Offset i of N across the fibre. A fibre thinner than a pixel is met anywhere across its width, so its far look
// is the mean over h ( the far-field curve scattering function of Marschner et al. 2003 ):
//
//   f_far = 1/2 integral of f( h ) dh over [ -1, 1 ]  ~  1/N sum of f( h_i )
//   u_0 = ( h + 1 ) / 2,   u_i = frac( u_0 + i / N ),   h_i = 2 u_i - 1
//
// A ray's own h is even over the width and so is each h_i: the mean stays right, with less noise.
// https://graphics.stanford.edu/papers/hair/
float GetHairOffset( Surface surface, uint index ) {
    float place = frac( 0.5 * surface.mHair.x + 0.5 + float( index ) / float( surface.mHairOffsets ) );
    return surface.mHairOffsets > 1 ? 2.0 * place - 1.0 : surface.mHair.x;
}

SampledSpectrum EvaluateHair( Surface surface, float3 wo, float3 wi, SampledWavelengths lambda, out float pdf ) {
    HairBSDF hair = MakeSurfaceHairBSDF( surface, lambda );
    SampledSpectrum value = SampledSpectrum( 0.0 );
    pdf = 0.0;

    for ( uint index = 0; index < surface.mHairOffsets; ++index ) {
        hair.mH = GetHairOffset( surface, index );
        value += hair.F( wo, wi );
        pdf += hair.Pdf( wo, wi, lambda );
    }

    float share = 1.0 / float( max( surface.mHairOffsets, 1u ) );
    pdf *= share;
    return value * share;
}

// A direction from one of the offsets, chosen with select, whose rest chooses the lobe.
float3 SampleHair( Surface surface, float3 wo, float select, float2 u, SampledWavelengths lambda ) {
    float choice = select * float( surface.mHairOffsets );
    uint index = min( uint( choice ), surface.mHairOffsets - 1 );
    HairBSDF hair = MakeSurfaceHairBSDF( surface, lambda );
    hair.mH = GetHairOffset( surface, index );
    return hair.Sample( wo, choice - float( index ), u, lambda );
}

float3 ToHairLocal( Surface surface, float3 direction ) {
    float3 y = cross( surface.mNormal, surface.mTangent );
    return float3( dot( direction, surface.mTangent ), dot( direction, y ), dot( direction, surface.mNormal ) );
}

float3 ToHairWorld( Surface surface, float3 local ) {
    float3 y = cross( surface.mNormal, surface.mTangent );
    return surface.mTangent * local.x + y * local.y + surface.mNormal * local.z;
}

bool IsGeometrySideConsistent( Surface surface, float3 view, float3 light ) {
    if ( dot( surface.mNormal, view ) <= 0.0 || dot( surface.mGeometricNormal, view ) <= 0.0 ) {
        return false;
    }

    bool reflection = dot( surface.mNormal, light ) > 0.0;
    return ( dot( surface.mGeometricNormal, light ) > 0.0 ) == reflection;
}

// A solid transmissive or subsurface object hit from inside: the OpenPBR surface sees the view
// below its outward normal.
bool IsSeenFromInside( Surface surface ) {
    OpenPbrPoint p = surface.mOpenPbr;
    return !surface.mIsFrontFace && !p.mThinWalled && ( p.mTransmissionWeight > 0.0 || p.mSubsurfaceWeight > 0.0 );
}

// The shading frame: z along the outward shading normal, and x along the surface's anisotropic
// tangent when a lobe stretches; any frame otherwise.
float3 GetShadingNormal( Surface surface ) {
    return IsSeenFromInside( surface ) ? -surface.mNormal : surface.mNormal;
}

bool HasAnisotropicFrame( Surface surface ) {
    return kPathAnisotropy && ( surface.mOpenPbr.mSpecularAnisotropy > 0.0 || surface.mOpenPbr.mCoatAnisotropy > 0.0 );
}

float3 ToShadingLocal( Surface surface, float3 v ) {
    float3 normal = GetShadingNormal( surface );
    if ( HasAnisotropicFrame( surface ) ) {
        float3 bitangent = cross( normal, surface.mTangent );
        return float3( dot( v, surface.mTangent ), dot( v, bitangent ), dot( v, normal ) );
    }

    return ToLocal( v, normal );
}

float3 ToShadingWorld( Surface surface, float3 v ) {
    float3 normal = GetShadingNormal( surface );
    if ( HasAnisotropicFrame( surface ) ) {
        return surface.mTangent * v.x + cross( normal, surface.mTangent ) * v.y + normal * v.z;
    }

    return ToWorld( v, normal );
}

/** The emission a surface sends toward view: a material's emission leaves through its coat and fuzz
 *  ( GetOpenPbrEmissionCover ); an area light's and an unlit surface's do not. Emitter hits and light
 *  sampling both read it, so their MIS weights balance the same radiance. */
float3 GetSurfaceEmission( Surface surface, float3 view ) {
    if ( surface.mIsAreaLight || surface.mModel != SurfaceModelOpenPbr || ( !kPathCoat && !kPathFuzz ) ) {
        return surface.mEmission;
    }
    OpenPbrPoint p = surface.mOpenPbr;
    return surface.mEmission * GetOpenPbrEmissionCover( Parameters.mOpenPbrTables, abs( dot( GetShadingNormal( surface ), view ) ),
                                                        kPathCoat ? p.mCoatWeight : 0.0, p.mCoatColor, p.mCoatRoughness, p.mCoatIor,
                                                        kPathFuzz ? p.mFuzzWeight : 0.0, p.mFuzzRoughness );
}

OpenPbrSurfaceBxDF MakeSurfaceBxDF( Surface surface, float3 wo, SampledWavelengths lambda, uint lobes ) {
    return MakeOpenPbrSurface( Parameters.mOpenPbrTables, wo, MakeSurfaceOpenPbrInputs( surface, lambda ), kTransportRadiance, lobes );
}

// What of a transmission from outside goes on through the interface rather than into subsurface.
SampledSpectrum GetThroughShare( OpenPbrSurfaceBxDF bxdf, float3 wo, float3 wi ) {
    return wo.z > 0.0 && wi.z < 0.0 && !bxdf.mThinWalled ? 1.0 - bxdf.mSubsurfaceShare : SampledSpectrum( 1.0 );
}

/** f( view, light ) of the requested lobes and the pdf of sampling light from view. Light reaches
 *  a solid object's subsurface only through the BSSRDF walk, so direct light through the interface
 *  counts only its transmitted share. */
SampledSpectrum EvaluateBSDF( Surface surface, float3 view, float3 light, SampledWavelengths lambda, out float pdf, uint lobes = ALL_LOBES ) {
    pdf = 0.0;

    if ( surface.mModel == MATERIAL_MEDIUM ) {
        float cosTheta = dot( view, light );
        pdf = GetMediumPhasePdf( surface, cosTheta );
        return SampledSpectrum( EvaluateMediumPhase( surface, cosTheta ) );
    }

    if ( kPathDrawn && gLook.mIsActive ) {
        return ( lobes & DIFFUSE ) != 0 ? EvaluateDrawnScattering( surface, view, light, lambda, pdf ) : SampledSpectrum( 0.0 );
    }

    // Hair's lobes are all glossy: they belong to the specular signal.
    if ( kPathHair && surface.mModel == MATERIAL_HAIR ) {
        if ( ( lobes & SPECULAR ) == 0 ) {
            return SampledSpectrum( 0.0 );
        }

        return EvaluateHair( surface, ToHairLocal( surface, view ), ToHairLocal( surface, light ), lambda, pdf );
    }

    if ( !IsGeometrySideConsistent( surface, view, light ) ) {
        return SampledSpectrum( 0.0 );
    }

    // Leaving subsurface: the diffuse exit lobe.
    if ( kPathSubsurface && surface.mIsSubsurfaceExit ) {
        if ( ( lobes & DIFFUSE ) == 0 ) {
            return SampledSpectrum( 0.0 );
        }
        NormalizedFresnelBxDF exit = { surface.mIOR };
        float3 wo = ToLocal( view, surface.mNormal );
        float3 wi = ToLocal( light, surface.mNormal );
        pdf = exit.PDF( wo, wi );
        return exit.f( wo, wi );
    }

    float3 wo = ToShadingLocal( surface, view );
    float3 wi = ToShadingLocal( surface, light );
#if defined( MKT_OPENPBR_ORACLE )
    if ( !lambda.IsSpectral() ) {
        return EvaluateOracleBSDF( MakeSurfaceOpenPbrInputs( surface, lambda ), wo, wi, lobes, pdf );
    }
#endif
    OpenPbrSurfaceBxDF bxdf = MakeSurfaceBxDF( surface, wo, lambda, lobes );
    pdf = bxdf.PDF( wo, wi );
    return bxdf.f( Parameters.mOpenPbrTables, wo, wi ) * GetThroughShare( bxdf, wo, wi );
}

/** Samples a direction ( every lobe; f keeps the requested ones, so a split stays unbiased ). A
 *  transmission into a solid object either enters its subsurface or crosses into its interior: the
 *  choice follows the subsurface share, and the sample's value is reweighted by it. */
BSDFSample SampleBSDF( Surface surface, float3 view, inout PathSampler random, SampledWavelengths lambda, uint lobes = ALL_LOBES ) {
    BSDFSample result = ( BSDFSample )0;
    result.mEta = 1.0;

    if ( surface.mModel == MATERIAL_MEDIUM ) {
        result.mDirection = SampleMediumPhase( surface, view, random.Get2D() );
        float cosTheta = dot( view, result.mDirection );
        result.mPDF = GetMediumPhasePdf( surface, cosTheta );
        result.mValue = SampledSpectrum( EvaluateMediumPhase( surface, cosTheta ) );
        return result;
    }

    // A fixed number of dimensions per scattering event keeps the sampler's dimensions aligned.
    float select = random.Get1D();
    float uc = random.Get1D();
    float2 u = random.Get2D();

    if ( kPathDrawn && gLook.mIsActive ) {
        return ( lobes & DIFFUSE ) != 0 ? SampleDrawnScattering( surface, view, u, lambda ) : result;
    }

    // Hair: f and pdf of the sampled direction, as PBRT's HairBxDF::Sample_f returns them.
    if ( kPathHair && surface.mModel == MATERIAL_HAIR ) {
        if ( ( lobes & SPECULAR ) == 0 ) {
            return result;
        }

        float3 wo = ToHairLocal( surface, view );
        float3 wi = SampleHair( surface, wo, select, u, lambda );
        float pdf;
        SampledSpectrum value = EvaluateHair( surface, wo, wi, lambda, pdf );

        if ( pdf <= 0.0 ) {
            return result;
        }

        result.mDirection = ToHairWorld( surface, wi );
        result.mPDF = pdf;
        result.mValue = value;
        return result;
    }

    if ( dot( surface.mNormal, view ) <= 0.0 || dot( surface.mGeometricNormal, view ) <= 0.0 ) {
        return result;
    }

    if ( kPathSubsurface && surface.mIsSubsurfaceExit ) {
        if ( ( lobes & DIFFUSE ) == 0 ) {
            return result;
        }
        NormalizedFresnelBxDF exit = { surface.mIOR };
        BxDFSample sample = exit.Sample_f( ToLocal( view, surface.mNormal ), uc, u );
        float3 direction = ToWorld( sample.mWi, surface.mNormal );
        if ( sample.mPdf <= 0.0 || !IsGeometrySideConsistent( surface, view, direction ) ) {
            return result;
        }
        result.mDirection = direction;
        result.mPDF = sample.mPdf;
        result.mValue = sample.mF;
        return result;
    }

    float3 wo = ToShadingLocal( surface, view );
    OpenPbrSurfaceBxDF bxdf = MakeSurfaceBxDF( surface, wo, lambda, lobes );
#if defined( MKT_OPENPBR_ORACLE )
    // The oracle shades RGB and has no solid subsurface ( pbrt/OpenPbrOracle.slang ).
    bool isOracle = !lambda.IsSpectral();
    BxDFSample sample = isOracle ? SampleOracleBSDF( MakeSurfaceOpenPbrInputs( surface, lambda ), wo, uc, u, lobes )
                                 : bxdf.Sample_f( Parameters.mOpenPbrTables, wo, uc, u );
#else
    bool isOracle = false;
    BxDFSample sample = bxdf.Sample_f( Parameters.mOpenPbrTables, wo, uc, u );
#endif

    if ( sample.mPdf <= 0.0 || !any( sample.mF > 0.0 ) ) {
        return result;
    }

    float3 direction = ToShadingWorld( surface, sample.mWi );

    if ( !IsGeometrySideConsistent( surface, view, direction ) ) {
        return result;
    }

    result.mDirection = direction;
    result.mPDF = sample.mPdf;
    result.mValue = sample.mF;
    result.mIsDelta = sample.IsSpecular();
    result.mIsTransmitted = sample.IsTransmission();
    result.mEta = result.mIsTransmitted ? sample.mEta : 1.0;

    // Into subsurface or on into the interior, chosen by the lanes' average share.
    if ( !isOracle && result.mIsTransmitted && wo.z > 0.0 && !bxdf.mThinWalled && any( bxdf.mSubsurfaceShare > 0.0 ) ) {
        SampledSpectrum share = bxdf.mSubsurfaceShare;
        float probability = clamp( lambda.Average( share ), kMinLobeProbability, 1.0 - kMinLobeProbability );
        if ( all( share >= 1.0 ) ) {
            probability = 1.0;
        }
        result.mIsSubsurface = select < probability;
        result.mValue *= result.mIsSubsurface ? share / probability : ( 1.0 - share ) / ( 1.0 - probability );
    }
    return result;
}

/** Environment BRDF approximation from Ray Tracing Gems, chapter 32 ( as NVIDIA's reference
 *  renderer uses it ): the directional albedo of a GGX lobe with normal-incidence reflectance color,
 *  alpha the squared perceptual roughness. */
float3 GetEnvironmentSpecularAlbedo( float3 color, float alpha, float normalView ) {
    normalView = abs( normalView );
    float4 x = float4( 1, normalView, normalView * normalView, normalView * normalView * normalView );
    float4 y = float4( 1, alpha, alpha * alpha, alpha * alpha * alpha );
    const float2x2 biasNumerator = float2x2( .99044, -1.28514, 1.29678, -.755907 );
    const float3x3 biasDenominator = float3x3( 1, 2.92338, 59.4188, 20.3225, -27.0302, 222.592, 121.563, 626.13, 316.627 );
    const float2x2 scaleNumerator = float2x2( .0365463, 3.32707, 9.0632, -9.04756 );
    const float3x3 scaleDenominator = float3x3( 1, 3.59685, -1.36772, 9.04401, -16.3174, 9.22949, 5.56589, 19.7886, -20.2123 );
    float bias = dot( mul( biasNumerator, x.xy ), y.xy ) / dot( mul( biasDenominator, x.xyw ), y.xyw );
    float scale = dot( mul( scaleNumerator, x.xy ), y.xy ) / dot( mul( scaleDenominator, x.xzw ), y.xyw );
    bias *= saturate( color.g * 50.0 );
    return max( color * max( scale, 0.0 ) + max( bias, 0.0 ), 0.0 );
}

/** The surface's reflectance towards view split for the denoisers ( NRD's demodulation, DLSS RR's
 *  albedo guides ): the glossy-diffuse body, and everything specular. The interface reflects E( F0 ),
 *  the environment albedo of a dielectric's F0 = ( ( n - 1 ) / ( n + 1 ) )^2 ( specular_ior through
 *  specular_weight ) tinted by specular_color, or of a metal's base colour; the coat covers both
 *  with its tint and reflects its own:
 *
 *    diffuse  = ( 1 - m ) ( 1 - t ) b ( 1 - E( F0_d ) ) C
 *    specular = [ m E( b s ) + ( 1 - m ) E( F0_d s ) ] C + c E_c,   C = ( 1 - c E_c ) lerp( 1, coat_color, c )
 *
 *  Fuzz reflects w_f fuzz_color on top and covers the rest by ( 1 - w_f fuzz_color ). */
float3 GetDielectricF0( float ior ) {
    float ratio = ( ior - 1.0 ) / ( ior + 1.0 );
    return float3( ratio * ratio );
}

void GetSurfaceGuideAlbedos( Surface surface, float cosView, out float3 diffuse, out float3 specular ) {
    OpenPbrPoint p = surface.mOpenPbr;
    float cosine = saturate( cosView );
    float alpha = p.mSpecularRoughness * p.mSpecularRoughness;
    float metal = kPathMetal ? p.mMetalness : 0.0;
    float3 base = p.mBaseColor * p.mBaseWeight;
    float3 dielectricF0 = GetDielectricF0( OpenPbrApplySpecularWeightToIor( surface.mIOR, p.mSpecularWeight ) );
    float3 interface = GetEnvironmentSpecularAlbedo( dielectricF0, alpha, cosine );
    float coatWeight = kPathCoat ? p.mCoatWeight : 0.0;
    float coatReflectance = coatWeight * GetEnvironmentSpecularAlbedo( GetDielectricF0( p.mCoatIor ), p.mCoatRoughness * p.mCoatRoughness, cosine ).g;
    float3 cover = ( 1.0 - coatReflectance ) * lerp( float3( 1.0 ), p.mCoatColor, coatWeight );

    diffuse = ( 1.0 - metal ) * ( 1.0 - p.mTransmissionWeight ) * base * ( 1.0 - interface ) * cover;
    specular = ( metal * GetEnvironmentSpecularAlbedo( base * p.mSpecularColor, alpha, cosine ) +
                 ( 1.0 - metal ) * interface * p.mSpecularColor ) * cover + coatReflectance;

    float fuzz = kPathFuzz ? p.mFuzzWeight : 0.0;
    if ( fuzz > 0.0 ) {
        float3 fuzzReflectance = fuzz * p.mFuzzColor;
        diffuse *= 1.0 - fuzzReflectance;
        specular = specular * ( 1.0 - fuzzReflectance ) + fuzzReflectance;
    }
    specular = saturate( specular );
}

// Transmissive surfaces send all their light to the specular signal ( SpecularProbability ).
bool IsTransmissiveGuide( Surface surface ) {
    OpenPbrPoint p = surface.mOpenPbr;
    return ( kPathTransmission && p.mTransmissionWeight > 0.0 ) || ( kPathSubsurface && p.mSubsurfaceWeight > 0.0 && !p.mThinWalled );
}

/** How much of f( view, light ), given as total, leaves the surface diffusely: the denoisers' diffuse
 *  signal. What has no diffuse part of its own, glass, skin, hair and media, is specular as a whole. */
SampledSpectrum GetDiffuseShare( Surface surface, float3 view, float3 light, SampledWavelengths lambda, SampledSpectrum total ) {
    if ( surface.mModel == MATERIAL_MEDIUM || surface.mModel == MATERIAL_HAIR || IsTransmissiveGuide( surface ) ) {
        return SampledSpectrum( 0.0 );
    }

    float pdf;
    SampledSpectrum diffuse = EvaluateBSDF( surface, view, light, lambda, pdf, DIFFUSE );
    return select( total > 0.0, min( diffuse / max( total, 1e-20 ), 1.0 ), 0.0 );
}

/** The share of the requested lobes that is specular, for splitting denoiser signals, from the
 *  guide albedos. Only opaque materials have a diffuse part. */
float SpecularProbability( Surface surface, float3 view, uint lobes ) {
    if ( ( lobes & SPECULAR ) == 0 ) {
        return 0.0;
    }

    if ( ( lobes & DIFFUSE ) == 0 || surface.mModel == MATERIAL_HAIR || IsTransmissiveGuide( surface ) ) {
        return 1.0;
    }

    float3 diffuse;
    float3 specular;
    GetSurfaceGuideAlbedos( surface, dot( surface.mNormal, view ), diffuse, specular );
    float interior = MaxComponent( diffuse );
    float reflected = MaxComponent( specular );

    if ( interior <= 0.0 ) {
        return 1.0;
    }

    return clamp( reflected / ( reflected + interior ), kMinLobeProbability, 1.0 - kMinLobeProbability );
}

#if defined( MKT_OPENPBR_ORACLE )
#include "OpenPbrOracle.slang"
#endif
