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

#ifndef MIKOTO_RENDERER_CORE_MESH_MATERIAL_INFO_HH
#define MIKOTO_RENDERER_CORE_MESH_MATERIAL_INFO_HH

#include <EASTL/array.h>

#include <glm/glm.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Material/SurfaceMaterial.hh>

#include <MediaPlayer/Video/VideoMaterial.hh>

#include <Renderer/Rhi/Descriptor.hh>

namespace mikoto::renderer {

    inline constexpr core::i32 kInvalidTextureID{ -1 };

    // MeshMaterialInfo::mOpticalProperties.w, mirrored by MaterialParameters.slang.
    inline constexpr core::u32 kMaterialDoubleSidedBit{ 1u << 0 };
    inline constexpr core::u32 kMaterialAreaEmitterBit{ 1u << 1 };
    inline constexpr core::u32 kMaterialTwoSidedEmissionBit{ 1u << 2 };
    inline constexpr core::u32 kMaterialPureEmitterBit{ 1u << 3 };
    // The decal channels the material refuses ( material::kDecalChannelsAll minus the ones it takes ),
    // so the default, every channel taken, packs as zero.
    inline constexpr core::u32 kMaterialDecalRefusedShift{ 8 };

    // MeshMaterialInfo::mFeatures: the optional sections a record fills, mirrored by
    // MaterialFeature* in MaterialParameters.slang. Shaders load a section only when its
    // feature can contribute; FinishMaterialInfo derives the bits.
    inline constexpr core::u32 kMaterialFeatureSheen{ 1u << 0 };
    inline constexpr core::u32 kMaterialFeatureSpecular{ 1u << 1 };
    inline constexpr core::u32 kMaterialFeatureIridescence{ 1u << 2 };
    inline constexpr core::u32 kMaterialFeatureLobes{ 1u << 3 };
    inline constexpr core::u32 kMaterialFeatureCheckerboard{ 1u << 4 };
    inline constexpr core::u32 kMaterialFeatureTextureTransforms{ 1u << 5 };
    inline constexpr core::u32 kMaterialFeatureColorGradient{ 1u << 6 };
    inline constexpr core::u32 kMaterialFeatureGraph{ 1u << 7 };
    inline constexpr core::u32 kMaterialFeatureVideo{ 1u << 8 };

    // MeshMaterialInfo::mVideoDisplay[0] ( Video_Helpers.slang ): enabled, then the grid's look.
    inline constexpr core::u32 kVideoDisplayEnabledBit{ 1u << 0 };
    inline constexpr core::u32 kVideoDisplayLookShift{ 1 };
    inline constexpr core::u32 kVideoDisplayLookLcd{ 1 };
    inline constexpr core::u32 kVideoDisplayLookLed{ 2 };

    // One material record for every renderer. Raster passes and the path tracer read
    // the same layout (PackedMaterial in MaterialParameters.slang); each fills the
    // texture indices from its own descriptor table, and the raster path may apply
    // preview-only adjustments on top (see GeometryModule::ResolveMaterials).
    //
    // The record is a hot block every shaded pixel loads ( MaterialParameters ), then cold
    // sections a shader loads only where their feature is used: lobes, sheen, specular,
    // iridescence, volume, surface detail, texture transforms, colour gradient and graph.
    // Each block is a multiple of 16 bytes, so the shader's section offsets add up exactly.
    struct alignas( 16 ) MeshMaterialInfo {
        // Hot block ( MaterialParameters )
        core::float4 mBaseColorFactor{};
        core::float4 mEmissiveFactor{};
        core::float4 mDiffuseFactor{};
        core::float4 mSpecularFactor{};// RGB specular factor, W glossiness factor.
        // xyz: screen-space scatter scale, weight, shading model; w: cell bands.
        core::float4 mSubsurface{};
        core::float4 mSurfaceShading{};
        core::float4 mUvTransform{ 1, 1, 0, 0 };
        glm::uvec4 mOpticalProperties{};// Shading model, thin wall, BSSRDF byte offset, kMaterial*Bit flags.

        core::u64 mRecordAddress{};// Written by the shader's LoadMaterial; stored as 0.

        core::f32 mMetallicFactor{};
        core::f32 mRoughnessFactor{};
        core::f32 mAlphaMask{};
        core::f32 mAlphaMaskCutoff{};
        core::f32 mEmissiveStrength{};
        core::f32 mNormalScale{ 1.0f };

        core::i32 mWorkflow{};
        core::i32 mIsBloomy{ MKT_SHADER_FALSE };

        core::i32 mBaseColorTextureSet{};
        core::i32 mMetallicRoughnessTextureSet{};
        core::i32 mSpecularGlossinessSet{};
        core::i32 mNormalTextureSet{};
        core::i32 mOcclusionTextureSet{};
        core::i32 mEmissiveTextureSet{};

        // Texture indices
        core::i32 mAlbedoIndex{ kInvalidTextureID };
        core::i32 mDiffuseIndex{ kInvalidTextureID };
        core::i32 mNormalIndex{ kInvalidTextureID };
        core::i32 mMetallicIndex{ kInvalidTextureID };
        core::i32 mRoughnessIndex{ kInvalidTextureID };
        core::i32 mAoIndex{ kInvalidTextureID };
        core::i32 mEmissiveIndex{ kInvalidTextureID };
        core::i32 mMetallicRoughnessIndex{ kInvalidTextureID };
        core::i32 mSpecularGlossinessIndex{ kInvalidTextureID };
        core::i32 mHeightIndex{ kInvalidTextureID };
        core::u32 mHeightUVSet{};

        core::u32 mFeatures{};    // kMaterialFeature* bits
        core::u32 mGraphOutputs{};// mGraph.mConnectedMask, readable without the graph section
        // A video screen's display structure ( ApplyVideoMaterial ): flags and look, the frame's
        // size in texels ( half2 ), the grid's strength and the viewing-angle falloff ( half2 ).
        core::u32 mVideoDisplay[3]{};

        // Lobes ( MaterialLobes ). OpenPBR lobes ( material::LobeSettings ): EON diffuse roughness,
        // specular anisotropy and its rotation in turns, coat darkening; then the clear coat's
        // transmittance tint and IOR, and its normal map.
        core::float4 mLobeShading{};
        core::float4 mCoatTint{ 1.0f, 1.0f, 1.0f, 1.5f };
        core::i32 mClearCoatNormalIndex{ kInvalidTextureID };
        core::i32 mClearCoatNormalTextureSet{};
        core::f32 mClearCoatNormalScale{ 1.0f };
        core::f32 mLobesPadding{};

        // Sheen ( MaterialSheen ). KHR_materials_sheen: RGB factor/roughness; texture IDs/UV sets;
        // visibility and lookup.
        core::float4 mSheenColorRoughness{};
        glm::ivec4 mSheenTextureInfo{ kInvalidTextureID, kInvalidTextureID, 0, 0 };
        glm::uvec4 mSheenOptions{};

        // Specular ( MaterialSpecular ). KHR_materials_specular: linear RGB/strength; texture
        // indices/UVs; enabled.
        core::float4 mSpecularColorStrength{ 1.0f };
        glm::ivec4 mSpecularTextureInfo{ kInvalidTextureID, kInvalidTextureID, 0, 0 };
        glm::uvec4 mSpecularOptions{};

        // Iridescence ( MaterialIridescence ). KHR_materials_iridescence: factor, IOR, thickness
        // endpoints (nm).
        core::float4 mIridescence{ 0.0f, 1.3f, 100.0f, 400.0f };
        glm::ivec4 mIridescenceTextureInfo{ kInvalidTextureID, kInvalidTextureID, 0, 0 };

        // Volume ( MaterialVolume ): the raster subsurface lanes, then the physical optics for
        // path tracing ( raster shading uses the preview lanes ).
        //   dielectric:  sigma_a = -ln( attenuation colour ) / attenuation distance, sigma_s
        //   subsurface:  sigma_a, sigma_s converted from per-millimetre to world units
        //   conductor:   complex IOR, eta in mAbsorption.xyz and k in mScattering.xyz
        core::float4 mSubsurfaceColorOpacity{ 1.0f, 1.0f, 1.0f, 0.0f };
        core::float4 mSubsurfaceTransmission{};// Precomputed profile attenuation RGB.
        core::float4 mOptical{};   // IOR, transmission, artist thickness, dispersion ( 20 / Abbe number ).
        core::float4 mAbsorption{};// Inverse world units (or eta); W: phase anisotropy.
        core::float4 mScattering{};// Inverse world units (or k).

        // Surface detail ( MaterialSurfaceDetail ): height mapping and procedural tint.
        core::float4 mHeightMapping{};
        core::float4 mCheckerboardColorA{};// RGB tint, enabled in W.
        core::float4 mCheckerboardColorB{};// RGB tint, world-space cell size in W.
        core::float4 mCheckerboardOffset{};

        // KHR_texture_transform: two affine UV rows per MapType.
        eastl::array<core::float4, static_cast<core::usize>( material::MapType::eCount ) * 2> mTextureTransforms{};
        material::ColorGradientSettings mColorGradient{};
        material::MaterialGraphBinding mGraph{};
    };

    /**
     * @brief Packs every texture-independent field of a surface material: factors, UV
     * sets and transforms, model-specific raster lanes and the path-traced optics.
     * Texture indices are left invalid; fill them with PackMaterialTextures.
     */
    MKT_NODISCARD auto PackMaterialInfo( const material::SurfaceMaterial &source ) -> MeshMaterialInfo;

    /**
     * @brief Derives the hot block's summary of the cold sections, mFeatures and
     * mGraphOutputs. Call after the last change to a record ( textures, graph, preview
     * adjustments ), right before it is uploaded.
     */
    auto FinishMaterialInfo( MeshMaterialInfo &info ) -> void;

    /** What a screen's video puts on its packed surface material ( mediaplayer::VideoMaterialDescription ). */
    struct VideoMaterialPacking {
        mediaplayer::VideoMaterialDescription mMaterial{};
        /** The composed frame, or kInvalidTextureID before the first frame. */
        core::i32 mTexture{ kInvalidTextureID };
        /** The frame's size in texels; they span the screen's UV 0..1. */
        core::uint2 mSize{};
        /** 0 shows the off state, 1 the picture ( VideoComponent::GetFade ). */
        core::f32 mFade{ 1.0f };
    };

    /**
     * @brief Puts a video on a packed surface material: the frame into the emissive and/or base
     * colour map, brightness from nits, the off state, and the display structure the shaders add
     * ( Video_Helpers.slang ). Call after PackMaterialTextures, before FinishMaterialInfo.
     */
    auto ApplyVideoMaterial( MeshMaterialInfo &info, const VideoMaterialPacking &video ) -> void;

    /**
     * @brief Calls visit( MapType, i32 &index ) for every texture index of a material,
     * the single list of descriptor-bearing fields shared by packing and remapping.
     */
    template<typename Visit>
    auto VisitMaterialTextures( MeshMaterialInfo &info, Visit &&visit ) -> void {
        visit( material::MapType::eBaseColor, info.mAlbedoIndex );
        visit( material::MapType::eDiffuse, info.mDiffuseIndex );
        visit( material::MapType::eNormal, info.mNormalIndex );
        visit( material::MapType::eEmissive, info.mEmissiveIndex );
        visit( material::MapType::eAmbientOcclusion, info.mAoIndex );
        visit( material::MapType::eMetallic, info.mMetallicIndex );
        visit( material::MapType::eRoughness, info.mRoughnessIndex );
        visit( material::MapType::eMetallicRoughness, info.mMetallicRoughnessIndex );
        visit( material::MapType::eSpecularGlossiness, info.mSpecularGlossinessIndex );
        visit( material::MapType::eClearCoatNormal, info.mClearCoatNormalIndex );
        visit( material::MapType::eHeight, info.mHeightIndex );

        visit( material::MapType::eIridescence, info.mIridescenceTextureInfo.x );
        visit( material::MapType::eIridescenceThickness, info.mIridescenceTextureInfo.y );
        visit( material::MapType::eSheenColor, info.mSheenTextureInfo.x );
        visit( material::MapType::eSheenRoughness, info.mSheenTextureInfo.y );
        visit( material::MapType::eSpecularStrength, info.mSpecularTextureInfo.x );
        visit( material::MapType::eSpecularColor, info.mSpecularTextureInfo.y );
    }

    /**
     * @brief Fills the texture indices of a packed material.
     * @param resolve Called with each MapType the material uses; returns the renderer's
     * descriptor index for it, or kInvalidTextureID to leave that map unbound.
     */
    template<typename Resolve>
    auto PackMaterialTextures( const material::SurfaceMaterial &source, MeshMaterialInfo &info, Resolve &&resolve ) -> void {
        VisitMaterialTextures( info, [&]( material::MapType type, core::i32 &index ) {
            index = source.IsTextureUsed( type ) ? resolve( type ) : kInvalidTextureID;
        } );
    }
}

#endif// MIKOTO_RENDERER_CORE_MESH_MATERIAL_INFO_HH
