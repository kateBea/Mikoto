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

// OpenPBR's parameters at a surface point, resolved from the material record every renderer shares
// ( base/MaterialParameters.slang, Renderer/Core/MeshMaterialInfo.hh ): factors times their texture
// roles, then the material graph's outputs. Raster and the path tracer resolve the same way and
// differ only in how they sample textures ( IMaterialTextures ).
// https://academysoftwarefoundation.github.io/OpenPBR/

#pragma once

#include "../base/MaterialGraph_Helpers.slang"
#include "../base/MaterialParameters.slang"
#include "../base/Srgb_Helpers.slang"

/** A color map's texel in linear light. The hardware decodes sRGB formats, the shader the others. */
float3 GetMaterialMapColor( MaterialParameters material, uint map, float3 texel ) {
    return ( ( material.mLinearMaps >> map ) & 1u ) != 0 ? texel : DecodeSrgb( texel );
}

/** OpenPBR's parameters at a point, RGB. Names follow the specification's. */
struct OpenPbrPoint {
    float3 mBaseColor;
    float mBaseWeight;
    float mMetalness;
    float mDiffuseRoughness;

    float3 mSpecularColor;
    float mSpecularWeight;
    float mSpecularRoughness;
    float mSpecularAnisotropy;
    float mSpecularRotation;// turns about the normal
    float mSpecularIor;

    float mTransmissionWeight;
    float3 mTransmissionColor;
    float mTransmissionDepth;
    float3 mTransmissionScatter;
    float mTransmissionScatterAnisotropy;
    float mDispersionScale;
    float mAbbeNumber;

    float mSubsurfaceWeight;
    float3 mSubsurfaceColor;
    float3 mSubsurfaceRadius;// mean free path per channel, scene units
    float mSubsurfaceAnisotropy;

    float mCoatWeight;
    float3 mCoatColor;
    float mCoatRoughness;
    float mCoatAnisotropy;
    float mCoatRotation;// turns about the normal
    float mCoatIor;
    float mCoatDarkening;

    float mFuzzWeight;
    float3 mFuzzColor;
    float mFuzzRoughness;

    float mIrisWeight;// not OpenPBR's: an iris under the coat ( GetIrisLight )

    float mThinFilmWeight;
    float mThinFilmThickness;// micrometres
    float mThinFilmIor;

    float3 mEmission;// radiance in shader units: emission_color × emission_luminance × kPhotometricScale
    float mOpacity;
    bool mThinWalled;
};

/** How a renderer samples a material's texture roles: raster with its derivatives, the path tracer
 *  with the ray's footprint. Sample returns one for a role without a texture ( texture < 0 ). */
interface IMaterialTextures {
    float4 Sample( uint map, int texture );
};

// No textures: ResolveOpenPbrPoint then gives the record's factors.
struct NoMaterialTextures : IMaterialTextures {
    float4 Sample( uint map, int texture ) {
        return float4( 1.0 );
    }
};

/** OpenPBR's parameters from the record and its textures ( MapType's channel conventions ): factors
 *  times maps, the base colour and opacity also times the vertex colour. */
OpenPbrPoint ResolveOpenPbrPoint<T : IMaterialTextures>( MaterialParameters material, MaterialLayers layers, MaterialVolume volume,
    T textures, float4 vertexColor ) {
    OpenPbrPoint p;
    float4 base = textures.Sample( MaterialMapBaseColor, GetMaterialTexture( material, MaterialMapBaseColor ) );
    float3 baseTint = GetMaterialMapColor( material, MaterialMapBaseColor, base.rgb ) * vertexColor.rgb;
    p.mBaseColor = material.mBaseColorWeight.rgb * baseTint;
    p.mBaseWeight = material.mBaseColorWeight.w;
    p.mOpacity = saturate( material.mEmission.w * base.a * vertexColor.a );

    float4 packed = textures.Sample( MaterialMapMetalnessRoughness, GetMaterialTexture( material, MaterialMapMetalnessRoughness ) );
    float metalness = textures.Sample( MaterialMapMetalness, GetMaterialTexture( material, MaterialMapMetalness ) ).r;
    float roughness = textures.Sample( MaterialMapRoughness, GetMaterialTexture( material, MaterialMapRoughness ) ).r;
    float2 roughnessMetalness = ( material.mFlags.y & MaterialRoughnessInRedBit ) != 0 ? packed.rg : packed.gb;
    p.mMetalness = saturate( material.mSurface.x * roughnessMetalness.y * metalness );
    p.mSpecularRoughness = saturate( material.mSurface.y * roughnessMetalness.x * roughness );
    p.mSpecularIor = material.mSurface.z;
    p.mDiffuseRoughness = saturate( material.mSurface.w );

    float4 specular = textures.Sample( MaterialMapSpecularWeight, GetMaterialTexture( material, MaterialMapSpecularWeight ) );
    p.mSpecularWeight = max( material.mSpecularColorWeight.w * ( ( material.mFlags.y & MaterialSpecularInRedBit ) != 0 ? specular.r : specular.a ), 0.0 );
    p.mSpecularColor = material.mSpecularColorWeight.rgb *
                       GetMaterialMapColor( material, MaterialMapSpecularColor, textures.Sample( MaterialMapSpecularColor, GetMaterialTexture( material, MaterialMapSpecularColor ) ).rgb );
    p.mSpecularAnisotropy = layers.mAnisotropy.x;
    p.mSpecularRotation = layers.mAnisotropy.y;

    p.mEmission = material.mEmission.rgb * GetMaterialMapColor( material, MaterialMapEmission, textures.Sample( MaterialMapEmission, GetMaterialTexture( material, MaterialMapEmission ) ).rgb );

    p.mCoatWeight = saturate( layers.mCoatColorWeight.w * textures.Sample( MaterialMapCoatWeight, GetMaterialTexture( material, MaterialMapCoatWeight ) ).r );
    p.mCoatColor = layers.mCoatColorWeight.rgb;
    p.mCoatRoughness = saturate( layers.mCoat.x * textures.Sample( MaterialMapCoatRoughness, GetMaterialTexture( material, MaterialMapCoatRoughness ) ).g );
    p.mCoatIor = layers.mCoat.y;
    p.mCoatDarkening = layers.mCoat.z;
    p.mCoatAnisotropy = layers.mAnisotropy.z;
    p.mCoatRotation = layers.mAnisotropy.w;

    p.mFuzzWeight = layers.mFuzzColorWeight.w;
    p.mFuzzColor = layers.mFuzzColorWeight.rgb * GetMaterialMapColor( material, MaterialMapFuzzColor, textures.Sample( MaterialMapFuzzColor, GetMaterialTexture( material, MaterialMapFuzzColor ) ).rgb );
    p.mFuzzRoughness = saturate( layers.mFuzzFilm.x * textures.Sample( MaterialMapFuzzRoughness, GetMaterialTexture( material, MaterialMapFuzzRoughness ) ).a );

    p.mIrisWeight = 0.0;
    p.mThinFilmWeight = layers.mFuzzFilm.y;
    p.mThinFilmThickness = layers.mFuzzFilm.z * textures.Sample( MaterialMapThinFilmThickness, GetMaterialTexture( material, MaterialMapThinFilmThickness ) ).g;
    p.mThinFilmIor = layers.mFuzzFilm.w;

    p.mTransmissionWeight = saturate( volume.mTransmissionColorWeight.w *
                                      textures.Sample( MaterialMapTransmissionWeight, GetMaterialTexture( material, MaterialMapTransmissionWeight ) ).r );
    p.mTransmissionColor = volume.mTransmissionColorWeight.rgb;
    p.mTransmissionDepth = volume.mTransmission.x;
    // With a depth, the color is the inside's, which no texture reaches.
    if ( HasOpenPbrFeature( material, OpenPbrFeatureTintedTransmission ) && p.mTransmissionDepth <= 0.0 ) {
        p.mTransmissionColor *= p.mBaseColor;
    }
    p.mTransmissionScatterAnisotropy = volume.mTransmission.y;
    p.mDispersionScale = volume.mTransmission.z;
    p.mAbbeNumber = volume.mTransmission.w;
    p.mTransmissionScatter = volume.mTransmissionScatter.rgb;
    p.mThinWalled = volume.mTransmissionScatter.w != 0.0;

    p.mSubsurfaceWeight = volume.mSubsurfaceColorWeight.w;
    p.mSubsurfaceColor = volume.mSubsurfaceColorWeight.rgb * ( HasOpenPbrFeature( material, OpenPbrFeatureTexturedSubsurface ) ? baseTint : float3( 1.0 ) );
    p.mSubsurfaceRadius = volume.mSubsurfaceRadius.rgb;
    p.mSubsurfaceAnisotropy = volume.mSubsurfaceRadius.w;
    return p;
}

/** The material graph's outputs replace the parameters they drive, texture lookups included ( a
 *  connected socket owns the whole property ). The graph's emission is a colour times a strength in
 *  shader units, as the record's radiance is: a strength alone keeps the record's hue, a colour alone
 *  its brightness. */
void ApplyOpenPbrGraph( inout OpenPbrPoint p, MaterialGraphResult graph ) {
    if ( ( graph.mMask & GraphColor ) != 0 ) {
        p.mBaseColor = max( graph.mColorOpacity.rgb, 0.0 );
    }
    if ( ( graph.mMask & GraphOpacity ) != 0 ) {
        p.mOpacity = saturate( graph.mColorOpacity.a );
    }
    if ( ( graph.mMask & GraphMetallic ) != 0 ) {
        p.mMetalness = saturate( graph.mSurface.x );
    }
    if ( ( graph.mMask & GraphRoughness ) != 0 ) {
        p.mSpecularRoughness = saturate( graph.mSurface.y );
    }
    if ( ( graph.mMask & ( GraphEmissionColor | GraphEmissionStrength ) ) != 0 ) {
        float brightest = max( p.mEmission.r, max( p.mEmission.g, p.mEmission.b ) );
        float3 color = ( graph.mMask & GraphEmissionColor ) != 0 ? graph.mEmission.rgb : ( brightest > 0.0 ? p.mEmission / brightest : float3( 1.0 ) );
        float strength = ( graph.mMask & GraphEmissionStrength ) != 0 ? graph.mSurface.z : brightest;
        p.mEmission = max( color * strength, 0.0 );
    }
    if ( ( graph.mMask & GraphCoatWeight ) != 0 ) {
        p.mCoatWeight = saturate( graph.mLayers.x );
    }
    if ( ( graph.mMask & GraphFuzzWeight ) != 0 ) {
        p.mFuzzWeight = saturate( graph.mLayers.y );
    }
    if ( ( graph.mMask & GraphTransmissionWeight ) != 0 ) {
        p.mTransmissionWeight = saturate( graph.mLayers.z );
    }
    if ( ( graph.mMask & GraphThinFilmWeight ) != 0 ) {
        p.mThinFilmWeight = saturate( graph.mLayers.w );
    }
    // specular_weight may exceed one: above it raises the dielectric's effective IOR.
    if ( ( graph.mMask & GraphSpecularWeight ) != 0 ) {
        p.mSpecularWeight = max( graph.mLobes.x, 0.0 );
    }
    if ( ( graph.mMask & GraphCoatRoughness ) != 0 ) {
        p.mCoatRoughness = saturate( graph.mLobes.y );
    }
    if ( ( graph.mMask & GraphSubsurfaceWeight ) != 0 ) {
        p.mSubsurfaceWeight = saturate( graph.mLobes.z );
    }
    if ( ( graph.mMask & GraphIrisWeight ) != 0 ) {
        p.mIrisWeight = saturate( graph.mSurface.w );
    }
    if ( ( graph.mMask & GraphFuzzColor ) != 0 ) {
        p.mFuzzColor = saturate( graph.mFuzzColor.rgb );
    }
}

/** The interior medium a transmissive surface encloses ( OpenPBR's transmission volume ): Beer-Lambert
 *  absorption reaching transmission_color at transmission_depth, and the scattering albedo-like
 *  transmission_scatter at the same depth:
 *
 *    sigma_a = -ln( transmission_color ) / depth,   sigma_s = transmission_scatter / depth
 *
 *  A depth of zero leaves no medium: the colour then tints the interface instead. */
static const float kMinTransmissionColor = 1e-4;

void GetOpenPbrMedium( float3 color, float depth, float3 scatter, out float3 absorption, out float3 scattering ) {
    absorption = float3( 0.0 );
    scattering = float3( 0.0 );

    if ( depth > 0.0 ) {
        absorption = -log( max( color, kMinTransmissionColor ) ) / depth;
        scattering = scatter / depth;
    }
}

void GetOpenPbrMedium( OpenPbrPoint p, out float3 absorption, out float3 scattering ) {
    GetOpenPbrMedium( p.mTransmissionColor, p.mTransmissionDepth, p.mTransmissionScatter, absorption, scattering );
}

// The medium of a record's volume section, for transport that has no surface point ( the media a
// ray is inside of ): textures do not reach it.
void GetOpenPbrMedium( MaterialVolume volume, out float3 absorption, out float3 scattering ) {
    GetOpenPbrMedium( volume.mTransmissionColorWeight.rgb, volume.mTransmission.x, volume.mTransmissionScatter.rgb, absorption, scattering );
}

/** OpenPBR's default parameters ( the specification's defaults ), for surfaces that set only a few:
 *  terrain, hair guides. */
OpenPbrPoint MakeOpenPbrDefaults() {
    OpenPbrPoint p = ( OpenPbrPoint )0;
    p.mBaseWeight = 1.0;
    p.mBaseColor = float3( 0.8 );
    p.mSpecularWeight = 1.0;
    p.mSpecularColor = float3( 1.0 );
    p.mSpecularRoughness = 0.3;
    p.mSpecularIor = 1.5;
    p.mTransmissionColor = float3( 1.0 );
    p.mAbbeNumber = 20.0;
    p.mSubsurfaceColor = float3( 0.8 );
    p.mSubsurfaceRadius = float3( 1.0 );
    p.mCoatColor = float3( 1.0 );
    p.mCoatIor = 1.6;
    p.mCoatDarkening = 1.0;
    p.mFuzzColor = float3( 1.0 );
    p.mFuzzRoughness = 0.5;
    p.mThinFilmThickness = 0.5;
    p.mThinFilmIor = 1.4;
    p.mOpacity = 1.0;
    return p;
}
