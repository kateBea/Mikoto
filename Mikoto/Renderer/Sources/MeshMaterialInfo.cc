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

    /** @brief Beer-Lambert attenuation from the same near/far profile; no shadow-depth approximation. */
    MKT_NODISCARD static auto BuildSubsurfaceTransmission( const material::SubsurfaceSettings &settings ) -> core::float3 {
        // Artist-authored thickness, as in the reference's SSSSTransmission.hlsl.
        // This is independent of mesh dimensions; it is not inferred from shadow maps.
        const core::float3 distance{ glm::mix( settings.mFar, settings.mNear, settings.mNearWeight ) * settings.mScatterScale };
        core::float3 result{};

        for ( core::i32 channel{}; channel < 3; ++channel ) {
            result[channel] = glm::exp( -settings.mThickness / glm::max( distance[channel], 0.0001f ) );
        }

        return result * settings.mTranslucency * glm::clamp( settings.mScatterScale / 10.0f, 0.0f, 1.0f );
    }

    // Raster lanes reused per shading model: dielectric, subsurface and the stylized
    // models each repurpose mSurfaceShading / mSubsurfaceColorOpacity.
    static auto PackRasterShading( const material::SurfaceMaterial &source, MeshMaterialInfo &info ) -> void {
        const auto model{ source.GetShadingModel() };
        const auto &subsurface{ source.GetSubsurface() };
        const auto &shading{ source.GetSurfaceShading() };

        info.mSubsurfaceColorOpacity = { subsurface.mColor, subsurface.mOpacity };
        info.mSubsurface = {
            subsurface.mScatterScale, subsurface.mStrength,
            core::as<core::f32>( model ),
            core::as<core::f32>( shading.mCellBands )
        };

        info.mSurfaceShading = {
            shading.mCoatWeight,
            shading.mCoatRoughness,
            shading.mToonThreshold,
            shading.mToonSoftness
        };

        if ( model == material::ShadingModel::eDielectric ) {
            const auto &dielectric{ source.GetDielectric() };

            info.mSurfaceShading = {
                dielectric.mIndexOfRefraction,
                dielectric.mTransmission,
                dielectric.mThickness,
                dielectric.mAttenuationDistance
            };
            info.mSubsurfaceColorOpacity = { dielectric.mAttenuationColor, 1.0f };
        }

        if ( model == material::ShadingModel::eSubsurfaceScattering ) {
            info.mSurfaceShading = {
                subsurface.mTranslucency,
                subsurface.mDepthRejection,
                core::as<core::f32>( subsurface.mSamples ),
                subsurface.mThickness
            };
            info.mSubsurfaceTransmission = { BuildSubsurfaceTransmission( subsurface ), 0.0f };
        }

        // SSS and stylized models are mutually exclusive; reuse this model-specific lane.
        if ( model == material::ShadingModel::eToonShading || model == material::ShadingModel::eCellShading ) {
            info.mSubsurfaceColorOpacity = { shading.mContourColor, shading.mContourWidth };
        }
    }

    // Path-traced optics in world units:
    //
    //   dielectric:  sigma_a = -ln( c ) / d   for attenuation colour c at distance d
    //   subsurface:  sigma = sigma_mm / units per millimetre
    //   conductor:   eta + i k, the complex index of refraction
    static auto PackOptics( const material::SurfaceMaterial &source, MeshMaterialInfo &info ) -> void {
        const auto model{ source.GetShadingModel() };

        info.mOpticalProperties.x = core::as<core::u32>( model );
        info.mOpticalProperties.w = source.IsDoubleSided() ? kMaterialDoubleSidedBit : 0u;
        info.mOpticalProperties.w |= ( material::kDecalChannelsAll & ~source.GetDecalChannels() ) << kMaterialDecalRefusedShift;

        if ( model == material::ShadingModel::eDielectric ) {
            const auto &optical{ source.GetDielectric() };

            info.mOpticalProperties.y = optical.mThinWalled;
            info.mOptical = { optical.mIndexOfRefraction, optical.mTransmission, optical.mThickness, source.GetLobes().mDispersion };
            info.mAbsorption = { -glm::log( optical.mAttenuationColor ) / optical.mAttenuationDistance, optical.mPhaseAnisotropy };
            info.mScattering = { optical.mScattering, 0.0f };
        }
        else if ( model == material::ShadingModel::eSubsurfaceScattering ) {
            const auto &optical{ source.GetSubsurface() };

            info.mOptical = { optical.mIndexOfRefraction, 1.0f, 0.0f, 0.0f };
            info.mAbsorption = { optical.mAbsorption / optical.mUnitsPerMillimeter, optical.mAnisotropy };
            info.mScattering = { optical.mScattering / optical.mUnitsPerMillimeter, 0.0f };
        }
        else if ( model == material::ShadingModel::eConductor ) {
            const auto &optical{ source.GetConductor() };

            info.mAbsorption = { optical.mEta, 0.0f };
            info.mScattering = { optical.mK, 0.0f };
        }
    }

    auto PackMaterialInfo( const material::SurfaceMaterial &source ) -> MeshMaterialInfo {
        MeshMaterialInfo info{};

        // Factors. Specular is RGB; its spare component carries the glossiness factor.
        info.mBaseColorFactor = source.GetBaseColorFactor();
        info.mEmissiveFactor = core::float4{ source.GetEmissiveFactor(), 1.0f };
        info.mEmissiveStrength = source.GetEmissiveStrength();
        info.mDiffuseFactor = source.GetDiffuseFactor();
        info.mSpecularFactor = core::float4{ core::float3{ source.GetSpecularFactor() }, source.GetGlossinessFactor() };
        info.mWorkflow = core::as<core::i32>( source.GetWorkflow() );
        info.mMetallicFactor = source.GetMetallicFactor();
        info.mRoughnessFactor = source.GetRoughnessFactor();
        info.mAlphaMask = core::as<core::f32>( source.GetAlphaMask() );
        info.mAlphaMaskCutoff = source.GetAlphaMaskCutoff();
        info.mIsBloomy = source.IsBloomy();

        // UV sets and transforms
        info.mBaseColorTextureSet = source.GetBaseColorTextureSet();
        info.mMetallicRoughnessTextureSet = source.GetMetallicRoughnessTextureSet();
        info.mSpecularGlossinessSet = source.GetSpecularGlossinessSet();
        info.mNormalTextureSet = source.GetNormalTextureSet();
        info.mOcclusionTextureSet = source.GetOcclusionTextureSet();
        info.mEmissiveTextureSet = source.GetEmissiveTextureSet();
        info.mClearCoatNormalTextureSet = source.GetClearCoatNormalTextureSet();
        info.mClearCoatNormalScale = source.GetClearCoatNormalScale();
        info.mNormalScale = source.GetNormalScale();
        info.mUvTransform = source.GetUvTransform();

        for ( core::usize map{}; map < core::as<core::usize>( material::MapType::eCount ); ++map ) {
            const auto rows{ source.GetTextureTransformRows( core::as<material::MapType>( map ) ) };

            info.mTextureTransforms[map * 2] = rows[0];
            info.mTextureTransforms[map * 2 + 1] = rows[1];
        }

        info.mColorGradient = source.GetColorGradient();

        // Height mapping and procedural tint
        const auto &height{ source.GetHeightMapping() };
        info.mHeightMapping = { height.mScale, height.mMidlevel, core::as<core::f32>( height.mMode ), core::as<core::f32>( height.mSteps ) };
        info.mHeightUVSet = height.mUVSet;

        const auto &checker{ source.GetCheckerboard() };
        info.mCheckerboardColorA = { checker.mColorA, checker.mEnabled ? 1.0f : 0.0f };
        info.mCheckerboardColorB = { checker.mColorB, checker.mCellSize };
        info.mCheckerboardOffset = { checker.mOffset, 0.0f };

        // glTF extensions
        const auto &iridescence{ source.GetIridescence() };
        info.mIridescence = { iridescence.mFactor, iridescence.mIOR, iridescence.mThicknessMinimum, iridescence.mThicknessMaximum };
        info.mIridescenceTextureInfo = { kInvalidTextureID, kInvalidTextureID, iridescence.mFactorTextureSet, iridescence.mThicknessTextureSet };

        const auto &sheen{ source.GetSheen() };
        info.mSheenColorRoughness = { sheen.mColorFactor, sheen.mRoughnessFactor };
        info.mSheenTextureInfo = { kInvalidTextureID, kInvalidTextureID, sheen.mColorTextureSet, sheen.mRoughnessTextureSet };
        info.mSheenOptions.x = sheen.mUseSimplerVisibilityTerm;

        const auto &specular{ source.GetSpecular() };
        info.mSpecularColorStrength = { specular.mColorFactor, specular.mFactor };
        info.mSpecularTextureInfo = { kInvalidTextureID, kInvalidTextureID, specular.mFactorTextureSet, specular.mColorTextureSet };
        info.mSpecularOptions.x = specular.mEnabled;

        const auto &lobes{ source.GetLobes() };
        info.mLobeShading = { lobes.mDiffuseRoughness, lobes.mAnisotropy, lobes.mAnisotropyRotation, lobes.mCoatDarkening };
        info.mCoatTint = { lobes.mCoatColor, lobes.mCoatIOR };

        PackRasterShading( source, info );
        PackOptics( source, info );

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
        const auto output{ []( material::MaterialGraphOutput socket ) -> core::u32 { return 1u << core::as<core::u32>( socket ); } };
        const bool graph{ info.mGraph.mProgram != 0 };
        info.mGraphOutputs = graph ? info.mGraph.mConnectedMask : 0u;

        // The graph scales sheen colour ( zero stays zero ) but sets the thin film's weight,
        // so a connected thin film needs the iridescence section even at factor 0.
        const bool sheen{ glm::any( glm::greaterThan( core::float3{ info.mSheenColorRoughness }, core::float3{ 0.0f } ) ) };
        const bool iridescence{ info.mIridescence.x > 0.0f || ( info.mGraphOutputs & output( material::MaterialGraphOutput::eThinFilmWeight ) ) != 0 };

        info.mFeatures = ( sheen ? kMaterialFeatureSheen : 0u ) |
                         ( info.mSpecularOptions.x != 0 ? kMaterialFeatureSpecular : 0u ) |
                         ( iridescence ? kMaterialFeatureIridescence : 0u ) |
                         ( info.mLobeShading != core::float4{ 0.0f } ? kMaterialFeatureLobes : 0u ) |
                         ( info.mCheckerboardColorA.w != 0.0f ? kMaterialFeatureCheckerboard : 0u ) |
                         ( HasTextureTransforms( info ) ? kMaterialFeatureTextureTransforms : 0u ) |
                         ( info.mColorGradient.mOptions.x != 0 ? kMaterialFeatureColorGradient : 0u ) |
                         ( graph ? kMaterialFeatureGraph : 0u ) |
                         ( ( info.mVideoDisplay[0] & kVideoDisplayEnabledBit ) != 0 ? kMaterialFeatureVideo : 0u );
    }

    auto ApplyVideoMaterial( MeshMaterialInfo &info, const VideoMaterialPacking &video ) -> void {
        using mediaplayer::VideoDisplayLook;
        using mediaplayer::VideoOffState;
        using mediaplayer::VideoOutputMode;

        const auto &material{ video.mMaterial };
        const bool emissive{ material.mMode != VideoOutputMode::eBaseColor };
        const bool baseColor{ material.mMode != VideoOutputMode::eEmissive };
        const bool frame{ video.mTexture != kInvalidTextureID };
        const bool offColor{ material.mOffState == VideoOffState::eOffColor };
        const core::float3 white{ 1.0f };

        // Full white emits the material's luminance: factor x strength of 1 is 1 / kPhotometricScale nits.
        if ( emissive ) {
            info.mEmissiveIndex = frame ? video.mTexture : kInvalidTextureID;
            info.mEmissiveTextureSet = 0;
            info.mEmissiveFactor = core::float4{ frame ? white : ( offColor ? material.mOffColor : core::float3{ 0.0f } ), 1.0f };
            info.mEmissiveStrength = glm::max( material.mLuminance, 0.0f ) * kPhotometricScale * ( frame ? video.mFade : 1.0f );
            info.mIsBloomy = MKT_SHADER_TRUE;
        }

        // The picture replaces the base colour, so the surface's own lighting shades it.
        if ( baseColor && ( frame || offColor ) ) {
            const bool specular{ info.mWorkflow == core::as<core::i32>( material::Workflow::eSpecularGlossiness ) };
            const auto color{ frame ? white : material.mOffColor };

            info.mAlbedoIndex = frame ? video.mTexture : kInvalidTextureID;
            info.mBaseColorTextureSet = 0;
            info.mBaseColorFactor = core::float4{ color, info.mBaseColorFactor.a };

            if ( specular ) {
                info.mDiffuseIndex = info.mAlbedoIndex;
                info.mDiffuseFactor = core::float4{ color, info.mDiffuseFactor.a };
            }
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
