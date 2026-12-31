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

// The OpenPBR oracle: Adobe's openpbr-bsdf ( vendor/openpbr-bsdf ) shading in place of Mikoto's own
// OpenPBR BSDF, to check it in the same scenes ( MKT_OPENPBR_ORACLE, an editor diagnostic ). Both read
// the same tables ( OpenPbrTablesModule uploads Adobe's, converted to floats ), so a difference between
// the two images is the BSDF's, not the data's.
//
// The oracle shades the surface lobes in RGB. Spectral rendering, solid subsurface ( Mikoto's BSSRDF )
// and the interior medium stay Mikoto's: Adobe's prepared volume is not integrated, so a solid's
// transmission colour reaches the oracle as the same surface tint Mikoto's BSDF takes, and dispersion
// is left to spectral rendering.
// https://github.com/adobe/openpbr-bsdf

#pragma once

#define OPENPBR_LANGUAGE_TARGET_SLANG 1
#define OPENPBR_USE_CUSTOM_SATURATE 1

// Its one use with textures is where openpbr_sample_lobe finds no lobe: the outputs get values there, as D3D12's compiler wants.
#define OPENPBR_ASSERT_UNREACHABLE( message ) openpbr_clear_lobe_sampling_output( light_direction, weight, pdf, sampled_type )

// Texture mode on OpenPbrTablesModule's textures: Adobe's LUT ids are material::OpenPbrTable's order,
// and its texel-centre coordinates are the ones OpenPbrSamplePlane / OpenPbrSampleVolume compute.
#define OPENPBR_USE_TEXTURE_LUTS 1
#define OPENPBR_SAMPLE_2D_TEXTURE( lut, uv ) openPbrPlaneTables[NonUniformResourceIndex( Parameters.mOpenPbrTables.mTables[lut] )].SampleLevel( openPbrTableSamplers[Parameters.mOpenPbrTables.mSampler], uv, 0 )
#define OPENPBR_SAMPLE_3D_TEXTURE( lut, uvw ) openPbrVolumeTables[NonUniformResourceIndex( Parameters.mOpenPbrTables.mTables[lut] )].SampleLevel( openPbrTableSamplers[Parameters.mOpenPbrTables.mSampler], uvw, 0 )

#include "../vendor/openpbr-bsdf/openpbr.h"

// The vendor's GLSL spellings stop here.
#undef mix
#undef equal
#undef notEqual
#undef greaterThan
#undef greaterThanEqual

// Adobe's lobe flags are PBRT's ( kBxDFReflection ... kBxDFSpecular ); its volume flag has no match.
static const uint kOracleLobeFlags = kBxDFReflection | kBxDFTransmission | kBxDFDiffuse | kBxDFGlossy | kBxDFSpecular;

// An anisotropy's turn ( OpenPBR's rotation, in turns ) as the cosine and sine Adobe's inputs take.
float2 GetOracleRotation( float turns ) {
    float angle = kTwoPi * turns;
    return float2( cos( angle ), sin( angle ) );
}

/** Adobe's inputs in the BxDF's frame: z the shading normal, x the specular's tangent, so the
 *  specular basis is the identity and the coat's turns by the coat's own rotation. */
OpenPBR_ResolvedInputs MakeOracleInputs( OpenPbrSurfaceInputs inputs ) {
    OpenPBR_ResolvedInputs oracle = openpbr_make_default_resolved_inputs();

    oracle.base_weight = inputs.mBaseWeight;
    oracle.base_color = inputs.mBaseColor.rgb;
    oracle.base_diffuse_roughness = inputs.mDiffuseRoughness;
    oracle.base_metalness = inputs.mMetalness;

    oracle.specular_weight = inputs.mSpecularWeight;
    oracle.specular_color = inputs.mSpecularColor.rgb;
    oracle.specular_roughness = inputs.mSpecularRoughness;
    oracle.specular_roughness_anisotropy = inputs.mSpecularAnisotropy;
    oracle.specular_ior = inputs.mSpecularIor;

    oracle.transmission_weight = inputs.mTransmissionWeight;
    oracle.transmission_color = inputs.mTransmissionTint.rgb;
    oracle.transmission_depth = 0.0;

    // Only a thin wall's subsurface is a lobe ( diffuse transmission ); a solid's is Mikoto's BSSRDF.
    oracle.subsurface_weight = inputs.mThinWalled ? inputs.mSubsurfaceWeight : 0.0;
    oracle.subsurface_color = inputs.mSubsurfaceColor.rgb;

    oracle.coat_weight = inputs.mCoatWeight;
    oracle.coat_color = inputs.mCoatColor.rgb;
    oracle.coat_roughness = inputs.mCoatRoughness;
    oracle.coat_roughness_anisotropy = inputs.mCoatAnisotropy;
    oracle.coat_ior = inputs.mCoatIor;
    oracle.coat_darkening = inputs.mCoatDarkening;
    oracle.coat_anisotropy_rotation_cos_sin = GetOracleRotation( inputs.mCoatRotation );

    oracle.fuzz_weight = inputs.mFuzzWeight;
    oracle.fuzz_color = inputs.mFuzzColor.rgb;
    oracle.fuzz_roughness = inputs.mFuzzRoughness;

    oracle.thin_film_weight = inputs.mThinFilmWeight;
    oracle.thin_film_thickness = inputs.mThinFilmThickness;
    oracle.thin_film_ior = inputs.mThinFilmIor;

    oracle.geometry_thin_walled = inputs.mThinWalled;
    oracle.geometry_basis = openpbr_make_identity_basis();
    oracle.geometry_coat_basis = oracle.geometry_basis;

    // The coat's own normal, with the specular's tangent made perpendicular to it ( Gram-Schmidt ).
    if ( dot( inputs.mCoatNormal, inputs.mCoatNormal ) > 0.0 ) {
        float3 normal = normalize( inputs.mCoatNormal );
        float3 tangent = normalize( float3( 1.0, 0.0, 0.0 ) - normal * normal.x );
        oracle.geometry_coat_basis = openpbr_make_basis( normal, tangent, cross( normal, tangent ) );
    }
    return oracle;
}

OpenPBR_PreparedBsdf PrepareOracle( OpenPbrSurfaceInputs inputs, float3 wo ) {
    // Unit throughput: the lobe choice follows the BSDF alone, as Mikoto's sampling does.
    return openpbr_prepare( MakeOracleInputs( inputs ), float3( 1.0 ), OpenPBR_BaseRgbWavelengths_nm, inputs.mExteriorIor, wo );
}

// The requested lobes of Adobe's split result: its diffuse and specular parts are the denoiser's.
SampledSpectrum SelectOracleLobes( OpenPBR_DiffuseSpecular value, uint lobes ) {
    float3 diffuse = ( lobes & DIFFUSE ) != 0 ? openpbr_extract_diffuse_from_diffuse_specular( value ) : float3( 0.0 );
    float3 specular = ( lobes & SPECULAR ) != 0 ? openpbr_extract_specular_from_diffuse_specular( value ) : float3( 0.0 );
    return RgbLanes( diffuse + specular );
}

/** f( wo, wi ) and the sampling pdf in the BxDF's frame. Adobe's eval includes |cos θi|, which
 *  Mikoto's f leaves to the integrator:  f = eval / |wi.z|. */
SampledSpectrum EvaluateOracleBSDF( OpenPbrSurfaceInputs inputs, float3 wo, float3 wi, uint lobes, out float pdf ) {
    pdf = 0.0;
    if ( wi.z == 0.0 ) {
        return SampledSpectrum( 0.0 );
    }

    OpenPBR_PreparedBsdf prepared = PrepareOracle( inputs, wo );
    pdf = openpbr_pdf( prepared, wi );
    return SelectOracleLobes( openpbr_eval( prepared, wi ), lobes ) / abs( wi.z );
}

/** A sampled direction with f and pdf in Mikoto's convention. Adobe's weight is f |cos θi| / pdf:
 *
 *    f = weight pdf / |wi.z|
 *
 *  so the integrator's f |cos| / pdf gives Adobe's weight back exactly, delta lobes included. */
BxDFSample SampleOracleBSDF( OpenPbrSurfaceInputs inputs, float3 wo, float uc, float2 u, uint lobes ) {
    OpenPBR_PreparedBsdf prepared = PrepareOracle( inputs, wo );

    float3 wi;
    OpenPBR_DiffuseSpecular weight;
    float pdf;
    OpenPBR_BsdfLobeType type;
    openpbr_sample( prepared, float3( uc, u ), wi, weight, pdf, type );

    if ( pdf <= 0.0 || wi.z == 0.0 ) {
        return InvalidBxDFSample();
    }

    // A refraction through a solid crosses its interface: the relative index seen from the side wo is on.
    bool isRefraction = ( type & OpenPBR_BsdfLobeTypeTransmission ) != 0 && !inputs.mThinWalled;
    float eta = isRefraction ? ( wo.z > 0.0 ? inputs.mSpecularIor / inputs.mExteriorIor : inputs.mExteriorIor / inputs.mSpecularIor ) : 1.0;
    return MakeBxDFSample( SelectOracleLobes( weight, lobes ) * pdf / abs( wi.z ), wi, pdf, type & kOracleLobeFlags, eta );
}
