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
#include <Material/VideoMaterial.hh>

#include <Renderer/Rhi/Descriptor.hh>

namespace mikoto::renderer {

    inline constexpr core::i32 kInvalidTextureID{ -1 };

    /**
     * MeshMaterialInfo::mTextures: a descriptor index in the low bits, above it the size a texture that
     * just grew may show, as the power of two in sixteenths; zero shows all of it ( MaterialParameters.slang ).
     */
    inline constexpr core::u32 kMaterialTextureFadeShift{ 20 };
    inline constexpr core::f32 kMaterialTextureFadeSteps{ 16.0f };

    // MeshMaterialInfo::mFlags.y, mirrored by MaterialParameters.slang.
    inline constexpr core::u32 kMaterialDoubleSidedBit{ 1u << 0 };
    inline constexpr core::u32 kMaterialAreaEmitterBit{ 1u << 1 };
    inline constexpr core::u32 kMaterialTwoSidedEmissionBit{ 1u << 2 };
    inline constexpr core::u32 kMaterialPureEmitterBit{ 1u << 3 };
    inline constexpr core::u32 kMaterialBloomBit{ 1u << 4 };
    inline constexpr core::u32 kMaterialAfterDepthOfFieldBit{ 1u << 5 };
    /** The map of metalness and roughness has two channels: roughness is in red, metalness in green. */
    inline constexpr core::u32 kMaterialRoughnessInRedBit{ 1u << 6 };
    /** The map of specular_weight has no alpha: it is in red. */
    inline constexpr core::u32 kMaterialSpecularInRedBit{ 1u << 7 };
    /** Emission is a part of the picture's white ( SurfaceMaterial::SetEmissionFollowsExposure ). */
    inline constexpr core::u32 kMaterialEmissionFollowsExposureBit{ 1u << 14 };
    /** Its textures are read at the middle of a texel ( SurfaceMaterial::SetHardPixels ). */
    inline constexpr core::u32 kMaterialHardPixelsBit{ 1u << 15 };
    /**
     * The decal channels the material refuses ( material::kDecalChannelsAll minus the ones it takes ),
     * so the default, every channel taken, packs as zero.
     */
    inline constexpr core::u32 kMaterialDecalRefusedShift{ 8 };

    // MeshMaterialInfo::mFeatures: the cold sections a record fills, mirrored by MaterialFeature*
    // in MaterialParameters.slang. Shaders load a section only when its feature can contribute;
    // FinishMaterialInfo derives the bits.
    inline constexpr core::u32 kMaterialFeatureLayers{ 1u << 0 };   // coat, fuzz, thin film, anisotropy
    inline constexpr core::u32 kMaterialFeatureVolume{ 1u << 1 };   // transmission, subsurface, measured metal
    inline constexpr core::u32 kMaterialFeatureRaster{ 1u << 2 };   // toon and cell looks, screen-space subsurface
    inline constexpr core::u32 kMaterialFeatureCheckerboard{ 1u << 3 };
    inline constexpr core::u32 kMaterialFeatureTextureTransforms{ 1u << 4 };
    inline constexpr core::u32 kMaterialFeatureColorGradient{ 1u << 5 };
    inline constexpr core::u32 kMaterialFeatureGraph{ 1u << 6 };
    inline constexpr core::u32 kMaterialFeatureVideo{ 1u << 7 };
    inline constexpr core::u32 kMaterialFeatureAnime{ 1u << 8 };

    /** MeshMaterialInfo::mVideoDisplay[0] ( Video_Helpers.slang ): enabled, then the grid's look. */
    inline constexpr core::u32 kVideoDisplayEnabledBit{ 1u << 0 };
    inline constexpr core::u32 kVideoDisplayLookShift{ 1 };
    inline constexpr core::u32 kVideoDisplayLookLcd{ 1 };
    inline constexpr core::u32 kVideoDisplayLookLed{ 2 };

    /**
     * One OpenPBR material record for every renderer. Raster passes and the path tracer read the
     * same layout ( PackedMaterial in MaterialParameters.slang ); each fills the texture indices from
     * its own descriptor table, and the raster path may apply preview-only adjustments on top
     * ( GeometryModule::ResolveMaterials ).
     *
     * The record is a hot block every shaded pixel loads ( MaterialParameters ), then cold sections
     * a shader loads only where their feature is used: layers, volume, raster looks, the anime look,
     * surface detail, texture transforms, colour gradient and graph. Each block is a multiple of 16 bytes, so the
     * shader's section offsets add up exactly. Field names follow OpenPBR's parameters.
     */
    struct alignas( 16 ) MeshMaterialInfo {
    public:
        // Hot block ( MaterialParameters )
        core::float4 mBaseColorWeight{ 0.8f, 0.8f, 0.8f, 1.0f };   /**< base_color, base_weight */
        core::float4 mSpecularColorWeight{ 1.0f };                  /**< specular_color, specular_weight */
        core::float4 mEmission{ 0.0f, 0.0f, 0.0f, 1.0f };           /**< emission radiance in shader units, geometry_opacity */
        core::float4 mUvTransform{ 1.0f, 1.0f, 0.0f, 0.0f };
        core::float4 mSurface{ 0.0f, 0.3f, 1.5f, 0.0f };            /**< base_metalness, specular_roughness, specular_ior, base_diffuse_roughness */
        glm::uvec4 mFlags{}; /**< material::SurfaceModel, kMaterial*Bit flags, BSSRDF byte offset, material::kOpenPbrFeature* bits */

        core::u64 mRecordAddress{}; /**< Written by the shader's LoadMaterial; stored as 0. */

        core::f32 mAlphaCutoff{ 0.5f };
        core::u32 mAlphaMode{}; /**< material::AlphaMode */
        core::f32 mNormalScale{ 1.0f };
        core::f32 mOcclusionStrength{ 1.0f };
        core::u32 mUvSets{}; /**< Bit per material::MapType: set when the map reads UV set 1. */

        /** The descriptor index of each material::MapType with its fade ( kMaterialTextureFadeShift ), or kInvalidTextureID. */
        eastl::array<core::i32, material::kMapTypeCount> mTextures{ MakeInvalidTextures() };

        core::u32 mFeatures{};    /**< kMaterialFeature* bits */
        core::u32 mGraphOutputs{};// mGraph.mConnectedMask, readable without the graph section
        /**
         * A video screen's display structure ( ApplyVideoMaterial ): flags and look, the frame's
         * size in texels ( half2 ), the grid's strength and the viewing-angle falloff ( half2 ).
         */
        core::u32 mVideoDisplay[3]{};
        core::u32 mLinearMaps{}; /**< Bit per material::MapType: set when the map already reads as linear light. */
        /** For the Texture streaming view: 0 without streamed textures, else one more than the levels one of them misses. */
        core::u32 mMissingLevels{};
        core::f32 mPorosity{ material::kAutomaticPorosity }; /**< below 0 the weather leaves the surface alone */
        core::u32 mPadding[2]{};

        // Layers ( MaterialLayers )
        core::float4 mCoatColorWeight{ 1.0f, 1.0f, 1.0f, 0.0f };   /**< coat_color, coat_weight */
        core::float4 mCoat{ 0.0f, 1.6f, 1.0f, 1.0f };              /**< coat_roughness, coat_ior, coat_darkening, coat normal scale */
        core::float4 mFuzzColorWeight{ 1.0f, 1.0f, 1.0f, 0.0f };   /**< fuzz_color, fuzz_weight */
        core::float4 mFuzzFilm{ 0.5f, 0.0f, 0.5f, 1.4f };          /**< fuzz_roughness, thin_film_weight, thin_film_thickness ( µm ), thin_film_ior */
        core::float4 mAnisotropy{}; /**< specular_roughness_anisotropy, its rotation ( turns ), coat_roughness_anisotropy, its rotation */

        /**
         * Volume ( MaterialVolume ). A hair record ( model kHairMaterialModel, HairTypes.hh ) keeps the
         * fibre's traced optics in mTransmission and its absorption in mTransmissionScatter.
         */
        core::float4 mTransmissionColorWeight{ 1.0f, 1.0f, 1.0f, 0.0f }; /**< transmission_color, transmission_weight */
        core::float4 mTransmission{ 0.0f, 0.0f, 0.0f, 20.0f };          /**< transmission_depth, scatter_anisotropy, dispersion_scale, dispersion_abbe_number */
        core::float4 mTransmissionScatter{};                            /**< transmission_scatter, geometry_thin_walled */

        // Subsurface.
        core::float4 mSubsurfaceColorWeight{ 0.8f, 0.8f, 0.8f, 0.0f };   /**< subsurface_color, subsurface_weight */
        core::float4 mSubsurfaceRadius{ 1.0f, 0.5f, 0.25f, 0.0f };      /**< subsurface_radius × radius_scale per channel, scatter_anisotropy */

        // Measured metals.
        core::float4 mConductorEta{}; /**< Measured metal ( material::MeasuredConductor ): eta, enabled in W */
        core::float4 mConductorK{};

        // Raster looks ( MaterialRaster )
        core::float4 mStylized{ 0.5f, 0.05f, 4.0f, 2.0f }; /**< toon threshold, toon softness, cell bands, contour width in pixels */
        core::float4 mContourColor{ 0.015f, 0.015f, 0.015f, 0.0f };
        core::float4 mScreenSubsurface{}; /**< strength, light through thin parts, thickness in metres ( material::SubsurfaceSettings ) */

        // The anime look ( MaterialAnime, from material::AnimeSettings )
        /** The shadow tints; W: the edge, its softness, the highlight, its size. */
        eastl::array<core::float4, material::kAnimeShadowTints> mAnimeTints{};
        core::float4 mAnimeLight{};   /**< own light, brightness, edge light, material::AnimePart */
        core::float4 mAnimeSkin{};    /**< the tint of skin, whether skin is told by its color */
        core::float4 mAnimeOutline{}; /**< its color or how bright it is against the texture, width in pixels */
        core::float4 mAnimeExtra{};   /**< whether the outline has a color, strength through hair, lens depth, lens strength */

        /** Surface detail ( MaterialSurfaceDetail ): height mapping and procedural tint. */
        core::float4 mHeightMapping{};
        core::float4 mCheckerboardColorA{}; /**< RGB tint, CheckerboardSettings::GetKind in W. */
        core::float4 mCheckerboardColorB{}; /**< RGB tint, world-space cell size in W. */
        core::float4 mCheckerboardOffset{}; /**< W: width of grid lines, 0 for a checkerboard. */

        // KHR_texture_transform: two affine UV rows per MapType.
        eastl::array<core::float4, material::kMapTypeCount * 2> mTextureTransforms{};
        material::ColorGradientSettings mColorGradient{};
        material::MaterialGraphBinding mGraph{};

    private:
        // [Internal usage]
        MKT_NODISCARD static constexpr auto MakeInvalidTextures() -> eastl::array<core::i32, material::kMapTypeCount> {
            eastl::array<core::i32, material::kMapTypeCount> textures{};

            for ( auto &texture: textures ) {
                texture = kInvalidTextureID;
            }

            return textures;
        }
    };

    /**
     * Packs every texture-independent field of a surface material: OpenPBR's parameters, UV
     * sets and transforms, the raster looks and the path-traced optics. Texture indices are left
     * invalid; fill them with PackMaterialTextures.
     */
    MKT_NODISCARD auto PackMaterialInfo( const material::SurfaceMaterial &source ) -> MeshMaterialInfo;

    /**
     * Derives the hot block's summary of the cold sections, mFeatures and mGraphOutputs.
     * Call after the last change to a record ( textures, graph, preview adjustments ), right
     * before it is uploaded.
     */
    auto FinishMaterialInfo( MeshMaterialInfo &info ) -> void;

    /** Whether a texture's colors come out of the sampler as linear light: sRGB formats and HDR. */
    MKT_NODISCARD auto IsLinearLight( const rhi::TextureHandle &texture ) -> bool;

    /** Which of the material's textures have their values in other channels than MapType says; kMaterial*InRedBit. */
    MKT_NODISCARD auto GetTextureChannelBits( const material::SurfaceMaterial &source ) -> core::u32;

    /** The texture index of a map in a packed record. */
    MKT_NODISCARD inline auto GetMaterialTexture( MeshMaterialInfo &info, const material::MapType type ) -> core::i32 & {
        return info.mTextures[static_cast<core::usize>( type )];
    }

    MKT_NODISCARD inline auto GetMaterialTexture( const MeshMaterialInfo &info, const material::MapType type ) -> core::i32 {
        return info.mTextures[static_cast<core::usize>( type )];
    }

    /**
     * Lets textures that just grew show their new levels little by little ( SurfaceMaterial::GetTextureFadeSize ),
     * and notes what they miss.
     */
    auto ApplyTextureStreaming( const material::SurfaceMaterial &source, MeshMaterialInfo &info ) -> void;

    /** What a screen's video puts on its packed surface material ( material::VideoMaterialDescription ). */
    struct VideoMaterialPacking {
        material::VideoMaterialDescription mMaterial{};
        /** The composed frame, or kInvalidTextureID before the first frame. */
        core::i32 mTexture{ kInvalidTextureID };
        /** The frame's size in texels; they span the screen's UV 0..1. */
        core::uint2 mSize{};
        /** 0 shows the off state, 1 the picture ( VideoScreen::GetFade ). */
        core::f32 mFade{ 1.0f };
    };

    /**
     * Puts a video on a packed surface material: the frame into the emission and/or base
     * colour map, brightness from nits, the off state, and the display structure the shaders add
     * ( Video_Helpers.slang ). Call after PackMaterialTextures, before FinishMaterialInfo.
     */
    auto ApplyVideoMaterial( MeshMaterialInfo &info, const VideoMaterialPacking &video ) -> void;

    /**
     * Calls visit( MapType, i32 &index ) for every texture index of a material, the single
     * list of descriptor-bearing fields shared by packing and remapping.
     */
    template<typename Visit>
    auto VisitMaterialTextures( MeshMaterialInfo &info, Visit &&visit ) -> void {
        for ( core::usize index{}; index < material::kMapTypeCount; ++index ) {
            visit( static_cast<material::MapType>( index ), info.mTextures[index] );
        }
    }

    /**
     * Fills the texture indices of a packed material.
     * @param resolve Called with each MapType the material uses; returns the renderer's
     * descriptor index for it, or kInvalidTextureID to leave that map unbound.
     */
    template<typename Resolve>
    auto PackMaterialTextures( const material::SurfaceMaterial &source, MeshMaterialInfo &info, Resolve &&resolve ) -> void {
        info.mLinearMaps = 0;
        info.mFlags.y = ( info.mFlags.y & ~( kMaterialRoughnessInRedBit | kMaterialSpecularInRedBit ) ) | GetTextureChannelBits( source );

        VisitMaterialTextures( info, [&]( material::MapType type, core::i32 &index ) {
            index = source.IsTextureUsed( type ) ? resolve( type ) : kInvalidTextureID;

            if ( index != kInvalidTextureID && IsLinearLight( source.GetTexture( type ) ) ) {
                info.mLinearMaps |= 1u << static_cast<core::u32>( type );
            }
        } );
    }
}

#endif// MIKOTO_RENDERER_CORE_MESH_MATERIAL_INFO_HH
