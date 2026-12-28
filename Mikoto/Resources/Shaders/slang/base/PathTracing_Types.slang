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
#include "../openpbr/OpenPbr_Parameters.slang"

// A hit or a medium event, as transport sees it. A surface carries OpenPBR's parameters at the hit
// ( openpbr/OpenPbr_Parameters.slang ), already through its textures, graph and decals.
struct Surface {
    float3 mPosition;
    float3 mPositionError;
    float3 mNormal;
    float3 mGeometricNormal;
    // The direction anisotropic lobes stretch along, perpendicular to mNormal. Hair keeps the fibre's
    // direction here.
    float3 mTangent;
    float3 mCoatNormal;// geometry_coat_normal; zero where the coat follows mNormal
    bool mIsFrontFace;

    OpenPbrPoint mOpenPbr;
    float3 mEmission;// radiance in shader units ( an area emitter's light, or the material's emission )

    float mAlpha;
    float mCutoff;
    uint mAlphaMode;
    bool mIsDoubleSided;
    bool mIsSolidVolume; // glass or skin with an interior: entered and left through either side
    bool mIsAreaLight;
    bool mIsEmissionTwoSided;
    bool mIsEmissionOnly;
    uint mModel;   // SurfaceModel*, MATERIAL_HAIR or MATERIAL_MEDIUM
    uint mMaterial;
    uint mProfile; // the subsurface profile's byte offset in the scene data
    bool mIsSubsurfaceExit;

    // specular_ior, and the index of the medium on the outward side ( the integrator's medium stack;
    // 1 for air ).
    float mIOR;
    float mExteriorIor;

    // A measured metal's complex index ( MaterialVolume::mConductorEta, mConductorK ), which the BSDF
    // turns into OpenPBR's F82-tint metal.
    bool mHasMeasuredConductor;
    float3 mConductorEta;
    float3 mConductorK;

    // The medium a transmissive surface encloses ( GetOpenPbrMedium ), or a medium event's own, with
    // its Henyey-Greenstein g; per scene unit.
    float3 mAbsorption;
    float3 mScattering;
    float mAnisotropy;
    // A medium event's second phase lobe: g, weight, and Draine's alpha ( 0 for Henyey-Greenstein ).
    // A zero weight leaves the one lobe above ( MediumPhase in PathTracing_Media ).
    float4 mPhaseLobe;

    // Hair ( MATERIAL_HAIR ): h across the fibre, beta_m, beta_n and the cuticle tilt.
    float4 mHair;
    uint mHairOffsets;// how many offsets across the fibre are averaged ( GetHairOffset )

    // A tube of hair: its direction and radius. The position is then in its middle. Zero elsewhere.
    float4 mFibre;
};

struct BSDFSample {
    float3 mDirection;
    SampledSpectrum mValue;
    float mPDF;
    float mEta;
    bool mIsDelta;
    bool mIsTransmitted;
    bool mIsSubsurface;// a transmission into OpenPBR's subsurface: the BSSRDF walk takes over
};

struct PreviousVertex {
    float3 mPosition;
    float3 mNormal;// zero in media; the light sampler's context for MIS at emitter hits
    float mBSDFPDF;
    uint mLightCount;
    bool mIsSpread;  // the bounce went anywhere: what it meets isn't seen as in a mirror ( PathTracing_Drawn )
    bool mSkipsLight;// ReSTIR DI counted this bounce's direct light ( Restir_Surface ): its emitter and sky hits add nothing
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

