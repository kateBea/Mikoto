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

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <Material/OpenPbr.hh>

#include <Renderer/Core/LightUnits.hh>

namespace mikoto::material {

    using namespace mikoto::core;

    // Lower bounds that keep divisions finite: an index of refraction and an Abbe number must be
    // positive ( the specification's ranges start at zero, which no material reaches ).
    static constexpr f32 kMinimumIor{ 0.01f };
    static constexpr f32 kMinimumAbbeNumber{ 1.0f };

    // KHR_materials_dispersion stores 20 / V, so V = 20 / dispersion ( 20 is a typical flint glass ).
    static constexpr f32 kGltfDispersionNumerator{ 20.0f };

    // glTF's clear coat is an index-1.5 layer that doesn't darken what lies under it.
    static constexpr f32 kGltfCoatIor{ 1.5f };
    static constexpr f32 kGltfCoatDarkening{ 0.0f };

    // KHR_materials_iridescence's thicknesses are in nanometres; OpenPBR's in micrometres.
    static constexpr f32 kNanometresPerMicrometre{ 1000.0f };

    auto GetOpenPbrFeatures( const OpenPbrParameters &parameters, const u32 texturedWeights ) -> u32 {
        const auto &p{ parameters };
        u32 features{ texturedWeights };

        // A metal hides the dielectric base's transmission and subsurface; transmission hides subsurface.
        const bool dielectric{ p.mBase.mMetalness < 1.0f || ( texturedWeights & kOpenPbrFeatureMetal ) };

        features |= p.mBase.mMetalness > 0.0f ? kOpenPbrFeatureMetal : 0u;
        features |= dielectric && p.mTransmission.mWeight > 0.0f ? kOpenPbrFeatureTransmission : 0u;
        features |= dielectric && p.mSubsurface.mWeight > 0.0f && p.mTransmission.mWeight < 1.0f ? kOpenPbrFeatureSubsurface : 0u;
        features |= p.mSubsurface.mIsTextured && ( features & kOpenPbrFeatureSubsurface ) ? kOpenPbrFeatureTexturedSubsurface : 0u;
        features |= p.mCoat.mWeight > 0.0f ? kOpenPbrFeatureCoat : 0u;
        features |= p.mFuzz.mWeight > 0.0f ? kOpenPbrFeatureFuzz : 0u;
        features |= p.mThinFilm.mWeight > 0.0f && p.mThinFilm.mThickness > 0.0f ? kOpenPbrFeatureThinFilm : 0u;
        features |= p.mEmission.mLuminance > 0.0f ? kOpenPbrFeatureEmission : 0u;
        features |= p.mSpecular.mRoughnessAnisotropy > 0.0f || ( p.mCoat.mRoughnessAnisotropy > 0.0f && ( features & kOpenPbrFeatureCoat ) )
                        ? kOpenPbrFeatureAnisotropy
                        : 0u;
        features |= p.mTransmission.mDispersionScale > 0.0f && ( features & kOpenPbrFeatureTransmission ) ? kOpenPbrFeatureDispersion : 0u;
        features |= p.mGeometry.mThinWalled ? kOpenPbrFeatureThinWalled : 0u;
        features |= p.mGeometry.mOpacity < 1.0f ? kOpenPbrFeatureCutout : 0u;
        return features;
    }

    MKT_NODISCARD static auto Unit( const f32 value ) -> f32 {
        return glm::clamp( value, 0.0f, 1.0f );
    }

    MKT_NODISCARD static auto Unit( const float3 &value ) -> float3 {
        return glm::clamp( value, float3{ 0.0f }, float3{ 1.0f } );
    }

    MKT_NODISCARD static auto NonNegative( const f32 value ) -> f32 {
        return glm::max( value, 0.0f );
    }

    MKT_NODISCARD static auto NonNegative( const float3 &value ) -> float3 {
        return glm::max( value, float3{ 0.0f } );
    }

    MKT_NODISCARD static auto SignedUnit( const f32 value ) -> f32 {
        return glm::clamp( value, -1.0f, 1.0f );
    }

    auto SanitizeOpenPbr( OpenPbrParameters p ) -> OpenPbrParameters {
        p.mBase.mWeight = Unit( p.mBase.mWeight );
        p.mBase.mColor = Unit( p.mBase.mColor );
        p.mBase.mDiffuseRoughness = Unit( p.mBase.mDiffuseRoughness );
        p.mBase.mMetalness = Unit( p.mBase.mMetalness );

        // A specular weight above one is allowed: it raises the effective index.
        p.mSpecular.mWeight = NonNegative( p.mSpecular.mWeight );
        p.mSpecular.mColor = Unit( p.mSpecular.mColor );
        p.mSpecular.mRoughness = Unit( p.mSpecular.mRoughness );
        p.mSpecular.mRoughnessAnisotropy = Unit( p.mSpecular.mRoughnessAnisotropy );
        p.mSpecular.mIor = glm::max( p.mSpecular.mIor, kMinimumIor );

        p.mTransmission.mWeight = Unit( p.mTransmission.mWeight );
        p.mTransmission.mColor = Unit( p.mTransmission.mColor );
        p.mTransmission.mDepth = NonNegative( p.mTransmission.mDepth );
        p.mTransmission.mScatter = Unit( p.mTransmission.mScatter );
        p.mTransmission.mScatterAnisotropy = SignedUnit( p.mTransmission.mScatterAnisotropy );
        p.mTransmission.mDispersionScale = Unit( p.mTransmission.mDispersionScale );
        p.mTransmission.mDispersionAbbeNumber = glm::max( p.mTransmission.mDispersionAbbeNumber, kMinimumAbbeNumber );

        p.mSubsurface.mWeight = Unit( p.mSubsurface.mWeight );
        p.mSubsurface.mColor = Unit( p.mSubsurface.mColor );
        p.mSubsurface.mRadius = NonNegative( p.mSubsurface.mRadius );
        p.mSubsurface.mRadiusScale = Unit( p.mSubsurface.mRadiusScale );
        p.mSubsurface.mScatterAnisotropy = SignedUnit( p.mSubsurface.mScatterAnisotropy );

        p.mCoat.mWeight = Unit( p.mCoat.mWeight );
        p.mCoat.mColor = Unit( p.mCoat.mColor );
        p.mCoat.mRoughness = Unit( p.mCoat.mRoughness );
        p.mCoat.mRoughnessAnisotropy = Unit( p.mCoat.mRoughnessAnisotropy );
        p.mCoat.mIor = glm::max( p.mCoat.mIor, kMinimumIor );
        p.mCoat.mDarkening = Unit( p.mCoat.mDarkening );

        p.mFuzz.mWeight = Unit( p.mFuzz.mWeight );
        p.mFuzz.mColor = Unit( p.mFuzz.mColor );
        p.mFuzz.mRoughness = Unit( p.mFuzz.mRoughness );

        p.mThinFilm.mWeight = Unit( p.mThinFilm.mWeight );
        p.mThinFilm.mThickness = NonNegative( p.mThinFilm.mThickness );
        p.mThinFilm.mIor = glm::max( p.mThinFilm.mIor, kMinimumIor );

        p.mEmission.mLuminance = NonNegative( p.mEmission.mLuminance );
        p.mEmission.mColor = Unit( p.mEmission.mColor );

        p.mGeometry.mOpacity = Unit( p.mGeometry.mOpacity );
        return p;
    }

    static auto WriteColor( YAML::Node node, const float3 &value ) -> void {
        node.SetStyle( YAML::EmitterStyle::Flow );

        for ( u32 channel{}; channel < 3; ++channel ) {
            node.push_back( value[channel] );
        }
    }

    static auto Read( const YAML::Node &group, const char *key, f32 &value ) -> void {
        if ( group && group[key] ) {
            value = group[key].as<f32>();
        }
    }

    static auto Read( const YAML::Node &group, const char *key, bool &value ) -> void {
        if ( group && group[key] ) {
            value = group[key].as<bool>();
        }
    }

    static auto Read( const YAML::Node &group, const char *key, float3 &value ) -> void {
        if ( !group || !group[key] ) {
            return;
        }

        const auto node{ group[key] };

        // A single number is a grey: the specification's colour inputs accept one.
        if ( node.IsScalar() ) {
            value = float3{ node.as<f32>() };
            return;
        }

        for ( u32 channel{}; channel < 3 && channel < node.size(); ++channel ) {
            value[channel] = node[channel].as<f32>();
        }
    }

    auto SerializeOpenPbr( const OpenPbrParameters &p ) -> YAML::Node {
        YAML::Node node{};

        node["Base"]["Weight"] = p.mBase.mWeight;
        WriteColor( node["Base"]["Color"], p.mBase.mColor );
        node["Base"]["DiffuseRoughness"] = p.mBase.mDiffuseRoughness;
        node["Base"]["Metalness"] = p.mBase.mMetalness;

        node["Specular"]["Weight"] = p.mSpecular.mWeight;
        WriteColor( node["Specular"]["Color"], p.mSpecular.mColor );
        node["Specular"]["Roughness"] = p.mSpecular.mRoughness;
        node["Specular"]["RoughnessAnisotropy"] = p.mSpecular.mRoughnessAnisotropy;
        node["Specular"]["AnisotropyRotation"] = p.mSpecular.mAnisotropyRotation;
        node["Specular"]["IOR"] = p.mSpecular.mIor;

        node["Transmission"]["Weight"] = p.mTransmission.mWeight;
        WriteColor( node["Transmission"]["Color"], p.mTransmission.mColor );
        node["Transmission"]["Depth"] = p.mTransmission.mDepth;
        WriteColor( node["Transmission"]["Scatter"], p.mTransmission.mScatter );
        node["Transmission"]["ScatterAnisotropy"] = p.mTransmission.mScatterAnisotropy;
        node["Transmission"]["DispersionScale"] = p.mTransmission.mDispersionScale;
        node["Transmission"]["DispersionAbbeNumber"] = p.mTransmission.mDispersionAbbeNumber;

        node["Subsurface"]["Weight"] = p.mSubsurface.mWeight;
        WriteColor( node["Subsurface"]["Color"], p.mSubsurface.mColor );
        node["Subsurface"]["Radius"] = p.mSubsurface.mRadius;
        WriteColor( node["Subsurface"]["RadiusScale"], p.mSubsurface.mRadiusScale );
        node["Subsurface"]["ScatterAnisotropy"] = p.mSubsurface.mScatterAnisotropy;
        node["Subsurface"]["Textured"] = p.mSubsurface.mIsTextured;

        node["Coat"]["Weight"] = p.mCoat.mWeight;
        WriteColor( node["Coat"]["Color"], p.mCoat.mColor );
        node["Coat"]["Roughness"] = p.mCoat.mRoughness;
        node["Coat"]["RoughnessAnisotropy"] = p.mCoat.mRoughnessAnisotropy;
        node["Coat"]["AnisotropyRotation"] = p.mCoat.mAnisotropyRotation;
        node["Coat"]["IOR"] = p.mCoat.mIor;
        node["Coat"]["Darkening"] = p.mCoat.mDarkening;

        node["Fuzz"]["Weight"] = p.mFuzz.mWeight;
        WriteColor( node["Fuzz"]["Color"], p.mFuzz.mColor );
        node["Fuzz"]["Roughness"] = p.mFuzz.mRoughness;

        node["ThinFilm"]["Weight"] = p.mThinFilm.mWeight;
        node["ThinFilm"]["Thickness"] = p.mThinFilm.mThickness;
        node["ThinFilm"]["IOR"] = p.mThinFilm.mIor;

        node["Emission"]["Luminance"] = p.mEmission.mLuminance;
        WriteColor( node["Emission"]["Color"], p.mEmission.mColor );

        node["Geometry"]["Opacity"] = p.mGeometry.mOpacity;
        node["Geometry"]["ThinWalled"] = p.mGeometry.mThinWalled;
        return node;
    }

    auto DeserializeOpenPbr( const YAML::Node &node ) -> OpenPbrParameters {
        OpenPbrParameters p{};

        if ( !node ) {
            return p;
        }

        const auto base{ node["Base"] };
        Read( base, "Weight", p.mBase.mWeight );
        Read( base, "Color", p.mBase.mColor );
        Read( base, "DiffuseRoughness", p.mBase.mDiffuseRoughness );
        Read( base, "Metalness", p.mBase.mMetalness );

        const auto specular{ node["Specular"] };
        Read( specular, "Weight", p.mSpecular.mWeight );
        Read( specular, "Color", p.mSpecular.mColor );
        Read( specular, "Roughness", p.mSpecular.mRoughness );
        Read( specular, "RoughnessAnisotropy", p.mSpecular.mRoughnessAnisotropy );
        Read( specular, "AnisotropyRotation", p.mSpecular.mAnisotropyRotation );
        Read( specular, "IOR", p.mSpecular.mIor );

        const auto transmission{ node["Transmission"] };
        Read( transmission, "Weight", p.mTransmission.mWeight );
        Read( transmission, "Color", p.mTransmission.mColor );
        Read( transmission, "Depth", p.mTransmission.mDepth );
        Read( transmission, "Scatter", p.mTransmission.mScatter );
        Read( transmission, "ScatterAnisotropy", p.mTransmission.mScatterAnisotropy );
        Read( transmission, "DispersionScale", p.mTransmission.mDispersionScale );
        Read( transmission, "DispersionAbbeNumber", p.mTransmission.mDispersionAbbeNumber );

        const auto subsurface{ node["Subsurface"] };
        Read( subsurface, "Weight", p.mSubsurface.mWeight );
        Read( subsurface, "Color", p.mSubsurface.mColor );
        Read( subsurface, "Radius", p.mSubsurface.mRadius );
        Read( subsurface, "RadiusScale", p.mSubsurface.mRadiusScale );
        Read( subsurface, "ScatterAnisotropy", p.mSubsurface.mScatterAnisotropy );
        p.mSubsurface.mIsTextured = subsurface && subsurface["Textured"] ? subsurface["Textured"].as<bool>( false ) : false;

        const auto coat{ node["Coat"] };
        Read( coat, "Weight", p.mCoat.mWeight );
        Read( coat, "Color", p.mCoat.mColor );
        Read( coat, "Roughness", p.mCoat.mRoughness );
        Read( coat, "RoughnessAnisotropy", p.mCoat.mRoughnessAnisotropy );
        Read( coat, "AnisotropyRotation", p.mCoat.mAnisotropyRotation );
        Read( coat, "IOR", p.mCoat.mIor );
        Read( coat, "Darkening", p.mCoat.mDarkening );

        const auto fuzz{ node["Fuzz"] };
        Read( fuzz, "Weight", p.mFuzz.mWeight );
        Read( fuzz, "Color", p.mFuzz.mColor );
        Read( fuzz, "Roughness", p.mFuzz.mRoughness );

        const auto film{ node["ThinFilm"] };
        Read( film, "Weight", p.mThinFilm.mWeight );
        Read( film, "Thickness", p.mThinFilm.mThickness );
        Read( film, "IOR", p.mThinFilm.mIor );

        const auto emission{ node["Emission"] };
        Read( emission, "Luminance", p.mEmission.mLuminance );
        Read( emission, "Color", p.mEmission.mColor );

        const auto geometry{ node["Geometry"] };
        Read( geometry, "Opacity", p.mGeometry.mOpacity );
        Read( geometry, "ThinWalled", p.mGeometry.mThinWalled );

        return SanitizeOpenPbr( p );
    }

    auto GetOpenPbrEmissionRadiance( const OpenPbrParameters &parameters ) -> float3 {
        return parameters.mEmission.mColor * renderer::LuminanceToShader( parameters.mEmission.mLuminance );
    }

    auto SetOpenPbrEmissionRadiance( OpenPbrParameters &parameters, const float3 &radiance ) -> void {
        const float3 value{ glm::max( radiance, float3{ 0.0f } ) };
        const f32 brightest{ glm::max( value.r, glm::max( value.g, value.b ) ) };

        // Black keeps its colour, so turning emission back up restores the hue.
        if ( brightest > 0.0f ) {
            parameters.mEmission.mColor = value / brightest;
        }

        parameters.mEmission.mLuminance = renderer::ShaderToLuminance( brightest );
    }

    auto IsPaintedEmission( const GltfPbrInputs &gltf ) -> bool {
        return gltf.mEmissiveStrength == 1.0f && gltf.mEmissive != float3{ 0.0f };
    }

    auto MapGltfToOpenPbr( const GltfPbrInputs &gltf, const f32 emissionNitsPerUnit ) -> OpenPbrParameters {
        OpenPbrParameters p{};

        // Base: glTF's metal takes F0 from the base colour and reaches white at grazing angles,
        // which OpenPBR's F82-tint metal does with a white specular colour.
        p.mBase.mWeight = 1.0f;
        p.mBase.mColor = float3{ gltf.mBaseColor };
        p.mBase.mMetalness = gltf.mMetallic;

        p.mSpecular.mRoughness = gltf.mRoughness;
        p.mSpecular.mIor = gltf.mIor;

        // KHR_materials_specular scales F0 as specular_weight does. Its colour tints only F0 while
        // OpenPBR's tints every angle: the one approximate part of the specular mapping.
        p.mSpecular.mWeight = gltf.mSpecular;
        p.mSpecular.mColor = gltf.mSpecularColor;

        // KHR_materials_anisotropy stretches roughness to mix( alpha, 1, strength² ) along the tangent;
        // OpenPBR's anisotropy stretches it differently, so the strength carries over as is.
        p.mSpecular.mRoughnessAnisotropy = gltf.mAnisotropyStrength;
        p.mSpecular.mAnisotropyRotation = gltf.mAnisotropyRotation / glm::two_pi<f32>();

        p.mCoat.mWeight = gltf.mClearcoat;
        p.mCoat.mRoughness = gltf.mClearcoatRoughness;
        p.mCoat.mIor = kGltfCoatIor;
        p.mCoat.mDarkening = kGltfCoatDarkening;

        // Sheen's colour carries its strength; fuzz separates the two.
        const auto sheen{ glm::max( gltf.mSheenColor.r, glm::max( gltf.mSheenColor.g, gltf.mSheenColor.b ) ) };

        if ( sheen > 0.0f ) {
            p.mFuzz.mWeight = sheen;
            p.mFuzz.mColor = gltf.mSheenColor / sheen;
            p.mFuzz.mRoughness = gltf.mSheenRoughness;
        }

        // Without KHR_materials_volume ( or with zero thickness ) a glTF surface is thin-walled.
        const bool volume{ gltf.mHasVolume && gltf.mThickness > 0.0f };
        p.mTransmission.mWeight = gltf.mTransmission;

        // glTF's attenuation colour is what remains after travelling the attenuation distance:
        // OpenPBR's transmission colour at its depth. An infinite distance absorbs nothing.
        if ( volume && gltf.mAttenuationDistance > 0.0f ) {
            p.mTransmission.mColor = gltf.mAttenuationColor;
            p.mTransmission.mDepth = gltf.mAttenuationDistance;
        }

        p.mSubsurface.mWeight = gltf.mDiffuseTransmission;
        p.mSubsurface.mColor = gltf.mDiffuseTransmissionColor;
        p.mGeometry.mThinWalled = !volume && ( gltf.mTransmission > 0.0f || gltf.mDiffuseTransmission > 0.0f );

        // The thickness texture picks between glTF's minimum and maximum; without one, glTF uses
        // the maximum. OpenPBR has one thickness, scaled by a texture where there is one.
        p.mThinFilm.mWeight = gltf.mIridescence;
        p.mThinFilm.mIor = gltf.mIridescenceIor;
        p.mThinFilm.mThickness = gltf.mIridescenceThicknessMaximum / kNanometresPerMicrometre;

        if ( gltf.mDispersion > 0.0f ) {
            p.mTransmission.mDispersionScale = 1.0f;
            p.mTransmission.mDispersionAbbeNumber = kGltfDispersionNumerator / gltf.mDispersion;
        }

        p.mEmission.mColor = gltf.mEmissive;
        p.mEmission.mLuminance = gltf.mEmissiveStrength * emissionNitsPerUnit;

        p.mGeometry.mOpacity = gltf.mBaseColor.a;
        return SanitizeOpenPbr( p );
    }
}// namespace mikoto::material
