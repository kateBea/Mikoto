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
#include <glm/gtc/packing.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Material/SurfaceMaterial.hh>

#include <Renderer/Core/LightUnits.hh>
#include <Renderer/Core/MeshMaterialInfo.hh>

namespace mikoto::renderer {

    // A subsurface profile scaled beyond this shows no more back-lit transmission.
    static constexpr core::f32 kTransmissionFullScale{ 10.0f };

    /** @brief Beer-Lambert attenuation from the same near/far profile; no shadow-depth approximation. */
    MKT_NODISCARD static auto BuildSubsurfaceTransmission( const material::SubsurfaceSettings &settings ) -> core::float3 {
        // Artist-authored thickness, as in the reference's SSSSTransmission.hlsl.
        // This is independent of mesh dimensions; it is not inferred from shadow maps.
        const core::float3 distance{ glm::mix( settings.mFar, settings.mNear, settings.mNearWeight ) * settings.mScatterScale };
        const core::float3 attenuation{ glm::exp( -settings.mThickness / glm::max( distance, core::float3{ 0.0001f } ) ) };
        return attenuation * settings.mTranslucency * glm::clamp( settings.mScatterScale / kTransmissionFullScale, 0.0f, 1.0f );
    }

    // OpenPBR's parameters, in the record's OpenPBR lanes.
    static auto PackOpenPbr( const material::OpenPbrParameters &p, MeshMaterialInfo &info ) -> void {
        info.mBaseColorWeight = { p.mBase.mColor, p.mBase.mWeight };
        info.mSpecularColorWeight = { p.mSpecular.mColor, p.mSpecular.mWeight };
        info.mEmission = { material::GetOpenPbrEmissionRadiance( p ), p.mGeometry.mOpacity };
        info.mSurface = { p.mBase.mMetalness, p.mSpecular.mRoughness, p.mSpecular.mIor, p.mBase.mDiffuseRoughness };

        info.mCoatColorWeight = { p.mCoat.mColor, p.mCoat.mWeight };
        info.mCoat.x = p.mCoat.mRoughness;
        info.mCoat.y = p.mCoat.mIor;
        info.mCoat.z = p.mCoat.mDarkening;
        info.mFuzzColorWeight = { p.mFuzz.mColor, p.mFuzz.mWeight };
        info.mFuzzFilm = { p.mFuzz.mRoughness, p.mThinFilm.mWeight, p.mThinFilm.mThickness, p.mThinFilm.mIor };
        info.mAnisotropy = { p.mSpecular.mRoughnessAnisotropy, p.mSpecular.mAnisotropyRotation, p.mCoat.mRoughnessAnisotropy,
            p.mCoat.mAnisotropyRotation };

        info.mTransmissionColorWeight = { p.mTransmission.mColor, p.mTransmission.mWeight };
        info.mTransmission = { p.mTransmission.mDepth, p.mTransmission.mScatterAnisotropy, p.mTransmission.mDispersionScale,
            p.mTransmission.mDispersionAbbeNumber };
        info.mTransmissionScatter = { p.mTransmission.mScatter, p.mGeometry.mThinWalled ? 1.0f : 0.0f };
        info.mSubsurfaceColorWeight = { p.mSubsurface.mColor, p.mSubsurface.mWeight };
        info.mSubsurfaceRadius = { p.mSubsurface.mRadius * p.mSubsurface.mRadiusScale, p.mSubsurface.mScatterAnisotropy };
    }

    // The raster looks: toon and cell shading, the contour, and screen-space subsurface.
    static auto PackRaster( const material::SurfaceMaterial &source, MeshMaterialInfo &info ) -> void {
        const auto &shading{ source.GetShading() };
        const auto &subsurface{ source.GetSubsurface() };

        info.mStylized = { shading.mToonThreshold, shading.mToonSoftness, core::as<core::f32>( shading.mCellBands ), shading.mContourWidth };
        info.mContourColor = { shading.mContourColor, 0.0f };
        info.mScreenSubsurface = { subsurface.mScatterScale, subsurface.mStrength, subsurface.mOpacity, subsurface.mDepthRejection };
        info.mScreenTransmission = { BuildSubsurfaceTransmission( subsurface ), core::as<core::f32>( subsurface.mSamples ) };
    }

    auto PackMaterialInfo( const material::SurfaceMaterial &source ) -> MeshMaterialInfo {
        MeshMaterialInfo info{};

        PackOpenPbr( source.GetOpenPbr(), info );
        PackRaster( source, info );

        const auto &conductor{ source.GetConductor() };
        info.mConductorEta = { conductor.mEta, conductor.mEnabled ? 1.0f : 0.0f };
        info.mConductorK = { conductor.mK, 0.0f };

        info.mFlags.x = core::as<core::u32>( source.GetModel() );
        info.mFlags.y = ( source.IsDoubleSided() ? kMaterialDoubleSidedBit : 0u ) | ( source.IsBloomy() ? kMaterialBloomBit : 0u ) |
                        ( source.IsTransparent() && source.IsDrawnAfterDepthOfField() ? kMaterialAfterDepthOfFieldBit : 0u ) |
                        ( material::kDecalChannelsAll & ~source.GetDecalChannels() ) << kMaterialDecalRefusedShift;
        info.mFlags.w = source.GetFeatures();

        info.mAlphaMode = core::as<core::u32>( source.GetAlphaMode() );
        info.mAlphaCutoff = source.GetAlphaCutoff();
        info.mNormalScale = source.GetNormalScale();
        info.mCoat.w = source.GetCoatNormalScale();
        info.mOcclusionStrength = source.GetOcclusionStrength();
        info.mUvTransform = source.GetUvTransform();

        for ( core::usize index{}; index < material::kMapTypeCount; ++index ) {
            const auto map{ core::as<material::MapType>( index ) };
            const auto rows{ source.GetTextureTransformRows( map ) };

            info.mTextureTransforms[index * 2] = rows[0];
            info.mTextureTransforms[index * 2 + 1] = rows[1];
            info.mUvSets |= source.GetUvSet( map ) != 0 ? 1u << index : 0u;
        }

        info.mColorGradient = source.GetColorGradient();

        // Height mapping and procedural tint
        const auto &height{ source.GetHeightMapping() };
        info.mHeightMapping = { height.mScale, height.mMidlevel, core::as<core::f32>( height.mMode ), core::as<core::f32>( height.mSteps ) };

        const auto &checker{ source.GetCheckerboard() };
        info.mCheckerboardColorA = { checker.mColorA, checker.mEnabled ? 1.0f : 0.0f };
        info.mCheckerboardColorB = { checker.mColorB, checker.mCellSize };
        info.mCheckerboardOffset = { checker.mOffset, 0.0f };

        return info;
    }

    // KHR_texture_transform rows of a map left untouched: u' = u, v' = v.
    static constexpr core::float4 kIdentityTransformRow0{ 1.0f, 0.0f, 0.0f, 0.0f };
    static constexpr core::float4 kIdentityTransformRow1{ 0.0f, 1.0f, 0.0f, 0.0f };

    static auto HasTextureTransforms( const MeshMaterialInfo &info ) -> bool {
        for ( core::usize row{}; row < info.mTextureTransforms.size(); row += 2 ) {
            if ( info.mTextureTransforms[row] != kIdentityTransformRow0 || info.mTextureTransforms[row + 1] != kIdentityTransformRow1 ) {
                return true;
            }
        }

        return false;
    }

    auto FinishMaterialInfo( MeshMaterialInfo &info ) -> void {
        using material::MaterialGraphOutput;
        const auto output{ []( MaterialGraphOutput socket ) -> core::u32 { return 1u << core::as<core::u32>( socket ); } };
        const bool graph{ info.mGraph.mProgram != 0 };
        info.mGraphOutputs = graph ? info.mGraph.mConnectedMask : 0u;

        // A graph sets a layer's weight per pixel, so a connected weight needs its section even at zero.
        const auto openPbr{ info.mFlags.w };
        const bool layers{ ( openPbr & ( material::kOpenPbrFeatureCoat | material::kOpenPbrFeatureFuzz | material::kOpenPbrFeatureThinFilm |
                                         material::kOpenPbrFeatureAnisotropy ) ) != 0 ||
                           ( info.mGraphOutputs & ( output( MaterialGraphOutput::eCoatWeight ) | output( MaterialGraphOutput::eCoatRoughness ) |
                                                    output( MaterialGraphOutput::eFuzzWeight ) | output( MaterialGraphOutput::eFuzzColor ) |
                                                    output( MaterialGraphOutput::eThinFilmWeight ) ) ) != 0 };
        const bool volume{ ( openPbr & ( material::kOpenPbrFeatureTransmission | material::kOpenPbrFeatureSubsurface |
                                         material::kOpenPbrFeatureDispersion | material::kOpenPbrFeatureThinWalled ) ) != 0 ||
                           ( info.mGraphOutputs & ( output( MaterialGraphOutput::eTransmissionWeight ) | output( MaterialGraphOutput::eSubsurfaceWeight ) ) ) != 0 ||
                           info.mConductorEta.w != 0.0f };
        const auto model{ core::as<material::SurfaceModel>( info.mFlags.x ) };
        const bool raster{ model == material::SurfaceModel::eToon || model == material::SurfaceModel::eCell ||
                           ( openPbr & material::kOpenPbrFeatureSubsurface ) != 0 };

        info.mFeatures = ( layers ? kMaterialFeatureLayers : 0u ) |
                         ( volume ? kMaterialFeatureVolume : 0u ) |
                         ( raster ? kMaterialFeatureRaster : 0u ) |
                         ( info.mCheckerboardColorA.w != 0.0f ? kMaterialFeatureCheckerboard : 0u ) |
                         ( HasTextureTransforms( info ) ? kMaterialFeatureTextureTransforms : 0u ) |
                         ( info.mColorGradient.mOptions.x != 0 ? kMaterialFeatureColorGradient : 0u ) |
                         ( graph ? kMaterialFeatureGraph : 0u ) |
                         ( ( info.mVideoDisplay[0] & kVideoDisplayEnabledBit ) != 0 ? kMaterialFeatureVideo : 0u );
    }

    auto ApplyVideoMaterial( MeshMaterialInfo &info, const VideoMaterialPacking &video ) -> void {
        using material::MapType;
        using material::VideoDisplayLook;
        using material::VideoOffState;
        using material::VideoOutputMode;

        const auto &material{ video.mMaterial };
        const bool emissive{ material.mMode != VideoOutputMode::eBaseColor };
        const bool baseColor{ material.mMode != VideoOutputMode::eEmissive };
        const bool frame{ video.mTexture != kInvalidTextureID };
        const bool offColor{ material.mOffState == VideoOffState::eOffColor };
        const core::float3 white{ 1.0f };
        const auto firstSet{ []( MeshMaterialInfo &record, MapType type ) { record.mUvSets &= ~( 1u << core::as<core::u32>( type ) ); } };

        // Full white emits the material's luminance in nits, in shader units.
        if ( emissive ) {
            const core::float3 color{ frame ? white : ( offColor ? material.mOffColor : core::float3{ 0.0f } ) };

            GetMaterialTexture( info, MapType::eEmission ) = frame ? video.mTexture : kInvalidTextureID;
            firstSet( info, MapType::eEmission );
            info.mEmission = { color * LuminanceToShader( glm::max( material.mLuminance, 0.0f ) ) * ( frame ? video.mFade : 1.0f ), info.mEmission.w };
            info.mFlags.y |= kMaterialBloomBit;
            info.mFlags.w |= material::kOpenPbrFeatureEmission;
        }

        // The picture replaces the base colour, so the surface's own lighting shades it.
        if ( baseColor && ( frame || offColor ) ) {
            GetMaterialTexture( info, MapType::eBaseColor ) = frame ? video.mTexture : kInvalidTextureID;
            firstSet( info, MapType::eBaseColor );
            info.mBaseColorWeight = { frame ? white : material.mOffColor, info.mBaseColorWeight.w };
        }

        // The pixel grid and the viewing angle are added where the screen is shaded.
        const bool grid{ ( material.mLook == VideoDisplayLook::eLcd || material.mLook == VideoDisplayLook::eLedWall ) && material.mLookStrength > 0.0f };
        const bool display{ frame && emissive && ( grid || material.mViewAngleFalloff > 0.0f ) };
        const auto look{ !grid ? 0u : material.mLook == VideoDisplayLook::eLedWall ? kVideoDisplayLookLed : kVideoDisplayLookLcd };

        info.mVideoDisplay[0] = display ? kVideoDisplayEnabledBit | ( look << kVideoDisplayLookShift ) : 0u;
        info.mVideoDisplay[1] = display ? glm::packHalf2x16( core::float2{ video.mSize } ) : 0u;
        info.mVideoDisplay[2] = display ? glm::packHalf2x16( core::float2{ glm::clamp( material.mLookStrength, 0.0f, 1.0f ), glm::clamp( material.mViewAngleFalloff, 0.0f, 1.0f ) } ) : 0u;
    }
}
