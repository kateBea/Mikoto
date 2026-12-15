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

// Shader-local interactions and scattering samples. Uploaded scene/frame records
// remain in PathTracing_Common.slang; none of these types changes a CPU/GPU ABI.

#pragma once

#include "PathTracing_Constants.slang"
#include "../pbrt/Spectrum.slang"

struct Surface {
    // Weighted F0/F90 also feed the denoiser guides; keep the unweighted
    // dielectric interface for the scalar diffuse-energy subtraction.
    float mF90;
    float3 mDielectricF0;
    float mSpecularStrength;
    bool mHasCustomSpecular;

    // Sampled strength, film IOR and thickness (nm); zero strength bypasses it.
    float3 mIridescence;

    // KHR_materials_sheen, sampled independently from the base GGX lobe.
    float3 mSheenColor;
    float mSheenRoughness;
    bool mUseSimplerVisibilityTerm;
    float mSheenAlbedo;

    // KHR_materials_clearcoat ( the clear coat shading model ): weight and perceptual roughness;
    // OpenPBR's coat tint ( transmittance squared ), index and darkening ( Coat_Helpers.slang ).
    float mCoatWeight;
    float mCoatRoughness;
    float3 mCoatColor;
    float mCoatIOR;
    float mCoatDarkening;

    // OpenPBR lobes ( phase 34i ): EON diffuse roughness; specular anisotropy along mTangent;
    // dispersion ( 20 / Abbe number ) of dielectrics, for the spectral path tracer.
    float mDiffuseRoughness;
    float mSpecularAnisotropy;
    float mDispersion;
    float3 mPosition;
    float3 mPositionError;
    float3 mNormal;
    float3 mGeometricNormal;
    float3 mBase;
    float3 mEmission;
    float3 mF0;
    float mRoughness;
    float mMetallic;
    float mAlpha;
    float mCutoff;
    uint mAlphaMode;
    bool mIsDoubleSided;
    bool mIsAreaLight;
    bool mIsEmissionTwoSided;
    bool mIsEmissionOnly;
    uint mModel;
    uint mMaterial;
    uint mProfile;
    float mIOR;
    float mTransmission;
    float mThickness;
    float mAnisotropy;              // the medium's Henyey-Greenstein g, not the specular lobe's
    float3 mAbsorption;
    float3 mScattering;
    bool mIsFrontFace;
    bool mIsThinWalled;
    bool mIsSubsurfaceExit;

    // Hair ( MATERIAL_HAIR ): the fibre's direction, and h across its width, beta_m, beta_n and the
    // cuticle tilt. mNormal is then the viewer's side of the fibre's normal plane. Anisotropic
    // surfaces keep the direction their lobe stretches along here, perpendicular to mNormal.
    float3 mTangent;
    float4 mHair;
};

struct BSDFSample {
    float3 mDirection;
    SampledSpectrum mValue;
    float mPDF;
    float mEta;
    bool mIsDelta;
    bool mIsTransmitted;
};

struct PreviousVertex {
    float3 mPosition;
    float3 mNormal;// zero in media; the light sampler's context for MIS at emitter hits
    float mBSDFPDF;
    uint mLightCount;
};

struct MediumStack {
    uint mMaterials[kPathMediumStackCapacity];
    uint mCount;
};

struct MediumState {
    float3 mAbsorption;
    float3 mScattering;
    float mIOR;
    float mAnisotropy;
};

