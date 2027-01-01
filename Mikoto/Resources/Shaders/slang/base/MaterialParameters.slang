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

// The OpenPBR material record shared by every renderer: raster passes and the path tracer read
// this layout ( PackedMaterial ), mirrored by Renderer/Core/MeshMaterialInfo.hh. Field order is
// the CPU order; only texture indices differ per renderer ( each fills its own descriptors ).
// Field names follow OpenPBR's parameters: https://academysoftwarefoundation.github.io/OpenPBR/

#pragma once

#include "BufferReference.slang"
#include "ColorGradient_Helpers.slang"
#include "MaterialGraph_Helpers.slang"
#include "PixelArt_Helpers.slang"
#include "TextureTransform_Helpers.slang"

// material::SurfaceModel: OpenPBR, or a raster look outside it ( the path tracer shades every
// model with its OpenPBR parameters ).
static const uint SurfaceModelOpenPbr = 0;
static const uint SurfaceModelToon = 1;
static const uint SurfaceModelFlat = 2;
static const uint SurfaceModelCell = 3;
static const uint SurfaceModelUnlit = 4;
static const uint SurfaceModelAnime = 5;

// material::AlphaMode
static const uint AlphaModeOpaque = 0;
static const uint AlphaModeMask = 1;
static const uint AlphaModeBlend = 2;

static const int INVALID_TEXTURE_INDEX = -1;

// MaterialParameters::mTextures: a descriptor index in the low bits, above it the size a texture that
// just grew may show, as the power of two in sixteenths; 0 shows all of it ( MeshMaterialInfo.hh ).
static const uint MaterialTextureFadeShift = 20;
static const uint MaterialTextureFadeMask = 0xFFu;
static const float MaterialTextureFadeSteps = 16.0;

// MaterialParameters::mFlags.y; kMaterial*Bit in MeshMaterialInfo.hh.
static const uint MaterialDoubleSidedBit = 1u << 0;
static const uint MaterialAreaEmitterBit = 1u << 1;
static const uint MaterialTwoSidedEmissionBit = 1u << 2;
static const uint MaterialPureEmitterBit = 1u << 3;
static const uint MaterialBloomBit = 1u << 4;
static const uint MaterialAfterDepthOfFieldBit = 1u << 5;
static const uint MaterialRoughnessInRedBit = 1u << 6;// and metalness in green: a map of two channels
static const uint MaterialSpecularInRedBit = 1u << 7;// specular_weight from a map without alpha
static const uint MaterialEmissionFollowsExposureBit = 1u << 14;// 1 is the picture's white ( GetUnlitLight )
static const uint MaterialHardPixelsBit = 1u << 15;// pixel art: textures are read at the middle of a texel ( SnapToTexel )
// The decal channels the material refuses ( kDecalChannel* bits ), from this bit up; 0 takes them all.
static const uint MaterialDecalRefusedShift = 8;
static const uint MaterialDecalRefusedMask = 0x3Fu;

// MaterialParameters::mFlags.w: the OpenPBR lobes the material can show ( kOpenPbrFeature* in
// Material/OpenPbr.hh ), textures and the graph included. Shaders skip a lobe whose bit is clear.
static const uint OpenPbrFeatureMetal = 1u << 0;
static const uint OpenPbrFeatureTransmission = 1u << 1;
static const uint OpenPbrFeatureSubsurface = 1u << 2;
static const uint OpenPbrFeatureCoat = 1u << 3;
static const uint OpenPbrFeatureFuzz = 1u << 4;
static const uint OpenPbrFeatureThinFilm = 1u << 5;
static const uint OpenPbrFeatureEmission = 1u << 6;
static const uint OpenPbrFeatureAnisotropy = 1u << 7;
static const uint OpenPbrFeatureDispersion = 1u << 8;
static const uint OpenPbrFeatureThinWalled = 1u << 9;
static const uint OpenPbrFeatureCutout = 1u << 10;
static const uint OpenPbrFeatureTexturedSubsurface = 1u << 11;
static const uint OpenPbrFeatureTintedTransmission = 1u << 12;// by the base color, as glTF's

// The decal channels a material takes ( kDecalChannelAll minus those it refuses ).
uint GetMaterialDecalChannels( uint flags ) {
    return ~( flags >> MaterialDecalRefusedShift ) & MaterialDecalRefusedMask;
}

// MaterialParameters::mFeatures: the cold sections a record fills, so a shader loads a section
// only when its feature can contribute ( kMaterialFeature* in MeshMaterialInfo.hh ). The surface
// detail behind a valid height map needs no bit.
static const uint MaterialFeatureLayers = 1u << 0;  // coat, fuzz, thin film, anisotropy
static const uint MaterialFeatureVolume = 1u << 1;  // transmission, subsurface, measured metal
static const uint MaterialFeatureRaster = 1u << 2;  // toon and cell looks, screen-space subsurface
static const uint MaterialFeatureCheckerboard = 1u << 3;
static const uint MaterialFeatureTextureTransforms = 1u << 4;
static const uint MaterialFeatureColorGradient = 1u << 5;
static const uint MaterialFeatureGraph = 1u << 6;
static const uint MaterialFeatureVideo = 1u << 7;// a video screen's display structure ( Video_Helpers )
static const uint MaterialFeatureAnime = 1u << 8;

// One stored material is the hot block below followed by cold sections, laid out as
// PackedMaterial. Every pixel loads only MaterialParameters; a section is loaded where its
// feature is used, so its fields are neither fetched nor kept in registers otherwise.
// Every block is a multiple of 16 bytes, so the sections follow each other without padding.
struct MaterialParameters {
    float4 mBaseColorWeight;    // base_color, base_weight
    float4 mSpecularColorWeight;// specular_color, specular_weight
    float4 mEmission;           // emission radiance in shader units ( colour × luminance × kPhotometricScale ), geometry_opacity
    float4 mUvTransform;
    float4 mSurface;            // base_metalness, specular_roughness, specular_ior, base_diffuse_roughness
    uint4 mFlags;               // SurfaceModel*, Material*Bit flags, BSSRDF byte offset, OpenPbrFeature* bits

    // This record's address, written by LoadMaterial ( stored as 0 ). The section loaders
    // read from it.
    uint64_t mRecordAddress;

    float mAlphaCutoff;
    uint mAlphaMode;// AlphaMode*
    float mNormalScale;
    float mOcclusionStrength;
    uint mUvSets;// Bit per MaterialMap*: set when the map reads UV set 1.

    int mTextures[MaterialTextureMapCount];// Per MaterialMap* its descriptor index and fade, or INVALID_TEXTURE_INDEX ( GetMaterialTexture ).

    uint mFeatures;    // MaterialFeature* bits
    uint mGraphOutputs;// The graph's connected outputs ( MaterialGraphBinding::mConnectedMask ).
    uint mVideoDisplay[3];// A video screen's pixel grid and viewing angle ( Video_Helpers ).
    uint mLinearMaps;// Bit per MaterialMap*: set when the map already reads as linear light ( sRGB formats, HDR ).
    uint mMissingLevels;// 0 without streamed textures, else one more than the levels one of them misses.
    float mPorosity;// how much water it soaks up, 0 to 1; kAutomaticPorosity, or below 0 where the weather leaves it alone
    uint mPadding[2];
};

// Coat, fuzz, thin film and anisotropy.
struct MaterialLayers {
    float4 mCoatColorWeight;// coat_color, coat_weight
    float4 mCoat;           // coat_roughness, coat_ior, coat_darkening, coat normal map scale
    float4 mFuzzColorWeight;// fuzz_color, fuzz_weight
    float4 mFuzzFilm;       // fuzz_roughness, thin_film_weight, thin_film_thickness ( µm ), thin_film_ior
    float4 mAnisotropy;     // specular_roughness_anisotropy, its rotation ( turns ), coat_roughness_anisotropy, its rotation
};

// Transmission, subsurface and a measured metal.
struct MaterialVolume {
    float4 mTransmissionColorWeight;// transmission_color, transmission_weight
    float4 mTransmission;           // transmission_depth, scatter_anisotropy, dispersion_scale, dispersion_abbe_number
    float4 mTransmissionScatter;    // transmission_scatter, geometry_thin_walled
    float4 mSubsurfaceColorWeight;  // subsurface_color, subsurface_weight
    float4 mSubsurfaceRadius;       // subsurface_radius × radius_scale per channel ( scene units ), scatter_anisotropy
    float4 mConductorEta;           // measured complex index ( eta ), enabled in W
    float4 mConductorK;
};

// The raster looks outside OpenPBR.
struct MaterialRaster {
    float4 mStylized;          // toon threshold, toon softness, cell bands, contour width in pixels
    float4 mContourColor;
    float4 mScreenSubsurface;  // strength, light through thin parts, thickness in metres ( 0: from the shadow maps )
};

// The anime look ( material::AnimeSettings ).
struct MaterialAnime {
    float4 mTints[4];// shadow tints; W: the edge, its softness, the highlight, its size
    float4 mLight;   // own light, brightness, edge light, AnimePart*
    float4 mSkin;    // the tint of skin, AnimeFlag* bits
    float4 mOutline; // its color or how bright it is against the texture, width in pixels
    float4 mExtra;   // whether the outline has a color, strength through hair, lens depth, lens strength
};

// Height mapping ( scale, midlevel, mode, maximum POM steps ) and the procedural checkerboard.
struct MaterialSurfaceDetail {
    float4 mHeightMapping;
    float4 mCheckerboardColorA;// RGB tint, enabled in W: 2 with small squares.
    float4 mCheckerboardColorB;// RGB tint, world-space cell size in W.
    float4 mCheckerboardOffset;// width of grid lines in W, 0 for a checkerboard
};

// The whole stored record, mirrored field for field by MeshMaterialInfo.
struct PackedMaterial {
    MaterialParameters mParameters;
    MaterialLayers mLayers;
    MaterialVolume mVolume;
    MaterialRaster mRaster;
    MaterialAnime mAnime;
    MaterialSurfaceDetail mSurfaceDetail;

    // KHR_texture_transform: two affine UV rows per MaterialMap*.
    float4 mTextureTransforms[MaterialTextureTransformRowCount];
    ColorGradientSettings mColorGradient;
    MaterialGraphBinding mGraph;
};

// Byte offsets of the sections, accumulated in PackedMaterial order.
uint GetMaterialLayersOffset() {
    return sizeof( MaterialParameters );
}

uint GetMaterialVolumeOffset() {
    return GetMaterialLayersOffset() + sizeof( MaterialLayers );
}

uint GetMaterialRasterOffset() {
    return GetMaterialVolumeOffset() + sizeof( MaterialVolume );
}

uint GetMaterialAnimeOffset() {
    return GetMaterialRasterOffset() + sizeof( MaterialRaster );
}

uint GetMaterialSurfaceDetailOffset() {
    return GetMaterialAnimeOffset() + sizeof( MaterialAnime );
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

bool HasOpenPbrFeature( MaterialParameters material, uint feature ) {
    return ( material.mFlags.w & feature ) != 0;
}

uint GetSurfaceModel( MaterialParameters material ) {
    return material.mFlags.x;
}

// The descriptor index of a map, and the UV set it reads.
int GetMaterialTexture( MaterialParameters material, uint map ) {
    int texture = material.mTextures[map];
    return texture < 0 ? texture : texture & int( ( 1u << MaterialTextureFadeShift ) - 1u );
}

// A UV derivative of a map that is bound, no shorter than a texel of the size the map may show yet:
// the levels a texture just got come in over a moment instead of at once.
float2 WidenMaterialGradient( MaterialParameters material, uint map, float2 gradient ) {
    uint fade = ( uint( material.mTextures[map] ) >> MaterialTextureFadeShift ) & MaterialTextureFadeMask;
    if ( fade == 0 ) {
        return gradient;
    }
    float shortest = exp2( -float( fade ) / MaterialTextureFadeSteps );
    float current = length( gradient );
    return current >= shortest ? gradient : current > 0.0 ? gradient * ( shortest / current ) : float2( shortest, 0.0 );
}

uint GetMaterialUvSet( MaterialParameters material, uint map ) {
    return ( material.mUvSets >> map ) & 1u;
}

// The layers; neutral ( no coat, fuzz or film, isotropic ) when the material has none.
MaterialLayers LoadMaterialLayers( MaterialParameters material ) {
    if ( !HasMaterialFeature( material, MaterialFeatureLayers ) ) {
        MaterialLayers layers;
        layers.mCoatColorWeight = float4( 1.0, 1.0, 1.0, 0.0 );
        layers.mCoat = float4( 0.0, 1.6, 1.0, 1.0 );
        layers.mFuzzColorWeight = float4( 1.0, 1.0, 1.0, 0.0 );
        layers.mFuzzFilm = float4( 0.5, 0.0, 0.5, 1.4 );
        layers.mAnisotropy = float4( 0.0 );
        return layers;
    }
    return LoadBufferValue<MaterialLayers>( material.mRecordAddress, GetMaterialLayersOffset() );
}

// The volume; no transmission, subsurface or measured metal when the material has none.
MaterialVolume LoadMaterialVolume( MaterialParameters material ) {
    if ( !HasMaterialFeature( material, MaterialFeatureVolume ) ) {
        MaterialVolume volume = {};
        volume.mTransmissionColorWeight = float4( 1.0, 1.0, 1.0, 0.0 );
        volume.mSubsurfaceColorWeight = float4( 0.8, 0.8, 0.8, 0.0 );
        return volume;
    }
    return LoadBufferValue<MaterialVolume>( material.mRecordAddress, GetMaterialVolumeOffset() );
}

MaterialRaster LoadMaterialRaster( MaterialParameters material ) {
    return LoadBufferValue<MaterialRaster>( material.mRecordAddress, GetMaterialRasterOffset() );
}

MaterialAnime LoadMaterialAnime( MaterialParameters material ) {
    return LoadBufferValue<MaterialAnime>( material.mRecordAddress, GetMaterialAnimeOffset() );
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
