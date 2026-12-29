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

#ifndef MIKOTO_MATERIAL_OPEN_PBR_HH
#define MIKOTO_MATERIAL_OPEN_PBR_HH

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

namespace mikoto::material {

    /**
     * OpenPBR Surface 1.1's parameters, grouped and named as the specification's parameter
     * reference, with its defaults. The one surface model both renderers evaluate.
     * Colours are linear in the working space; lengths are in scene units except the thin
     * film's thickness, in micrometres. Roughnesses are perceptual: the GGX alpha is roughness².
     * https://academysoftwarefoundation.github.io/OpenPBR/
     */
    struct OpenPbrParameters {
        /** The base: a mix of metal and dielectric ( glossy-diffuse, transmissive or subsurface ). */
        struct Base {
            core::f32 mWeight{ 1.0f };
            core::float3 mColor{ 0.8f };
            core::f32 mDiffuseRoughness{}; /**< EON diffuse; zero is Lambert */
            core::f32 mMetalness{};

            MKT_NODISCARD auto operator==( const Base & ) const -> bool = default;
        };

        /** The specular interface over the base. */
        struct Specular {
            core::f32 mWeight{ 1.0f }; /**< scales F0; above one it raises the effective IOR */
            core::float3 mColor{ 1.0f }; /**< dielectric tint; a metal's edge tint ( F82 ) */
            core::f32 mRoughness{ 0.3f };
            core::f32 mRoughnessAnisotropy{};
            core::f32 mAnisotropyRotation{}; /**< turns about the normal; Mikoto's extension ( Eclair's in Adobe's library ) */
            core::f32 mIor{ 1.5f };

            MKT_NODISCARD auto operator==( const Specular & ) const -> bool = default;
        };

        /** The dielectric base's transmission and the homogeneous volume behind it. */
        struct Transmission {
            core::f32 mWeight{};

            core::float3 mColor{ 1.0f }; /**< colour reached at mDepth inside; white at depth zero tints the interface */
            core::f32 mDepth{};

            // Scattering inside the volume.
            core::float3 mScatter{};
            core::f32 mScatterAnisotropy{};

            core::f32 mDispersionScale{};
            core::f32 mDispersionAbbeNumber{ 20.0f };

            MKT_NODISCARD auto operator==( const Transmission & ) const -> bool = default;
        };

        /** The dielectric base's subsurface scattering. */
        struct Subsurface {
            core::f32 mWeight{};
            core::float3 mColor{ 0.8f };
            core::f32 mRadius{ 1.0f };
            core::float3 mRadiusScale{ 1.0f, 0.5f, 0.25f };
            core::f32 mScatterAnisotropy{};

            /** Mikoto's addition: the base color texture tints mColor too, as skin needs, whose textures hold the color under it. */
            bool mIsTextured{ true };

            MKT_NODISCARD auto operator==( const Subsurface & ) const -> bool = default;
        };

        /** An absorbing dielectric slab over the base. */
        struct Coat {
            core::f32 mWeight{};
            core::float3 mColor{ 1.0f };

            core::f32 mRoughness{};
            core::f32 mRoughnessAnisotropy{};
            core::f32 mAnisotropyRotation{}; /**< turns about the normal */

            core::f32 mIor{ 1.6f };
            core::f32 mDarkening{ 1.0f };

            MKT_NODISCARD auto operator==( const Coat & ) const -> bool = default;
        };

        /** Micro-fibres over everything: Zeltner's LTC sheen. */
        struct Fuzz {
            core::f32 mWeight{};
            core::float3 mColor{ 1.0f };
            core::f32 mRoughness{ 0.5f };

            MKT_NODISCARD auto operator==( const Fuzz & ) const -> bool = default;
        };

        /** Thin-film interference on the base's interface. */
        struct ThinFilm {
            core::f32 mWeight{};
            core::f32 mThickness{ 0.5f }; /**< micrometres */
            core::f32 mIor{ 1.4f };

            MKT_NODISCARD auto operator==( const ThinFilm & ) const -> bool = default;
        };

        /** Light leaving the base, under the coat and fuzz. */
        struct Emission {
            core::f32 mLuminance{}; /**< nits */
            core::float3 mColor{ 1.0f };

            MKT_NODISCARD auto operator==( const Emission & ) const -> bool = default;
        };

        /** What isn't a lobe: opacity, and whether the surface is a thin sheet. */
        struct Geometry {
            core::f32 mOpacity{ 1.0f };
            bool mThinWalled{};

            MKT_NODISCARD auto operator==( const Geometry & ) const -> bool = default;
        };

        // The base of the surface.
        Base mBase{};
        Specular mSpecular{};
        Transmission mTransmission{};
        Subsurface mSubsurface{};

        // Layers over it.
        Coat mCoat{};
        Fuzz mFuzz{};
        ThinFilm mThinFilm{};

        Emission mEmission{};
        Geometry mGeometry{};

        MKT_NODISCARD auto operator==( const OpenPbrParameters & ) const -> bool = default;
    };

    /**
     * The layers a material needs, so a shader skips the rest: the path tracer's specialization
     * ( MKT_PATH_FEATURES ) and the record's optional sections both read these bits.
     */
    inline constexpr core::u32 kOpenPbrFeatureMetal{ 1u << 0 };
    inline constexpr core::u32 kOpenPbrFeatureTransmission{ 1u << 1 };
    inline constexpr core::u32 kOpenPbrFeatureSubsurface{ 1u << 2 };
    inline constexpr core::u32 kOpenPbrFeatureCoat{ 1u << 3 };
    inline constexpr core::u32 kOpenPbrFeatureFuzz{ 1u << 4 };
    inline constexpr core::u32 kOpenPbrFeatureThinFilm{ 1u << 5 };
    inline constexpr core::u32 kOpenPbrFeatureEmission{ 1u << 6 };
    inline constexpr core::u32 kOpenPbrFeatureAnisotropy{ 1u << 7 };
    inline constexpr core::u32 kOpenPbrFeatureDispersion{ 1u << 8 };
    inline constexpr core::u32 kOpenPbrFeatureThinWalled{ 1u << 9 };
    inline constexpr core::u32 kOpenPbrFeatureCutout{ 1u << 10 };// opacity below one
    inline constexpr core::u32 kOpenPbrFeatureTexturedSubsurface{ 1u << 11 };// Subsurface::mIsTextured
    inline constexpr core::u32 kOpenPbrFeatureTintedTransmission{ 1u << 12 };// SurfaceMaterial::SetTransmissionTinted

    /**
     * The layers @p parameters can show: a layer counts once its weight is above zero, or
     * @p texturedWeights says a texture or the graph may raise it.
     * @param texturedWeights kOpenPbrFeature* bits whose weights are driven per pixel.
     */
    MKT_NODISCARD auto GetOpenPbrFeatures( const OpenPbrParameters &parameters, core::u32 texturedWeights = 0 ) -> core::u32;

    /** Keeps every parameter inside the range the specification gives it. */
    MKT_NODISCARD auto SanitizeOpenPbr( OpenPbrParameters parameters ) -> OpenPbrParameters;

    /** The parameters as the material file's OpenPBR map ( groups and names as the specification ). */
    MKT_NODISCARD auto SerializeOpenPbr( const OpenPbrParameters &parameters ) -> yaml::Node;

    /** Reads the material file's OpenPBR map; a missing group or value keeps the specification's default. */
    MKT_NODISCARD auto DeserializeOpenPbr( const yaml::Node &node ) -> OpenPbrParameters;

    /**
     * A glTF 2.0 material's factors and the KHR extensions OpenPBR can express, as a glTF importer
     * reads them. Extension blocks a file doesn't use keep their glTF defaults.
     */
    struct GltfPbrInputs {
        core::float4 mBaseColor{ 1.0f };
        core::f32 mMetallic{ 1.0f };
        core::f32 mRoughness{ 1.0f };
        core::float3 mEmissive{};
        core::f32 mEmissiveStrength{ 1.0f }; /**< KHR_materials_emissive_strength */
        core::f32 mIor{ 1.5f };              /**< KHR_materials_ior */

        // KHR_materials_specular
        core::f32 mSpecular{ 1.0f };
        core::float3 mSpecularColor{ 1.0f };

        // KHR_materials_clearcoat
        core::f32 mClearcoat{};
        core::f32 mClearcoatRoughness{};

        // KHR_materials_sheen
        core::float3 mSheenColor{};
        core::f32 mSheenRoughness{};

        // KHR_materials_transmission and KHR_materials_volume
        core::f32 mTransmission{};
        bool mHasVolume{};
        core::f32 mThickness{};
        core::float3 mAttenuationColor{ 1.0f };
        core::f32 mAttenuationDistance{}; /**< zero: infinite, glTF's default */

        // KHR_materials_diffuse_transmission
        core::f32 mDiffuseTransmission{};
        core::float3 mDiffuseTransmissionColor{ 1.0f };

        // KHR_materials_iridescence; thicknesses in nanometres
        core::f32 mIridescence{};
        core::f32 mIridescenceIor{ 1.3f };
        core::f32 mIridescenceThicknessMinimum{ 100.0f };
        core::f32 mIridescenceThicknessMaximum{ 400.0f };

        // KHR_materials_anisotropy; rotation in radians
        core::f32 mAnisotropyStrength{};
        core::f32 mAnisotropyRotation{};

        /** KHR_materials_dispersion: 20 / Abbe number */
        core::f32 mDispersion{};
    };

    /**
     * Maps a glTF material onto OpenPBR, following the table in the material plan:
     * the Khronos glTF → OpenPBR correspondence, approximate only for KHR_materials_specular's
     * colour, sheen ( Charlie ) and anisotropy.
     * @param emissionNitsPerUnit Nits of one glTF emissive unit at strength one.
     */
    MKT_NODISCARD auto MapGltfToOpenPbr( const GltfPbrInputs &gltf, core::f32 emissionNitsPerUnit ) -> OpenPbrParameters;

    /**
     * Whether a surface glows without the file saying how brightly: at strength 1, emission is a color from 0 to 1 like
     * any other, often with the light painted in ( SurfaceMaterial::SetEmissionFollowsExposure ).
     */
    MKT_NODISCARD auto IsPaintedEmission( const GltfPbrInputs &gltf ) -> bool;

    /**
     * Emission as the radiance the shaders see: colour × luminance × kPhotometricScale ( LightUnits.hh ),
     * so 10,000 nits of white reads 1. Setting it splits the radiance into a unit colour, scaled by its
     * brightest channel, and the luminance of that channel.
     */
    MKT_NODISCARD auto GetOpenPbrEmissionRadiance( const OpenPbrParameters &parameters ) -> core::float3;
    auto SetOpenPbrEmissionRadiance( OpenPbrParameters &parameters, const core::float3 &radiance ) -> void;
}// namespace mikoto::material

#endif// MIKOTO_MATERIAL_OPEN_PBR_HH
