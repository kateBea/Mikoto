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

// The material record shared by every renderer: raster passes and the path tracer read
// this layout, mirrored by Renderer/Core/MeshMaterialInfo.hh. Field order is the CPU
// order; only texture indices differ per renderer (each fills its own descriptors).

#pragma once

#include "ColorGradient_Helpers.slang"
#include "MaterialGraph_Helpers.slang"
#include "TextureTransform_Helpers.slang"

static const int PBR_WORKFLOW_METALLIC_ROUGHNESS = 0;
static const int PBR_WORKFLOW_SPECULAR_GLOSSINESS = 1;
static const int PBR_WORKFLOW_UNLIT = 2;

static const int PBR_ALPHA_OPAQUE = 0;
static const int PBR_ALPHA_MASK = 1;
static const int PBR_ALPHA_BLEND = 2;

static const int INVALID_UV_SET = -1;
static const int INVALID_TEXTURE_INDEX = -1;

// MaterialParameters::mOpticalProperties.w; kMaterial*Bit in MeshMaterialInfo.hh.
static const uint MaterialDoubleSidedBit = 1u << 0;
static const uint MaterialAreaEmitterBit = 1u << 1;
static const uint MaterialTwoSidedEmissionBit = 1u << 2;
static const uint MaterialPureEmitterBit = 1u << 3;
// The decal channels the material refuses ( kDecalChannel* bits ), from this bit up; 0 takes them all.
static const uint MaterialDecalRefusedShift = 8;
static const uint MaterialDecalRefusedMask = 0x3Fu;

// The decal channels a material takes ( kDecalChannelAll minus those it refuses ).
uint GetMaterialDecalChannels( uint flags ) {
    return ~( flags >> MaterialDecalRefusedShift ) & MaterialDecalRefusedMask;
}

struct MaterialParameters {
    float4 mBaseColorFactor;
    float4 mEmissiveFactor;
    float4 mDiffuseFactor;
    float4 mSpecularFactor; // RGB specular factor, W glossiness factor.

    float mMetallicFactor;
    float mRoughnessFactor;
    float mAlphaMask;
    float mAlphaMaskCutoff;
    float mEmissiveStrength;

    int mBaseColorTextureSet;
    int mMetallicRoughnessTextureSet;
    int mSpecularGlossinessSet;
    int mNormalTextureSet;
    int mOcclusionTextureSet;
    int mEmissiveTextureSet;

    int mAlbedoIndex;
    int mDiffuseIndex;
    int mNormalIndex;
    int mMetallicIndex;
    int mRoughnessIndex;
    int mAoIndex;
    int mEmissiveIndex;
    int mMetallicRoughnessIndex;
    int mSpecularGlossinessIndex;

    int mIsBloomy;

    int mWorkflow;

    int mPadding[2];
    float4 mSubsurface;            // Screen-space scatter scale, weight, shading model, cell bands.
    float4 mSurfaceShading;        // Coat weight/roughness, toon threshold/softness. Subsurface.w holds cell bands.
    float4 mSubsurfaceColorOpacity;// Per-channel scattering weight and suppression; not coverage.
    
    int mClearCoatNormalIndex;
    int mClearCoatNormalTextureSet;
    float mClearCoatNormalScale;
    
    float mNormalScale;
    float4 mSubsurfaceTransmission;// Precomputed near/far attenuation RGB.
    float4 mUvTransform;

    float4 mHeightMapping;// Scale, midlevel, mode, maximum POM steps
    int mHeightIndex;
    uint mHeightUVSet;
    uint2 mHeightPadding;
    
    float4 mCheckerboardColorA;
    float4 mCheckerboardColorB;
    float4 mCheckerboardOffset;

    // KHR_materials_sheen; matches MeshMaterialInfo.
    float4 mSheenColorRoughness;
    int4 mSheenTextureInfo;
    uint4 mSheenOptions;
    
    // KHR_materials_specular: linear RGB/strength; texture indices/UVs; enabled.
    float4 mSpecularColorStrength;
    int4 mSpecularTextureInfo;
    uint4 mSpecularOptions;
    
    // KHR_materials_iridescence: synchronized with the corresponding CPU record.
    float4 mIridescence;
    int4 mIridescenceTextureInfo;

    // OpenPBR lobes ( material::LobeSettings ): EON diffuse roughness, anisotropy, its rotation in
    // turns, coat darkening; the clear coat's transmittance tint ( RGB ) and IOR.
    float4 mLobeShading;
    float4 mCoatTint;

    // Physical optics for path tracing; raster shading uses the preview lanes above.
    float4 mOptical;          // IOR, transmission, artist thickness, dispersion ( 20 / Abbe number ).
    float4 mAbsorption;       // Inverse world units (conductor: eta); W: phase anisotropy.
    float4 mScattering;       // Inverse world units (conductor: k).
    uint4 mOpticalProperties; // Shading model, thin wall, BSSRDF byte offset, Material*Bit flags.

    // KHR_texture_transform: two affine UV rows per MapType.
    float4 mTextureTransforms[MaterialTextureTransformRowCount];
    ColorGradientSettings mColorGradient;
    MaterialGraphBinding mGraph;
};

// Byte offsets of the trailing tables. They let a reader fetch one table, or one
// texture transform, without loading the whole record. Both tables are multiples
// of 16 bytes, so the record has no tail padding and the offsets count back exactly.
uint GetMaterialGraphOffset() {
    return sizeof( MaterialParameters ) - sizeof( MaterialGraphBinding );
}

uint GetMaterialGradientOffset() {
    return GetMaterialGraphOffset() - sizeof( ColorGradientSettings );
}

uint GetMaterialTransformOffset() {
    return GetMaterialGradientOffset() - MaterialTextureTransformRowCount * sizeof( float4 );
}
