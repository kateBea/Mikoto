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
// this layout ( PackedMaterial ), mirrored by Renderer/Core/MeshMaterialInfo.hh. Field order
// is the CPU order; only texture indices differ per renderer (each fills its own descriptors).

#pragma once

#include "BufferReference.slang"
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

// MaterialParameters::mFeatures: the optional sections a record fills, so a shader loads a
// section only when its feature can contribute ( kMaterialFeature* in MeshMaterialInfo.hh ).
// Sections read for a shading model ( lobes for clear coat, volume for subsurface ) or behind
// a valid texture index ( the surface detail for height maps ) need no bit.
static const uint MaterialFeatureSheen = 1u << 0;
static const uint MaterialFeatureSpecular = 1u << 1;
static const uint MaterialFeatureIridescence = 1u << 2;
static const uint MaterialFeatureLobes = 1u << 3;
static const uint MaterialFeatureCheckerboard = 1u << 4;
static const uint MaterialFeatureTextureTransforms = 1u << 5;
static const uint MaterialFeatureColorGradient = 1u << 6;
static const uint MaterialFeatureGraph = 1u << 7;
static const uint MaterialFeatureVideo = 1u << 8;// a video screen's display structure ( Video_Helpers )

// One stored material is the hot block below followed by cold sections, laid out as
// PackedMaterial. Every pixel loads only MaterialParameters; a section is loaded where its
// feature is used, so its fields are neither fetched nor kept in registers otherwise.
// Every block is a multiple of 16 bytes, so the sections follow each other without padding.
struct MaterialParameters {
    float4 mBaseColorFactor;
    float4 mEmissiveFactor;
    float4 mDiffuseFactor;
    float4 mSpecularFactor;        // RGB specular factor, W glossiness factor.
    float4 mSubsurface;            // Screen-space scatter scale, weight, shading model, cell bands.
    float4 mSurfaceShading;        // Coat weight/roughness, toon threshold/softness. Subsurface.w holds cell bands.
    float4 mUvTransform;
    uint4 mOpticalProperties;      // Shading model, thin wall, BSSRDF byte offset, Material*Bit flags.

    // This record's address, written by LoadMaterial ( stored as 0 ). The section loaders
    // read from it.
    uint64_t mRecordAddress;

    float mMetallicFactor;
    float mRoughnessFactor;
    float mAlphaMask;
    float mAlphaMaskCutoff;
    float mEmissiveStrength;
    float mNormalScale;

    int mWorkflow;
    int mIsBloomy;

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
    int mHeightIndex;
    uint mHeightUVSet;

    uint mFeatures;    // MaterialFeature* bits
    uint mGraphOutputs;// The graph's connected outputs ( MaterialGraphBinding::mConnectedMask ).
    uint mVideoDisplay[3];// A video screen's pixel grid and viewing angle ( Video_Helpers ).
};

// OpenPBR lobes ( material::LobeSettings ): EON diffuse roughness, anisotropy, its rotation in
// turns, coat darkening; the clear coat's transmittance tint ( RGB ) and IOR, and its normal map.
struct MaterialLobes {
    float4 mLobeShading;
    float4 mCoatTint;
    int mClearCoatNormalIndex;
    int mClearCoatNormalTextureSet;
    float mClearCoatNormalScale;
    float mPadding;
};

// KHR_materials_sheen: linear RGB/roughness; texture indices/UVs; visibility and albedo lookup.
struct MaterialSheen {
    float4 mSheenColorRoughness;
    int4 mSheenTextureInfo;
    uint4 mSheenOptions;
};

// KHR_materials_specular: linear RGB/strength; texture indices/UVs; enabled.
struct MaterialSpecular {
    float4 mSpecularColorStrength;
    int4 mSpecularTextureInfo;
    uint4 mSpecularOptions;
};

// KHR_materials_iridescence: factor, IOR, thickness endpoints ( nm ); texture indices/UVs.
struct MaterialIridescence {
    float4 mIridescence;
    int4 mIridescenceTextureInfo;
};

// Subsurface and transmission. The raster lanes come first; the physical optics are the
// path tracer's ( raster shading uses the preview lanes ).
struct MaterialVolume {
    float4 mSubsurfaceColorOpacity;// Per-channel scattering weight and suppression; not coverage.
    float4 mSubsurfaceTransmission;// Precomputed near/far attenuation RGB.
    float4 mOptical;               // IOR, transmission, artist thickness, dispersion ( 20 / Abbe number ).
    float4 mAbsorption;            // Inverse world units (conductor: eta); W: phase anisotropy.
    float4 mScattering;            // Inverse world units (conductor: k).
};

// Height mapping ( scale, midlevel, mode, maximum POM steps ) and the procedural checkerboard.
struct MaterialSurfaceDetail {
    float4 mHeightMapping;
    float4 mCheckerboardColorA;// RGB tint, enabled in W.
    float4 mCheckerboardColorB;// RGB tint, world-space cell size in W.
    float4 mCheckerboardOffset;
};

// The whole stored record, mirrored field for field by MeshMaterialInfo.
struct PackedMaterial {
    MaterialParameters mParameters;
    MaterialLobes mLobes;
    MaterialSheen mSheen;
    MaterialSpecular mSpecular;
    MaterialIridescence mIridescence;
    MaterialVolume mVolume;
    MaterialSurfaceDetail mSurfaceDetail;

    // KHR_texture_transform: two affine UV rows per MapType.
    float4 mTextureTransforms[MaterialTextureTransformRowCount];
    ColorGradientSettings mColorGradient;
    MaterialGraphBinding mGraph;
};

// Byte offsets of the sections, accumulated in PackedMaterial order.
uint GetMaterialLobesOffset() {
    return sizeof( MaterialParameters );
}

uint GetMaterialSheenOffset() {
    return GetMaterialLobesOffset() + sizeof( MaterialLobes );
}

uint GetMaterialSpecularOffset() {
    return GetMaterialSheenOffset() + sizeof( MaterialSheen );
}

uint GetMaterialIridescenceOffset() {
    return GetMaterialSpecularOffset() + sizeof( MaterialSpecular );
}

uint GetMaterialVolumeOffset() {
    return GetMaterialIridescenceOffset() + sizeof( MaterialIridescence );
}

uint GetMaterialSurfaceDetailOffset() {
    return GetMaterialVolumeOffset() + sizeof( MaterialVolume );
}

uint GetMaterialTransformOffset() {
    return GetMaterialSurfaceDetailOffset() + sizeof( MaterialSurfaceDetail );
}

uint GetMaterialGradientOffset() {
    return GetMaterialTransformOffset() + MaterialTextureTransformRowCount * sizeof( float4 );
}

uint GetMaterialGraphOffset() {
    return GetMaterialGradientOffset() + sizeof( ColorGradientSettings );
}

// The hot block of material index in a buffer of PackedMaterial records at materials.
MaterialParameters LoadMaterial( uint64_t materials, uint index ) {
    uint64_t record = materials + uint64_t( index ) * sizeof( PackedMaterial );
    MaterialParameters material = LoadBufferValue<MaterialParameters>( record, 0 );
    material.mRecordAddress = record;
    return material;
}

bool HasMaterialFeature( MaterialParameters material, uint feature ) {
    return ( material.mFeatures & feature ) != 0;
}

MaterialLobes LoadMaterialLobes( MaterialParameters material ) {
    return LoadBufferValue<MaterialLobes>( material.mRecordAddress, GetMaterialLobesOffset() );
}

// The lobes of a material without the feature: neutral EON/anisotropy and the default coat.
MaterialLobes GetDefaultMaterialLobes() {
    MaterialLobes lobes;
    lobes.mLobeShading = float4( 0.0 );
    lobes.mCoatTint = float4( 1.0, 1.0, 1.0, 1.5 );
    lobes.mClearCoatNormalIndex = INVALID_TEXTURE_INDEX;
    lobes.mClearCoatNormalTextureSet = 0;
    lobes.mClearCoatNormalScale = 1.0;
    lobes.mPadding = 0.0;
    return lobes;
}

// Lobes for shading: loaded for the clear coat ( its tint and IOR ) or when they are not neutral.
MaterialLobes GetMaterialLobes( MaterialParameters material, bool clearCoat ) {
    return clearCoat || HasMaterialFeature( material, MaterialFeatureLobes ) ? LoadMaterialLobes( material ) : GetDefaultMaterialLobes();
}

MaterialSheen LoadMaterialSheen( MaterialParameters material ) {
    return LoadBufferValue<MaterialSheen>( material.mRecordAddress, GetMaterialSheenOffset() );
}

MaterialSpecular LoadMaterialSpecular( MaterialParameters material ) {
    return LoadBufferValue<MaterialSpecular>( material.mRecordAddress, GetMaterialSpecularOffset() );
}

MaterialIridescence LoadMaterialIridescence( MaterialParameters material ) {
    return LoadBufferValue<MaterialIridescence>( material.mRecordAddress, GetMaterialIridescenceOffset() );
}

MaterialVolume LoadMaterialVolume( MaterialParameters material ) {
    return LoadBufferValue<MaterialVolume>( material.mRecordAddress, GetMaterialVolumeOffset() );
}

MaterialSurfaceDetail LoadMaterialSurfaceDetail( MaterialParameters material ) {
    return LoadBufferValue<MaterialSurfaceDetail>( material.mRecordAddress, GetMaterialSurfaceDetailOffset() );
}

// One map's two transform rows; identity when no map of the material is transformed.
TextureTransformRows LoadMaterialTextureTransform( MaterialParameters material, uint map ) {
    if ( !HasMaterialFeature( material, MaterialFeatureTextureTransforms ) ) {
        TextureTransformRows identity;
        identity.mRow0 = float4( 1.0, 0.0, 0.0, 0.0 );
        identity.mRow1 = float4( 0.0, 1.0, 0.0, 0.0 );
        return identity;
    }
    return LoadBufferValue<TextureTransformRows>( material.mRecordAddress, GetMaterialTransformOffset() + map * sizeof( TextureTransformRows ) );
}

ColorGradientSettings LoadMaterialColorGradient( MaterialParameters material ) {
    return LoadBufferValue<ColorGradientSettings>( material.mRecordAddress, GetMaterialGradientOffset() );
}

// The graph binding; an empty binding ( no program ) when the material has no graph.
MaterialGraphBinding LoadMaterialGraph( MaterialParameters material ) {
    if ( !HasMaterialFeature( material, MaterialFeatureGraph ) ) {
        MaterialGraphBinding graph = {};
        return graph;
    }
    return LoadBufferValue<MaterialGraphBinding>( material.mRecordAddress, GetMaterialGraphOffset() );
}
