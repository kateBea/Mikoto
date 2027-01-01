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

#include <cmath>
#include <filesystem>

#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <glm/glm.hpp>

#include <Assets/AssetRegistryService.hh>
#include <Assets/ImageProcessing.hh>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Filesystem/FileService.hh>
#include <Filesystem/FileSystem.hh>

#include <Material/Bssrdf.hh>
#include <Material/Graph/MaterialNodeLibrary.hh>
#include <Material/Graph/MaterialPaths.hh>
#include <Material/SurfaceMaterial.hh>

#include <Renderer/Core/LightUnits.hh>

namespace mikoto::material {

    using namespace mikoto::core;

    // Role names in material files, in MapType order.
    static constexpr cstr kMapTypeNames[kMapTypeCount]{
        "BaseColor", "MetalnessRoughness", "Metalness", "Roughness", "SpecularWeight", "SpecularColor", "Normal", "CoatWeight", "CoatRoughness", "CoatNormal",
        "FuzzColor", "FuzzRoughness", "TransmissionWeight", "ThinFilmThickness", "Emission", "Occlusion", "Height", "LightMap", "FaceShadow",
    };

    static constexpr cstr kModelNames[static_cast<usize>( SurfaceModel::eCount )]{ "OpenPBR", "Toon", "Flat", "Cell", "Unlit", "Anime" };
    static constexpr cstr kAlphaModeNames[static_cast<usize>( AlphaMode::eCount )]{ "Opaque", "Mask", "Blend" };

    // Residency drops a material's textures after this long unseen; the delay keeps camera motion and
    // several views from loading and dropping the same shared material over and over.
    static constexpr auto kTextureResidencyDelay{ std::chrono::seconds{ 10 } };

    auto GetMapTypeName( const MapType type ) -> cstr {
        const auto index{ static_cast<i32>( type ) };
        return index >= 0 && index < static_cast<i32>( kMapTypeCount ) ? kMapTypeNames[index] : "";
    }

    auto GetMapTypeFromName( const eastl::string_view name ) -> MapType {
        for ( usize index{}; index < kMapTypeCount; ++index ) {
            if ( name == kMapTypeNames[index] ) {
                return static_cast<MapType>( index );
            }
        }

        return MapType::eInvalid;
    }

    auto GetTextureLoad( const MapType type, const filesystem::Path &path ) -> asset::TextureLoadDescription {
        return asset::TextureLoadDescription{
            .mPath = path,
            .mKind = GetTextureKind( type ),
            .mIsStreamed = true,
        };
    }

    auto GetTextureKind( const MapType type ) -> asset::TextureKind {
        switch ( type ) {
            case MapType::eBaseColor:
            case MapType::eSpecularColor:
            case MapType::eSpecularWeight: // its alpha; the same file often holds the color
            case MapType::eFuzzColor:
            case MapType::eFuzzRoughness: // likewise
            case MapType::eEmission:
                return asset::TextureKind::eColor;

            case MapType::eNormal:
            case MapType::eCoatNormal:
                return asset::TextureKind::eNormal;

            case MapType::eMetalness:
            case MapType::eRoughness:
            case MapType::eTransmissionWeight:
            case MapType::eHeight:
                return asset::TextureKind::eMask;

            case MapType::eMetalnessRoughness:
            case MapType::eCoatWeight:
            case MapType::eCoatRoughness:
            case MapType::eThinFilmThickness:
            case MapType::eOcclusion:
            case MapType::eLightMap:
            case MapType::eFaceShadow:
                return asset::TextureKind::ePacked;

            default:
                return asset::TextureKind::eImage;
        }
    }

    template<usize Count>
    MKT_NODISCARD static auto FindName( const cstr ( &names )[Count], const std::string &name, const usize fallback ) -> usize {
        for ( usize index{}; index < Count; ++index ) {
            if ( name == names[index] ) {
                return index;
            }
        }

        return fallback;
    }

    SurfaceMaterial::SurfaceMaterial( const eastl::string_view name )
        : mName{ name } {
        mUseTextures.fill( true );
    }

    SurfaceMaterial::SurfaceMaterial( const SurfaceMaterial &other )
        : mName{ other.mName },
          mGraph{ other.mGraph },
          mOpenPbr{ other.mOpenPbr },
          mModel{ other.mModel },
          mShading{ other.mShading },
          mAnime{ other.mAnime },
          mConductor{ other.mConductor },
          mSubsurface{ other.mSubsurface },
          mAlphaMode{ other.mAlphaMode },
          mAlphaCutoff{ other.mAlphaCutoff },
          mDoubleSided{ other.mDoubleSided },
          mDrawnAfterDepthOfField{ other.mDrawnAfterDepthOfField },
          mNormalScale{ other.mNormalScale },
          mCoatNormalScale{ other.mCoatNormalScale },
          mOcclusionStrength{ other.mOcclusionStrength },
          mCheckerboard{ other.mCheckerboard },
          mFoliageWind{ other.mFoliageWind },
          mHeightMapping{ other.mHeightMapping },
          mColorGradient{ other.mColorGradient },
          mDecalChannels{ other.mDecalChannels },
          mIsWeatherReceiver{ other.mIsWeatherReceiver },
          mPorosity{ other.mPorosity },
          mBloom{ other.mBloom },
          mEmissionFollowsExposure{ other.mEmissionFollowsExposure },
          mIsTransmissionTinted{ other.mIsTransmissionTinted },
          mHasHardPixels{ other.mHasHardPixels },
          mUvTransform{ other.mUvTransform },
          mTextureTransforms{ other.mTextureTransforms },
          mUvSets{ other.mUvSets },
          mStreamedTextures{ other.mStreamedTextures },
          mTextures{ other.mTextures },
          mUseTextures{ other.mUseTextures } {
    }

    SurfaceMaterial::SurfaceMaterial( const SurfaceMaterialDescription &description )
        : SurfaceMaterial{ description.mName } {
        mOpenPbr = SanitizeOpenPbr( description.mOpenPbr );
        mModel = description.mModel;
        mShading = description.mShading;
        mConductor = description.mConductor;
        mAlphaMode = description.mAlphaMode;
        mAlphaCutoff = description.mAlphaCutoff;
        mDoubleSided = description.mDoubleSided;
        mEmissionFollowsExposure = description.mEmissionFollowsExposure;
        mIsTransmissionTinted = description.mIsTransmissionTinted;
        mHasHardPixels = description.mHasHardPixels;
        mNormalScale = description.mNormalScale;
        mCoatNormalScale = description.mCoatNormalScale;
        mOcclusionStrength = description.mOcclusionStrength;
        mCheckerboard = description.mCheckerboard;
        mFoliageWind = description.mFoliageWind;
        SetColorGradient( description.mColorGradient );

        for ( const auto &[path, texture]: description.mTextureBindings ) {
            if ( texture.mMapType == MapType::eInvalid ) {
                continue;
            }

            SetTextureTransform( texture.mMapType, texture.mTransform );
            SetUvSet( texture.mMapType, texture.mUvSet );

            if ( texture.mTexture ) {
                if ( path.IsEmpty() ) {
                    SetTexture( texture.mMapType, texture.mTexture );
                }
                else {
                    const asset::AssetRef<asset::Texture> reference{ path };
                    SetTexture( texture.mMapType, asset::AssetRegistryService::Get()->Create(
                                                      reference, core::Ref<asset::Texture>::New( texture.mTexture, reference, GetTextureKind( texture.mMapType ) ) ) );
                }
            }
            else if ( !path.IsEmpty() ) {
                SetTextureReference( texture.mMapType, path );
            }
        }

        if ( description.mBecomesAnime ) {
            MakeAnime();
        }
    }

    // ===============================
    // Graph
    // ===============================

    auto SurfaceMaterial::ApplyGraph() -> void {
        const auto revision{ mGraph.GetRevision() };

        if ( !mGraph.Apply() ) {
            MKT_THROW_RUNTIME_ERROR( graph::FormatDiagnostics( mGraph ).c_str() );
        }

        // Constants a link sets also become the material's own parameters.
        const auto &program{ mGraph.GetProgram() };
        const auto binding{ program.GetBinding() };
        const auto constant{ [&]( const MaterialGraphOutput output ) { return program.IsConstant( output ) && program.IsConnected( output ); } };

        if ( constant( MaterialGraphOutput::eColor ) ) {
            mOpenPbr.mBase.mColor = float3{ binding.mColorOpacity };
        }
        if ( constant( MaterialGraphOutput::eOpacity ) ) {
            mOpenPbr.mGeometry.mOpacity = binding.mColorOpacity.a;
        }
        if ( constant( MaterialGraphOutput::eMetallic ) ) {
            mOpenPbr.mBase.mMetalness = binding.mSurface.x;
        }
        if ( constant( MaterialGraphOutput::eRoughness ) ) {
            mOpenPbr.mSpecular.mRoughness = binding.mSurface.y;
        }
        if ( constant( MaterialGraphOutput::eSpecularWeight ) ) {
            mOpenPbr.mSpecular.mWeight = binding.mLobes.x;
        }
        if ( constant( MaterialGraphOutput::eCoatWeight ) ) {
            mOpenPbr.mCoat.mWeight = binding.mLayers.x;
        }
        if ( constant( MaterialGraphOutput::eCoatRoughness ) ) {
            mOpenPbr.mCoat.mRoughness = binding.mLobes.y;
        }
        if ( constant( MaterialGraphOutput::eFuzzWeight ) ) {
            mOpenPbr.mFuzz.mWeight = binding.mLayers.y;
        }
        if ( constant( MaterialGraphOutput::eFuzzColor ) ) {
            mOpenPbr.mFuzz.mColor = float3{ binding.mFuzzColor };
        }
        if ( constant( MaterialGraphOutput::eTransmissionWeight ) ) {
            mOpenPbr.mTransmission.mWeight = binding.mLayers.z;
        }
        if ( constant( MaterialGraphOutput::eSubsurfaceWeight ) ) {
            mOpenPbr.mSubsurface.mWeight = binding.mLobes.z;
        }
        if ( constant( MaterialGraphOutput::eThinFilmWeight ) ) {
            mOpenPbr.mThinFilm.mWeight = binding.mLayers.w;
        }
        // The graph carries emission in shader units ( the OpenPBR node converts its nits ): 1 is 10,000 nits.
        if ( constant( MaterialGraphOutput::eEmissionStrength ) ) {
            mOpenPbr.mEmission.mLuminance = renderer::ShaderToLuminance( binding.mSurface.z );
        }
        if ( constant( MaterialGraphOutput::eEmissionColor ) ) {
            mOpenPbr.mEmission.mColor = float3{ binding.mEmission };
        }

        mOpenPbr = SanitizeOpenPbr( mOpenPbr );

        if ( revision != mGraph.GetRevision() ) {
            BumpRevision();
        }
    }

    auto SurfaceMaterial::GetGraph() -> graph::MaterialGraphState * {
        return &mGraph;
    }

    auto SurfaceMaterial::GetGraph() const -> const graph::MaterialGraphState * {
        return &mGraph;
    }

    auto SurfaceMaterial::GetName() const -> const eastl::string & {
        return mName;
    }

    auto SurfaceMaterial::SetName( const eastl::string_view newName ) -> void {
        mName = newName;
        mSaved = {};
    }

    auto SurfaceMaterial::GetSourcePath() const -> const filesystem::Path & {
        return mSourcePath;
    }

    auto SurfaceMaterial::SetCompressionEnabled( const bool enabled ) -> void {
        if ( enabled ) {
            MKT_THROW_RUNTIME_ERROR( "SurfaceMaterial serialization does not support compression." );
        }
    }

    auto SurfaceMaterial::IsCompressionEnabled() const -> bool {
        return false;
    }

    // ===============================
    // OpenPBR and the shading model
    // ===============================

    auto SurfaceMaterial::SetOpenPbr( const OpenPbrParameters &parameters ) -> void {
        Assign( mOpenPbr, SanitizeOpenPbr( parameters ) );
    }

    auto SurfaceMaterial::GetOpenPbr() const -> const OpenPbrParameters & {
        return mOpenPbr;
    }

    auto SurfaceMaterial::SetModel( const SurfaceModel model ) -> void {
        Assign( mModel, model );
    }

    auto SurfaceMaterial::GetModel() const -> SurfaceModel {
        return mModel;
    }

    auto SurfaceMaterial::SetShading( const SurfaceShadingSettings &settings ) -> void {
        SurfaceShadingSettings value{ settings };
        value.mToonThreshold = glm::clamp( value.mToonThreshold, 0.0f, 1.0f );
        value.mToonSoftness = glm::clamp( value.mToonSoftness, 0.0f, 1.0f );
        value.mCellBands = glm::clamp( value.mCellBands, 2, 16 );
        value.mContourColor = glm::clamp( value.mContourColor, float3{ 0.0f }, float3{ 1.0f } );
        value.mContourWidth = glm::clamp( value.mContourWidth, 0.0f, 16.0f );
        Assign( mShading, value );
    }

    auto SurfaceMaterial::GetShading() const -> const SurfaceShadingSettings & {
        return mShading;
    }

    auto SurfaceMaterial::SetAnime( const AnimeSettings &settings ) -> void {
        Assign( mAnime, SanitizeAnimeSettings( settings ) );
    }

    auto SurfaceMaterial::MakeAnime() -> void {
        auto anime{ GetAnimeSettings( GuessAnimePart( GetName() ) ) };
        anime.mFindsSkin = anime.mPart == AnimePart::eCloth;
        SetAnime( anime );
        SetModel( SurfaceModel::eAnime );

        const auto glow{ GetTexturePath( MapType::eEmission ) };

        if ( glow.IsEmpty() || anime.mPart == AnimePart::eLens ) {
            return;
        }

        const auto color{ GetTexturePath( MapType::eBaseColor ) };

        if ( !color.IsEmpty() && color != glow ) {
            return;
        }

        auto parameters{ mOpenPbr };

        if ( color.IsEmpty() ) {
            SetTextureReference( MapType::eBaseColor, glow );
            SetUvSet( MapType::eBaseColor, GetUvSet( MapType::eEmission ) );
            SetTextureTransform( MapType::eBaseColor, GetTextureTransform( MapType::eEmission ) );
            parameters.mBase.mColor = parameters.mEmission.mColor;
        }

        RemoveTexture( MapType::eEmission );
        parameters.mEmission.mLuminance = 0.0f;
        SetOpenPbr( parameters );
    }

    auto SurfaceMaterial::HasAnimeSettings() const -> bool {
        return mAnime != AnimeSettings{};
    }

    auto SurfaceMaterial::GetAnime() const -> const AnimeSettings & {
        return mAnime;
    }

    auto SurfaceMaterial::SetConductor( const MeasuredConductor &conductor ) -> void {
        MeasuredConductor value{ conductor };
        value.mEta = glm::max( value.mEta, float3{ 0.0f } );
        value.mK = glm::max( value.mK, float3{ 0.0f } );
        Assign( mConductor, value );
    }

    auto SurfaceMaterial::GetConductor() const -> const MeasuredConductor & {
        return mConductor;
    }

    auto SurfaceMaterial::ApplyConductorPreset( const u32 preset ) -> void {
        // PBRT's measured spectra ( gold, copper, silver, aluminium ), sampled at 610 / 550 / 460 nm
        // for the RGB adapter, and the colour each shows at normal incidence for raster's F82-tint.
        // https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/util/spectrum.cpp
        struct Preset {
            float3 mEta;
            float3 mK;
        };
        static constexpr Preset presets[]{
            { { .2060566f, .3504088f, 1.4186078f }, { 3.0304736f, 2.7140631f, 1.8431054f } },
            { { .3239992f, .9581618f, 1.1595675f }, { 3.0895795f, 2.5770647f, 2.4363386f } },
            { { .1273912f, .1247768f, .1433831f }, { 3.8053639f, 3.3395997f, 2.5673807f } },
            { { 1.2475087f, .958569f, .6462719f }, { 7.3684559f, 6.6869677f, 5.5901485f } },
        };

        if ( preset >= std::size( presets ) ) {
            return;
        }

        // Reflectance at normal incidence of a conductor: ( ( n - 1 )² + k² ) / ( ( n + 1 )² + k² ).
        const auto &[eta, k]{ presets[preset] };
        const float3 f0{ ( ( eta - 1.0f ) * ( eta - 1.0f ) + k * k ) / ( ( eta + 1.0f ) * ( eta + 1.0f ) + k * k ) };

        auto parameters{ mOpenPbr };
        parameters.mBase.mColor = f0;
        parameters.mBase.mMetalness = 1.0f;
        parameters.mSpecular.mColor = float3{ 1.0f };
        parameters.mSpecular.mRoughness = 0.15f;
        SetOpenPbr( parameters );
        SetConductor( { .mEnabled = true, .mEta = eta, .mK = k } );
    }

    auto SurfaceMaterial::ApplyDielectricPreset( const u32 preset ) -> void {
        // Approximate visible-light indices: air, water, ice, quartz, glass, sapphire, diamond.
        // https://pbr-book.org/4ed/Reflection_Models/Specular_Reflection_and_Transmission
        static constexpr f32 indices[]{ 1.0003f, 1.333f, 1.31f, 1.46f, 1.52f, 1.77f, 2.42f };
        // Index of water, the one preset with a slightly rough surface.
        static constexpr u32 kWaterPreset{ 1 };

        if ( preset >= std::size( indices ) ) {
            return;
        }

        auto parameters{ mOpenPbr };
        parameters.mBase.mMetalness = 0.0f;
        parameters.mSpecular.mIor = indices[preset];
        parameters.mSpecular.mRoughness = preset == kWaterPreset ? 0.05f : 0.0f;
        parameters.mTransmission.mWeight = 1.0f;
        SetOpenPbr( parameters );
        SetAlphaMode( AlphaMode::eOpaque );
    }

    auto SurfaceMaterial::ApplySubsurfacePreset( const u32 preset ) -> void {
        // PBRT's measured skin and milk coefficients ( reduced scattering and absorption in mm⁻¹,
        // g = 0 ), turned into OpenPBR's subsurface inputs: the mean free path 1 / sigma_t as the
        // radius, its longest channel in metres with the others as its scale, and the colour the
        // volume shows ( GetEffectiveAlbedo ).
        // https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/media.cpp
        static constexpr float3 scattering[]{ { .74f, .88f, 1.01f }, { 1.09f, 1.59f, 1.79f }, { 2.19f, 2.62f, 3.f }, { 2.55f, 3.21f, 3.77f } };
        static constexpr float3 absorption[]{ { .032f, .17f, .48f }, { .013f, .070f, .145f }, { .0021f, .0041f, .0071f }, { .0011f, .0024f, .014f } };
        static constexpr f32 kMetresPerMillimetre{ 0.001f };

        if ( preset >= std::size( scattering ) ) {
            return;
        }

        const float3 extinction{ scattering[preset] + absorption[preset] };
        const float3 meanFreePath{ 1.0f / extinction };

        auto parameters{ mOpenPbr };
        parameters.mBase.mMetalness = 0.0f;
        parameters.mSubsurface.mWeight = 1.0f;

        const float3 albedo{ scattering[preset] / extinction };

        for ( i32 channel{}; channel < 3; ++channel ) {
            parameters.mSubsurface.mColor[channel] = GetEffectiveAlbedo( albedo[channel], 0.0f, parameters.mSpecular.mIor );
        }

        // A texture holds the color already.
        if ( IsTextureUsed( MapType::eBaseColor ) && !GetTexturePath( MapType::eBaseColor ).IsEmpty() ) {
            parameters.mSubsurface.mColor = float3{ 1.0f };
        }

        const f32 longest{ glm::max( meanFreePath.r, glm::max( meanFreePath.g, meanFreePath.b ) ) };
        parameters.mSubsurface.mIsTextured = true;
        parameters.mSubsurface.mRadius = longest * kMetresPerMillimetre;
        parameters.mSubsurface.mRadiusScale = meanFreePath / longest;
        parameters.mSubsurface.mScatterAnisotropy = 0.0f;
        SetOpenPbr( parameters );
    }

    auto SurfaceMaterial::ApplySkinPreset() -> void {
        // Skin 1 of the measured presets.
        ApplySubsurfacePreset( 0 );

        auto parameters{ mOpenPbr };
        parameters.mSpecular.mWeight = 1.0f;
        parameters.mSpecular.mIor = 1.4f;
        parameters.mSpecular.mRoughness = 0.5f;
        parameters.mCoat.mWeight = 0.25f;
        parameters.mCoat.mIor = 1.4f;
        parameters.mCoat.mRoughness = 0.28f;
        parameters.mCoat.mDarkening = 0.0f;
        SetOpenPbr( parameters );
    }

    auto SurfaceMaterial::ApplyEyePreset() -> void {
        auto parameters{ mOpenPbr };
        parameters.mBase.mMetalness = 0.0f;
        parameters.mTransmission.mWeight = 0.0f;
        parameters.mSubsurface.mWeight = 0.0f;

        // The white and the iris are moist and rough under a smooth film of tears.
        parameters.mSpecular.mIor = 1.376f;
        parameters.mSpecular.mRoughness = 0.35f;
        parameters.mCoat.mWeight = 1.0f;
        parameters.mCoat.mIor = 1.376f;
        parameters.mCoat.mRoughness = 0.02f;
        parameters.mCoat.mDarkening = 0.0f;
        SetOpenPbr( parameters );

        auto &state{ *GetGraph() };

        if ( state.IsInstance() || state.HasGraph() ) {
            return;
        }

        static constexpr float2 kEyePosition{ -760.0f, 0.0f };
        static constexpr float2 kSurfacePosition{ -380.0f, 0.0f };

        auto document{ graph::MaterialDocument::CreateDefault( graph::MaterialDomain::eSurface ) };
        const auto output{ document.FindOutputNode()->mID };
        const auto eye{ document.AddNode( graph::kEyeNode, kEyePosition ) };
        const auto surface{ document.AddNode( graph::kOpenPbrSurfaceNode, kSurfacePosition ) };
        document.Connect( eye, graph::kEyeColorPin, surface, graph::kOpenPbrBaseColorPin );
        document.Connect( eye, graph::kEyeNormalPin, surface, graph::kOpenPbrGeometryNormalPin );
        document.Connect( eye, graph::kEyeIrisPin, surface, graph::kOpenPbrIrisWeightPin );
        document.Connect( surface, graph::kOpenPbrSurfaceOutput, output, "Surface" );
        state.SetDocument( eastl::move( document ) );
        state.Apply();
        BumpRevision();
    }

    auto SurfaceMaterial::SetSubsurface( const SubsurfaceSettings &settings ) -> void {
        const SubsurfaceSettings value{
            .mStrength = glm::clamp( settings.mStrength, 0.0f, 1.0f ),
            .mTranslucency = glm::clamp( settings.mTranslucency, 0.0f, 1.0f ),
            .mThickness = glm::max( settings.mThickness, 0.0f ),
        };

        if ( !( mSubsurface == value ) ) {
            mSubsurface = value;
            BumpRevision();
        }
    }

    auto SurfaceMaterial::GetSubsurface() const -> const SubsurfaceSettings & {
        return mSubsurface;
    }

    // ===============================
    // Coverage and surface detail
    // ===============================

    auto SurfaceMaterial::SetAlphaMode( const AlphaMode mode ) -> void {
        Assign( mAlphaMode, mode );
    }

    auto SurfaceMaterial::GetAlphaMode() const -> AlphaMode {
        return mAlphaMode;
    }

    auto SurfaceMaterial::SetAlphaCutoff( const f32 cutoff ) -> void {
        Assign( mAlphaCutoff, glm::clamp( cutoff, 0.0f, 1.0f ) );
    }

    auto SurfaceMaterial::GetAlphaCutoff() const -> f32 {
        return mAlphaCutoff;
    }

    auto SurfaceMaterial::SetDoubleSided( const bool value ) -> void {
        Assign( mDoubleSided, value );
    }

    auto SurfaceMaterial::IsDoubleSided() const -> bool {
        return mDoubleSided;
    }

    auto SurfaceMaterial::IsOpaque() const -> bool {
        return !IsTransparent();
    }

    auto SurfaceMaterial::IsTransparent() const -> bool {
        return mAlphaMode == AlphaMode::eBlend;
    }

    auto SurfaceMaterial::SetDrawnAfterDepthOfField( const bool value ) -> void {
        Assign( mDrawnAfterDepthOfField, value );
    }

    auto SurfaceMaterial::IsDrawnAfterDepthOfField() const -> bool {
        return mDrawnAfterDepthOfField;
    }

    auto SurfaceMaterial::SetNormalScale( const f32 value ) -> void {
        Assign( mNormalScale, value );
    }

    auto SurfaceMaterial::GetNormalScale() const -> f32 {
        return mNormalScale;
    }

    auto SurfaceMaterial::SetCoatNormalScale( const f32 value ) -> void {
        Assign( mCoatNormalScale, value );
    }

    auto SurfaceMaterial::GetCoatNormalScale() const -> f32 {
        return mCoatNormalScale;
    }

    auto SurfaceMaterial::SetOcclusionStrength( const f32 value ) -> void {
        Assign( mOcclusionStrength, glm::clamp( value, 0.0f, 1.0f ) );
    }

    auto SurfaceMaterial::GetOcclusionStrength() const -> f32 {
        return mOcclusionStrength;
    }

    auto SurfaceMaterial::SetCheckerboard( const CheckerboardSettings &settings ) -> void {
        mCheckerboard = settings;
        BumpRevision();
    }

    auto SurfaceMaterial::GetCheckerboard() const -> const CheckerboardSettings & {
        return mCheckerboard;
    }

    auto SurfaceMaterial::SetFoliageWind( const FoliageWindSettings &settings ) -> void {
        mFoliageWind = settings;
        BumpRevision();
    }

    auto SurfaceMaterial::GetFoliageWind() const -> const FoliageWindSettings & {
        return mFoliageWind;
    }

    auto SurfaceMaterial::SetHeightMapping( HeightMappingSettings settings ) -> void {
        settings.mScale = glm::clamp( settings.mScale, -1000.0f, 1000.0f );
        settings.mMidlevel = glm::clamp( settings.mMidlevel, 0.0f, 1.0f );
        settings.mSteps = glm::clamp( settings.mSteps, 8u, 128u );
        mHeightMapping = settings;
        BumpRevision();
    }

    auto SurfaceMaterial::GetHeightMapping() const -> const HeightMappingSettings & {
        return mHeightMapping;
    }

    auto SurfaceMaterial::GetHeightImage() const -> asset::ImageHandle {
        const std::lock_guard lock{ mHeightImageMutex };
        const auto path{ GetTexturePath( MapType::eHeight ) };

        if ( path != mHeightImagePath ) {
            mHeightImage.Reset();
            mHeightImagePath = path;
        }

        if ( !mHeightImage && !path.IsEmpty() ) {
            mHeightImage = asset::ProcessImage2D( path );
        }

        return mHeightImage;
    }

    auto SurfaceMaterial::SetColorGradient( const ColorGradientSettings &settings ) -> void {
        mColorGradient = settings;
        SanitizeColorGradient( mColorGradient );
        BumpRevision();
    }

    auto SurfaceMaterial::GetColorGradient() const -> const ColorGradientSettings & {
        return mColorGradient;
    }

    auto SurfaceMaterial::SetDecalChannels( const u32 channels ) -> void {
        Assign( mDecalChannels, channels & kDecalChannelsAll );
    }

    auto SurfaceMaterial::GetDecalChannels() const -> u32 {
        return mDecalChannels;
    }

    auto SurfaceMaterial::SetIsWeatherReceiver( const bool value ) -> void {
        Assign( mIsWeatherReceiver, value );
    }

    auto SurfaceMaterial::IsWeatherReceiver() const -> bool {
        return mIsWeatherReceiver;
    }

    auto SurfaceMaterial::SetPorosity( const f32 value ) -> void {
        Assign( mPorosity, value > 1.0f ? kAutomaticPorosity : glm::max( value, 0.0f ) );
    }

    auto SurfaceMaterial::GetPorosity() const -> f32 {
        return mPorosity;
    }

    auto SurfaceMaterial::EnableBloom( const bool enable ) -> void {
        Assign( mBloom, enable );
    }

    auto SurfaceMaterial::IsBloomy() const -> bool {
        return mBloom;
    }

    auto SurfaceMaterial::SetEmissionFollowsExposure( const bool value ) -> void {
        Assign( mEmissionFollowsExposure, value );
    }

    auto SurfaceMaterial::DoesEmissionFollowExposure() const -> bool {
        return mEmissionFollowsExposure;
    }

    auto SurfaceMaterial::SetTransmissionTinted( const bool value ) -> void {
        Assign( mIsTransmissionTinted, value );
    }

    auto SurfaceMaterial::IsTransmissionTinted() const -> bool {
        return mIsTransmissionTinted;
    }

    auto SurfaceMaterial::SetHardPixels( const bool value ) -> void {
        Assign( mHasHardPixels, value );
    }

    auto SurfaceMaterial::HasHardPixels() const -> bool {
        return mHasHardPixels;
    }

    // ===============================
    // Textures
    // ===============================

    MKT_NODISCARD static auto GetMapIndex( const MapType type ) -> usize {
        return static_cast<usize>( type );
    }

    MKT_NODISCARD static auto IsValidMap( const MapType type ) -> bool {
        return type != MapType::eInvalid && GetMapIndex( type ) < kMapTypeCount;
    }

    auto SurfaceMaterial::SetTexture( const MapType type, const renderer::rhi::TextureHandle &texture ) -> void {
        const bool replacedReference{ mStreamedTextures.erase( type ) != 0 };

        if ( GetTexture( type ) == texture && !replacedReference ) {
            return;
        }

        mTextures[type] = texture;
        BumpRevision();
    }

    auto SurfaceMaterial::SetTexture( const MapType type, const asset::AssetHandle<asset::Texture> &texture ) -> void {
        const auto resource{ texture.GetIfReady() };

        // Loaded for another use, a picture of it for instance: the role loads the file its own way.
        // Neither does a whole texture stay when it could be streamed.
        const auto isFitting{ [&] {
            return resource && resource->GetKind() == GetTextureKind( type ) && ( resource->IsStreamed() || !asset::AssetRegistryService::Get()->CanStreamTextures() );
        } };

        if ( !texture.GetRef().GetPath().IsEmpty() && !isFitting() ) {
            SetTextureReference( type, texture.GetRef().GetPath() );
            return;
        }

        mStreamedTextures[type] = { texture.GetRef(), texture };
        mTextures[type] = resource ? resource->GetResource() : renderer::rhi::TextureHandle{};
        BumpRevision();
    }

    auto SurfaceMaterial::SetTextureReference( const MapType type, const filesystem::Path &path ) -> void {
        if ( GetTexturePath( type ) == path ) {
            return;
        }

        if ( type == MapType::eHeight ) {
            const std::lock_guard lock{ mHeightImageMutex };
            mHeightImage.Reset();
            mHeightImagePath = {};
        }

        mTextures.erase( type );
        mStreamedTextures[type] = { asset::AssetRef<asset::Texture>{ path }, {} };
        BumpRevision();
    }

    auto SurfaceMaterial::RemoveTexture( const MapType type ) -> void {
        const bool removedReference{ mStreamedTextures.erase( type ) != 0 };

        if ( mTextures.erase( type ) || removedReference ) {
            BumpRevision();
        }
    }

    auto SurfaceMaterial::UseTexture( const MapType type, const bool use ) -> void {
        if ( !IsValidMap( type ) || mUseTextures[GetMapIndex( type )] == use ) {
            return;
        }

        mUseTextures[GetMapIndex( type )] = use;
        BumpRevision();
    }

    auto SurfaceMaterial::UpdateTextureResidency( const bool wanted ) -> void {
        const auto now{ std::chrono::steady_clock::now() };

        if ( wanted ) {
            mLastTextureUse = now;
        }

        for ( auto &[type, binding]: mStreamedTextures ) {
            if ( !wanted ) {
                if ( now - mLastTextureUse >= kTextureResidencyDelay ) {
                    binding.mRequest = {};

                    if ( mTextures.erase( type ) ) {
                        BumpRevision();
                    }
                }

                continue;
            }

            if ( binding.mRequest.GetState() == asset::AssetState::eUnloaded ) {
                binding.mRequest = asset::AssetRegistryService::Get()->Load<asset::Texture>( GetTextureLoad( type, binding.mReference.GetPath() ) );
            }

            const auto asset{ binding.mRequest.GetIfReady() };
            auto ready{ asset ? asset->GetResource() : renderer::rhi::TextureHandle{} };

            if ( ready && GetTexture( type ) != ready ) {
                mTextures[type] = eastl::move( ready );
                BumpRevision();
            }
        }
    }

    auto SurfaceMaterial::RequestTextures( const u32 size ) -> void {
        for ( auto &[type, binding]: mStreamedTextures ) {
            if ( !IsTextureUsed( type ) ) {
                continue;
            }

            if ( auto texture{ binding.mRequest.GetIfReady() } ) {
                texture->Request( size );
            }
        }
    }

    auto SurfaceMaterial::HasStreamedTextures() const -> bool {
        return !mStreamedTextures.empty();
    }

    auto SurfaceMaterial::GetTextureFadeSize( const MapType type ) const -> f32 {
        const auto found{ mStreamedTextures.find( type ) };
        const auto texture{ found != mStreamedTextures.end() ? found->second.mRequest.GetIfReady() : Ref<asset::Texture>{} };

        return texture ? texture->GetFadeSize() : 0.0f;
    }

    auto SurfaceMaterial::GetMissingTextureLevels() const -> eastl::optional<u32> {
        eastl::optional<u32> missing{};

        for ( const auto &[type, binding]: mStreamedTextures ) {
            const auto texture{ IsTextureUsed( type ) ? binding.mRequest.GetIfReady() : Ref<asset::Texture>{} };

            if ( texture && texture->IsStreamed() ) {
                const auto first{ texture->GetFirstLevel() };
                const auto wanted{ eastl::min( first, texture->FindLevel( texture->GetRequestedSize() ) ) };
                missing = eastl::max( missing.value_or( 0 ), first - wanted );
            }
        }

        return missing;
    }

    auto SurfaceMaterial::HasTexture( const MapType type ) const -> bool {
        return mTextures.contains( type );
    }

    auto SurfaceMaterial::IsTextureUsed( const MapType type ) const -> bool {
        return IsValidMap( type ) && mUseTextures[GetMapIndex( type )];
    }

    auto SurfaceMaterial::GetTexture( const MapType type ) const -> renderer::rhi::TextureHandle {
        if ( const auto found{ mTextures.find( type ) }; found != mTextures.end() ) {
            return found->second;
        }

        return renderer::rhi::TextureHandle::CreateEmpty();
    }

    auto SurfaceMaterial::GetTexturePath( const MapType type ) const -> filesystem::Path {
        if ( const auto found{ mStreamedTextures.find( type ) }; found != mStreamedTextures.end() ) {
            return found->second.mReference.GetPath();
        }

        return {};
    }

    auto SurfaceMaterial::SetUvSet( const MapType type, const i32 set ) -> void {
        if ( IsValidMap( type ) ) {
            Assign( mUvSets[GetMapIndex( type )], glm::clamp( set, 0, 1 ) );
        }
    }

    auto SurfaceMaterial::GetUvSet( const MapType type ) const -> i32 {
        return IsValidMap( type ) ? mUvSets[GetMapIndex( type )] : 0;
    }

    auto SurfaceMaterial::SetUvTransform( const float4 &transform ) -> void {
        Assign( mUvTransform, transform );
    }

    auto SurfaceMaterial::GetUvTransform() const -> const float4 & {
        return mUvTransform;
    }

    auto SurfaceMaterial::SetTextureTransform( const MapType type, const TextureTransform &transform ) -> void {
        if ( !IsValidMap( type ) ) {
            return;
        }

        auto &current{ mTextureTransforms[GetMapIndex( type )] };

        if ( current.mOffset == transform.mOffset && current.mScale == transform.mScale && current.mRotation == transform.mRotation ) {
            return;
        }

        current = transform;
        BumpRevision();
    }

    auto SurfaceMaterial::GetTextureTransform( const MapType type ) const -> const TextureTransform & {
        static const TextureTransform identity{};
        return IsValidMap( type ) ? mTextureTransforms[GetMapIndex( type )] : identity;
    }

    auto GetTextureTransformRows( const TextureTransform &transform ) -> eastl::array<float4, 2> {
        const f32 cosine{ std::cos( transform.mRotation ) };
        const f32 sine{ std::sin( transform.mRotation ) };
        // glTF applies scale, then rotation about the origin, then translation.
        // Affine rows are shared by raster, ray gradients and thumbnails.
        return { float4{ cosine * transform.mScale.x, -sine * transform.mScale.y, transform.mOffset.x, 0.0f },
            float4{ sine * transform.mScale.x, cosine * transform.mScale.y, transform.mOffset.y, 0.0f } };
    }

    auto SurfaceMaterial::GetTextureTransformRows( const MapType type ) const -> eastl::array<float4, 2> {
        return material::GetTextureTransformRows( GetTextureTransform( type ) );
    }

    auto SurfaceMaterial::GetFeatures() const -> u32 {
        // A weight a texture or the graph drives can rise above its stored value anywhere.
        const auto textured{ [&]( const MapType type, const u32 feature ) {
            return IsTextureUsed( type ) && ( HasTexture( type ) || !GetTexturePath( type ).IsEmpty() ) ? feature : 0u;
        } };

        u32 driven{};
        driven |= textured( MapType::eMetalnessRoughness, kOpenPbrFeatureMetal );
        driven |= textured( MapType::eMetalness, kOpenPbrFeatureMetal );
        driven |= textured( MapType::eCoatWeight, kOpenPbrFeatureCoat );
        driven |= textured( MapType::eTransmissionWeight, kOpenPbrFeatureTransmission );
        driven |= textured( MapType::eEmission, kOpenPbrFeatureEmission );

        if ( mGraph.IsAuthored() ) {
            const auto &program{ mGraph.GetProgram() };
            driven |= program.IsConnected( MaterialGraphOutput::eMetallic ) ? kOpenPbrFeatureMetal : 0u;
            driven |= program.IsConnected( MaterialGraphOutput::eCoatWeight ) ? kOpenPbrFeatureCoat : 0u;
            driven |= program.IsConnected( MaterialGraphOutput::eFuzzWeight ) ? kOpenPbrFeatureFuzz : 0u;
            driven |= program.IsConnected( MaterialGraphOutput::eTransmissionWeight ) ? kOpenPbrFeatureTransmission : 0u;
            driven |= program.IsConnected( MaterialGraphOutput::eSubsurfaceWeight ) ? kOpenPbrFeatureSubsurface : 0u;
            driven |= program.IsConnected( MaterialGraphOutput::eThinFilmWeight ) ? kOpenPbrFeatureThinFilm : 0u;
            driven |= program.IsConnected( MaterialGraphOutput::eEmissionStrength ) ? kOpenPbrFeatureEmission : 0u;
            driven |= program.IsConnected( MaterialGraphOutput::eOpacity ) ? kOpenPbrFeatureCutout : 0u;
        }

        return GetOpenPbrFeatures( mOpenPbr, driven ) | ( mIsTransmissionTinted ? kOpenPbrFeatureTintedTransmission : 0u );
    }

    // ===============================
    // Serialization
    // ===============================

    MKT_NODISCARD static auto WriteFloat3( const float3 &value ) -> yaml::Node {
        yaml::Node node{};
        node.SetStyle( yaml::NodeStyle::eFlow );

        for ( u32 channel{}; channel < 3; ++channel ) {
            node.push_back( value[channel] );
        }

        return node;
    }

    static auto ReadFloat3( const yaml::Node &node, float3 &value ) -> void {
        if ( node && node.IsSequence() && node.size() == 3 ) {
            value = float3{ node[0].as<f32>(), node[1].as<f32>(), node[2].as<f32>() };
        }
    }

    auto SurfaceMaterial::SerializeProperties( const bool includeGraph ) const -> yaml::Node {
        MKT_BEGIN_PROFILER();

        yaml::Node node{};
        node["Name"] = GetName().c_str();
        node["Model"] = kModelNames[static_cast<usize>( mModel )];
        node["OpenPBR"] = SerializeOpenPbr( mOpenPbr );

        node["Conductor"]["Measured"] = mConductor.mEnabled;
        node["Conductor"]["Eta"] = WriteFloat3( mConductor.mEta );
        node["Conductor"]["K"] = WriteFloat3( mConductor.mK );

        auto surface{ node["Surface"] };
        surface["AlphaMode"] = kAlphaModeNames[static_cast<usize>( mAlphaMode )];
        surface["AlphaCutoff"] = mAlphaCutoff;
        surface["DoubleSided"] = mDoubleSided;
        surface["DrawnAfterDepthOfField"] = mDrawnAfterDepthOfField;
        surface["NormalScale"] = mNormalScale;
        surface["CoatNormalScale"] = mCoatNormalScale;
        surface["OcclusionStrength"] = mOcclusionStrength;
        surface["DecalChannels"] = mDecalChannels;
        surface["ReceivesWeather"] = mIsWeatherReceiver;
        surface["Porosity"] = mPorosity;
        surface["Bloom"] = mBloom;

        if ( mEmissionFollowsExposure ) {
            surface["EmissionFollowsExposure"] = true;
        }

        if ( mIsTransmissionTinted ) {
            surface["TransmissionTinted"] = true;
        }

        if ( mHasHardPixels ) {
            surface["HardPixels"] = true;
        }

        surface["HeightMapping"]["Mode"] = static_cast<u32>( mHeightMapping.mMode );
        surface["HeightMapping"]["Scale"] = mHeightMapping.mScale;
        surface["HeightMapping"]["Midlevel"] = mHeightMapping.mMidlevel;
        surface["HeightMapping"]["Steps"] = mHeightMapping.mSteps;
        surface["Checkerboard"]["Enabled"] = mCheckerboard.mEnabled;
        surface["Checkerboard"]["CellSize"] = mCheckerboard.mCellSize;
        surface["Checkerboard"]["ColorA"] = WriteFloat3( mCheckerboard.mColorA );
        surface["Checkerboard"]["ColorB"] = WriteFloat3( mCheckerboard.mColorB );
        surface["Checkerboard"]["Offset"] = WriteFloat3( mCheckerboard.mOffset );
        surface["Checkerboard"]["LineWidth"] = mCheckerboard.mLineWidth;

        if ( mCheckerboard.mHasSmallSquares ) {
            surface["Checkerboard"]["SmallSquares"] = true;
        }

        surface["FoliageWind"]["Enabled"] = mFoliageWind.mEnabled;
        surface["FoliageWind"]["Height"] = mFoliageWind.mHeight;
        surface["FoliageWind"]["RootHeight"] = mFoliageWind.mRootHeight;
        surface["FoliageWind"]["TrunkBend"] = mFoliageWind.mTrunkBend;
        surface["FoliageWind"]["BranchMotion"] = mFoliageWind.mBranchMotion;
        surface["FoliageWind"]["LeafFlutter"] = mFoliageWind.mLeafFlutter;
        surface["FoliageWind"]["Frequency"] = mFoliageWind.mFrequency;
        surface["UvTransform"].SetStyle( yaml::NodeStyle::eFlow );

        for ( u32 component{}; component < 4; ++component ) {
            surface["UvTransform"].push_back( mUvTransform[component] );
        }

        auto raster{ node["Raster"] };
        raster["ToonThreshold"] = mShading.mToonThreshold;
        raster["ToonSoftness"] = mShading.mToonSoftness;
        raster["CellBands"] = mShading.mCellBands;
        raster["ContourColor"] = WriteFloat3( mShading.mContourColor );
        raster["ContourWidth"] = mShading.mContourWidth;
        raster["Subsurface"]["Strength"] = mSubsurface.mStrength;
        raster["Subsurface"]["LightThrough"] = mSubsurface.mTranslucency;
        raster["Subsurface"]["ThicknessMetres"] = mSubsurface.mThickness;

        if ( mModel == SurfaceModel::eAnime || HasAnimeSettings() ) {
            node["Anime"] = SerializeAnimeSettings( mAnime );
        }

        // Every role with a texture, or with a transform or UV set worth keeping.
        for ( usize index{}; index < kMapTypeCount; ++index ) {
            const auto type{ static_cast<MapType>( index ) };
            const auto path{ GetTexturePath( type ) };
            const bool present{ HasTexture( type ) || !path.IsEmpty() };
            const auto &transform{ mTextureTransforms[index] };
            const bool transformed{ transform.mOffset != float2{} || transform.mScale != float2{ 1.0f } || transform.mRotation != 0.0f };

            if ( !present && !transformed && mUvSets[index] == 0 && mUseTextures[index] ) {
                continue;
            }

            yaml::Node texture{};
            texture["Role"] = kMapTypeNames[index];
            texture["Used"] = static_cast<bool>( mUseTextures[index] );
            texture["UVSet"] = mUvSets[index];

            if ( !path.IsEmpty() || !includeGraph ) {
                texture["TexturePath"] = path.GetC_Str();
            }

            if ( transformed ) {
                texture["Offset"].push_back( transform.mOffset.x );
                texture["Offset"].push_back( transform.mOffset.y );
                texture["Scale"].push_back( transform.mScale.x );
                texture["Scale"].push_back( transform.mScale.y );
                texture["Rotation"] = transform.mRotation;
            }

            node["Textures"].push_back( texture );
        }

        if ( includeGraph && mGraph.IsAuthored() ) {
            node["Graph"] = mGraph.Serialize();
        }

        node["ColorGradient"] = SerializeColorGradient( mColorGradient );
        return node;
    }

    auto SurfaceMaterial::RestoreProperties( const yaml::Node &node ) -> void {
        MKT_BEGIN_PROFILER();

        if ( node["Name"] ) {
            SetName( node["Name"].as<std::string>().c_str() );
        }

        if ( node["Model"] ) {
            SetModel( static_cast<SurfaceModel>( FindName( kModelNames, node["Model"].as<std::string>(), 0 ) ) );
        }

        SetOpenPbr( DeserializeOpenPbr( node["OpenPBR"] ) );
        SetAnime( DeserializeAnimeSettings( node["Anime"] ) );

        if ( const auto conductor{ node["Conductor"] } ) {
            MeasuredConductor value{ mConductor };
            value.mEnabled = conductor["Measured"].as<bool>( false );
            ReadFloat3( conductor["Eta"], value.mEta );
            ReadFloat3( conductor["K"], value.mK );
            SetConductor( value );
        }

        if ( const auto surface{ node["Surface"] } ) {
            if ( surface["AlphaMode"] ) {
                SetAlphaMode( static_cast<AlphaMode>( FindName( kAlphaModeNames, surface["AlphaMode"].as<std::string>(), 0 ) ) );
            }

            SetAlphaCutoff( surface["AlphaCutoff"].as<f32>( mAlphaCutoff ) );
            SetDoubleSided( surface["DoubleSided"].as<bool>( mDoubleSided ) );
            SetDrawnAfterDepthOfField( surface["DrawnAfterDepthOfField"].as<bool>( mDrawnAfterDepthOfField ) );
            SetNormalScale( surface["NormalScale"].as<f32>( mNormalScale ) );
            SetCoatNormalScale( surface["CoatNormalScale"].as<f32>( mCoatNormalScale ) );
            SetOcclusionStrength( surface["OcclusionStrength"].as<f32>( mOcclusionStrength ) );
            SetDecalChannels( surface["DecalChannels"].as<u32>( mDecalChannels ) );
            SetIsWeatherReceiver( surface["ReceivesWeather"].as<bool>( mIsWeatherReceiver ) );
            SetPorosity( surface["Porosity"].as<f32>( mPorosity ) );
            EnableBloom( surface["Bloom"].as<bool>( mBloom ) );
            SetEmissionFollowsExposure( surface["EmissionFollowsExposure"].as<bool>( false ) );
            SetTransmissionTinted( surface["TransmissionTinted"].as<bool>( false ) );
            SetHardPixels( surface["HardPixels"].as<bool>( false ) );

            if ( const auto height{ surface["HeightMapping"] } ) {
                HeightMappingSettings value{ mHeightMapping };
                value.mMode = static_cast<HeightMappingMode>( height["Mode"].as<u32>( static_cast<u32>( value.mMode ) ) );
                value.mScale = height["Scale"].as<f32>( value.mScale );
                value.mMidlevel = height["Midlevel"].as<f32>( value.mMidlevel );
                value.mSteps = height["Steps"].as<u32>( value.mSteps );
                SetHeightMapping( value );
            }

            if ( const auto checker{ surface["Checkerboard"] } ) {
                CheckerboardSettings value{ mCheckerboard };
                value.mEnabled = checker["Enabled"].as<bool>( value.mEnabled );
                value.mCellSize = checker["CellSize"].as<f32>( value.mCellSize );
                ReadFloat3( checker["ColorA"], value.mColorA );
                ReadFloat3( checker["ColorB"], value.mColorB );
                ReadFloat3( checker["Offset"], value.mOffset );
                value.mLineWidth = checker["LineWidth"].as<f32>( value.mLineWidth );
                value.mHasSmallSquares = checker["SmallSquares"].as<bool>( false );
                SetCheckerboard( value );
            }

            if ( const auto wind{ surface["FoliageWind"] } ) {
                FoliageWindSettings value{ mFoliageWind };
                value.mEnabled = wind["Enabled"].as<bool>( value.mEnabled );
                value.mHeight = wind["Height"].as<f32>( value.mHeight );
                value.mRootHeight = wind["RootHeight"].as<f32>( value.mRootHeight );
                value.mTrunkBend = wind["TrunkBend"].as<f32>( value.mTrunkBend );
                value.mBranchMotion = wind["BranchMotion"].as<f32>( value.mBranchMotion );
                value.mLeafFlutter = wind["LeafFlutter"].as<f32>( value.mLeafFlutter );
                value.mFrequency = wind["Frequency"].as<f32>( value.mFrequency );
                SetFoliageWind( value );
            }

            if ( const auto uv{ surface["UvTransform"] }; uv && uv.IsSequence() && uv.size() == 4 ) {
                SetUvTransform( float4{ uv[0].as<f32>(), uv[1].as<f32>(), uv[2].as<f32>(), uv[3].as<f32>() } );
            }
        }

        if ( const auto raster{ node["Raster"] } ) {
            SurfaceShadingSettings shading{ mShading };
            shading.mToonThreshold = raster["ToonThreshold"].as<f32>( shading.mToonThreshold );
            shading.mToonSoftness = raster["ToonSoftness"].as<f32>( shading.mToonSoftness );
            shading.mCellBands = raster["CellBands"].as<i32>( shading.mCellBands );
            ReadFloat3( raster["ContourColor"], shading.mContourColor );
            shading.mContourWidth = raster["ContourWidth"].as<f32>( shading.mContourWidth );
            SetShading( shading );

            if ( const auto subsurface{ raster["Subsurface"] } ) {
                SubsurfaceSettings value{ mSubsurface };
                value.mStrength = subsurface["Strength"].as<f32>( value.mStrength );
                value.mTranslucency = subsurface["LightThrough"].as<f32>( value.mTranslucency );
                value.mThickness = subsurface["ThicknessMetres"].as<f32>( value.mThickness );
                SetSubsurface( value );
            }
        }

        // Restore references without eagerly loading streamed textures.
        if ( const auto textures{ node["Textures"] } ) {
            if ( !textures.IsSequence() ) {
                MKT_THROW_RUNTIME_ERROR( "Material textures must be a sequence." );
            }

            for ( const auto &entry: textures ) {
                const auto type{ GetMapTypeFromName( entry["Role"].as<std::string>( "" ).c_str() ) };

                if ( type == MapType::eInvalid ) {
                    MKT_THROW_RUNTIME_ERROR( "Unknown material texture role." );
                }

                UseTexture( type, entry["Used"].as<bool>( true ) );
                SetUvSet( type, entry["UVSet"].as<i32>( 0 ) );

                TextureTransform transform{};
                if ( const auto offset{ entry["Offset"] }; offset && offset.size() == 2 ) {
                    transform.mOffset = float2{ offset[0].as<f32>(), offset[1].as<f32>() };
                }
                if ( const auto scale{ entry["Scale"] }; scale && scale.size() == 2 ) {
                    transform.mScale = float2{ scale[0].as<f32>(), scale[1].as<f32>() };
                }
                transform.mRotation = entry["Rotation"].as<f32>( 0.0f );
                SetTextureTransform( type, transform );

                const auto path{ entry["TexturePath"].as<std::string>( "" ) };

                if ( path.empty() ) {
                    continue;
                }

                const filesystem::Path file{ path.c_str() };

                if ( !file.Exists() ) {
                    MKT_THROW_RUNTIME_ERROR( string::Format( "Material '{}' texture ( {} ) could not be found: {}",
                        GetName(), GetMapTypeName( type ), file.GetC_Str() ) );
                }

                SetTextureReference( type, file );
            }
        }

        if ( node["Graph"] ) {
            GetGraph()->Deserialize( node["Graph"] );
        }

        SetColorGradient( DeserializeColorGradient( node["ColorGradient"], mColorGradient ) );
    }

    auto SurfaceMaterial::IsSaved( const filesystem::Path &filename ) const -> bool {
        // Nodes of a graph can move without a new revision.
        if ( !mSaved || mSaved->mRevision != GetRevision() || mGraph.IsAuthored() || mSourcePath != filename.ToAbsolute() ) {
            return false;
        }

        std::error_code error{};
        return std::filesystem::last_write_time( filename.GetPathTyped<std::filesystem::path>(), error ) == mSaved->mTime && !error;
    }

    auto SurfaceMaterial::Serialize( const filesystem::Path &filename ) const -> void {
        // A large scene has thousands of materials, and all of them are asked at each save.
        if ( IsSaved( filename ) ) {
            return;
        }

        // File assets need persistent image paths; model-owned embedded images must be exported first.
        for ( usize index{}; index < kMapTypeCount; ++index ) {
            const auto type{ static_cast<MapType>( index ) };

            if ( GetTexture( type ) && GetTexturePath( type ).IsEmpty() ) {
                MKT_THROW_RUNTIME_ERROR( "Save the material's embedded texture to an image file first." );
            }
        }

        MKT_BEGIN_PROFILER();

        yaml::Node root{};
        root["Version"] = kSurfaceMaterialVersion;
        root["Type"] = "SurfaceMaterial";
        root["Name"] = GetName().c_str();
        root["Material"] = SerializeProperties();

        // Texture paths in a file are relative to it; in memory they're absolute.
        graph::RelativizeMaterialPaths( root["Material"], filename.ToAbsolute().GetPathTyped<std::filesystem::path>().parent_path() );

        yaml::Emitter emitter{};
        emitter << root;

        if ( !emitter.good() ) {
            MKT_THROW_RUNTIME_ERROR( "Could not encode material." );
        }

        // Unchanged materials are left alone, so their files keep their time.
        ( void )filesystem::WriteTextIfChanged( filename, emitter.c_str() );
        mSourcePath = filename.ToAbsolute();

        std::error_code error{};
        const auto time{ std::filesystem::last_write_time( filename.GetPathTyped<std::filesystem::path>(), error ) };
        mSaved = error ? eastl::optional<SavedFile>{} : SavedFile{ .mTime = time, .mRevision = GetRevision() };
    }

    auto SurfaceMaterial::Serialize( filesystem::FileHandle file ) const -> void {
        if ( !file ) {
            MKT_THROW_INVALID_ARGUMENT( "Material file is null." );
        }

        Serialize( file->GetPath() );
        file->UpdateContentsFromDisk();
    }

    auto SurfaceMaterial::Deserialize( const filesystem::Path &filename ) -> void {
        Deserialize( filesystem::FileHandle::New( filename ) );
    }

    auto SurfaceMaterial::Deserialize( filesystem::FileHandle file ) -> void {
        if ( !file ) {
            MKT_THROW_INVALID_ARGUMENT( "Material file is null." );
        }

        MKT_BEGIN_PROFILER();

        auto root{ core::YamlParser::Parse( file->GetContentsString() ) };

        if ( !root.IsMap() || root["Type"].as<std::string>( "" ) != "SurfaceMaterial" || !root["Material"].IsMap() ) {
            MKT_THROW_RUNTIME_ERROR( "Not a surface material file." );
        }

        if ( root["Version"].as<i32>( 0 ) != kSurfaceMaterialVersion ) {
            MKT_THROW_RUNTIME_ERROR( "Old surface material file: migrate it to OpenPBR ( version 3 ) first." );
        }

        graph::ResolveMaterialPaths( root["Material"], file->GetDirectory().GetPathTyped<std::filesystem::path>() );

        // Restore into a candidate so malformed properties leave this material unchanged.
        SurfaceMaterial candidate{ root["Name"].as<std::string>( "Material" ).c_str() };
        candidate.RestoreProperties( root["Material"] );
        candidate.SetName( root["Name"].as<std::string>( "Material" ).c_str() );

        AssignFrom( eastl::move( candidate ) );
        mSourcePath = file->GetPath();
        BumpRevision();
    }

    auto SurfaceMaterial::AssignFrom( SurfaceMaterial &&other ) -> void {
        mName = eastl::move( other.mName );
        mGraph = eastl::move( other.mGraph );
        mOpenPbr = other.mOpenPbr;
        mModel = other.mModel;
        mShading = other.mShading;
        mAnime = other.mAnime;
        mConductor = other.mConductor;
        mSubsurface = other.mSubsurface;
        mAlphaMode = other.mAlphaMode;
        mAlphaCutoff = other.mAlphaCutoff;
        mDoubleSided = other.mDoubleSided;
        mDrawnAfterDepthOfField = other.mDrawnAfterDepthOfField;
        mNormalScale = other.mNormalScale;
        mCoatNormalScale = other.mCoatNormalScale;
        mOcclusionStrength = other.mOcclusionStrength;
        mCheckerboard = other.mCheckerboard;
        mFoliageWind = other.mFoliageWind;
        mHeightMapping = other.mHeightMapping;
        mColorGradient = other.mColorGradient;
        mDecalChannels = other.mDecalChannels;
        mIsWeatherReceiver = other.mIsWeatherReceiver;
        mPorosity = other.mPorosity;
        mBloom = other.mBloom;
        mEmissionFollowsExposure = other.mEmissionFollowsExposure;
        mIsTransmissionTinted = other.mIsTransmissionTinted;
        mHasHardPixels = other.mHasHardPixels;
        mUvTransform = other.mUvTransform;
        mTextureTransforms = other.mTextureTransforms;
        mUvSets = other.mUvSets;
        mStreamedTextures = eastl::move( other.mStreamedTextures );
        mTextures = eastl::move( other.mTextures );
        mUseTextures = other.mUseTextures;
    }

    auto SurfaceMaterial::CaptureSnapshot() const -> eastl::string {
        const auto text{ core::YamlParser::Write( SerializeProperties() ) };
        return { text.data(), text.size() };
    }

    auto SurfaceMaterial::RestoreSnapshot( const eastl::string_view snapshot ) -> void {
        RestoreProperties( core::YamlParser::Parse( std::string{ snapshot.data(), snapshot.size() } ) );
    }

    auto SurfaceMaterial::GetSharingKey() const -> eastl::string {
        for ( usize index{}; index < kMapTypeCount; ++index ) {
            const auto type{ static_cast<MapType>( index ) };

            if ( GetTexture( type ) && GetTexturePath( type ).IsEmpty() ) {
                return {};
            }
        }

        // The properties hold each texture's absolute path. The name is left out: copies imported
        // under different names still look the same.
        auto properties{ SerializeProperties() };
        ( void )properties.remove( "Name" );

        const auto text{ core::YamlParser::Write( properties ) };
        return { text.data(), text.size() };
    }
}// namespace mikoto::material
