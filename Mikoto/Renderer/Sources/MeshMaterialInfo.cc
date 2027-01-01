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
        info.mScreenSubsurface = { subsurface.mStrength, subsurface.mTranslucency, subsurface.mThickness, 0.0f };
    }

    // Flags of the anime look, as base/AnimeShading.slang reads them.
    static constexpr core::u32 kAnimeFindsSkin{ 1 };
    static constexpr core::u32 kAnimeFaceMapHasBothSides{ 2 };

    static auto PackAnime( const material::AnimeSettings &anime, MeshMaterialInfo &info ) -> void {
        const core::float4 lanes{ anime.mEdge, anime.mSoftness, anime.mHighlight, anime.mHighlightSize };

        for ( core::usize index{}; index < info.mAnimeTints.size(); ++index ) {
            info.mAnimeTints[index] = { anime.mShadowTints[index], lanes[core::as<core::i32>( index )] };
        }

        info.mAnimeLight = { anime.mOwnLight, anime.mBrightness, anime.mEdgeLight, core::as<core::f32>( anime.mPart ) };
        const core::u32 flags{ ( anime.mFindsSkin ? kAnimeFindsSkin : 0u ) | ( anime.mFaceMapHasBothSides ? kAnimeFaceMapHasBothSides : 0u ) };
        info.mAnimeSkin = { anime.mSkinTint, core::as<core::f32>( flags ) };
        info.mAnimeOutline = { anime.mHasOutlineColor ? anime.mOutlineColor : core::float3{ anime.mOutlineShade }, anime.mHasOutline ? anime.mOutlineWidth : 0.0f };
        info.mAnimeExtra = { anime.mHasOutlineColor ? 1.0f : 0.0f, anime.mShowsThroughHair ? anime.mThroughHairStrength : 0.0f, anime.mLensDepth, anime.mLensStrength };
    }

    auto PackMaterialInfo( const material::SurfaceMaterial &source ) -> MeshMaterialInfo {
        MeshMaterialInfo info{};

        PackOpenPbr( source.GetOpenPbr(), info );
        PackRaster( source, info );
        PackAnime( source.GetAnime(), info );

        const auto &conductor{ source.GetConductor() };
        info.mConductorEta = { conductor.mEta, conductor.mEnabled ? 1.0f : 0.0f };
        info.mConductorK = { conductor.mK, 0.0f };

        info.mFlags.x = core::as<core::u32>( source.GetModel() );
        info.mFlags.y = ( source.IsDoubleSided() ? kMaterialDoubleSidedBit : 0u ) | ( source.IsBloomy() ? kMaterialBloomBit : 0u ) |
                        ( source.DoesEmissionFollowExposure() ? kMaterialEmissionFollowsExposureBit : 0u ) |
                        ( source.HasHardPixels() ? kMaterialHardPixelsBit : 0u ) |
                        ( source.IsTransparent() && source.IsDrawnAfterDepthOfField() ? kMaterialAfterDepthOfFieldBit : 0u ) |
                        ( material::kDecalChannelsAll & ~source.GetDecalChannels() ) << kMaterialDecalRefusedShift;
        info.mFlags.w = source.GetFeatures();

        info.mAlphaMode = core::as<core::u32>( source.GetAlphaMode() );
        info.mAlphaCutoff = source.GetAlphaCutoff();
        info.mNormalScale = source.GetNormalScale();
        info.mCoat.w = source.GetCoatNormalScale();
        info.mOcclusionStrength = source.GetOcclusionStrength();
        info.mPorosity = source.IsWeatherReceiver() ? source.GetPorosity() : -1.0f;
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
        info.mCheckerboardColorA = { checker.mColorA, checker.GetKind() };
        info.mCheckerboardColorB = { checker.mColorB, checker.mCellSize };
        info.mCheckerboardOffset = { checker.mOffset, checker.mLineWidth };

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
                         ( ( info.mVideoDisplay[0] & kVideoDisplayEnabledBit ) != 0 ? kMaterialFeatureVideo : 0u ) |
                         ( model == material::SurfaceModel::eAnime ? kMaterialFeatureAnime : 0u );
    }

    auto ApplyTextureStreaming( const material::SurfaceMaterial &source, MeshMaterialInfo &info ) -> void {
        VisitMaterialTextures( info, [&]( const material::MapType type, core::i32 &index ) {
            const auto size{ index == kInvalidTextureID ? 0.0f : source.GetTextureFadeSize( type ) };

            if ( size > 1.0f ) {
                index |= static_cast<core::i32>( static_cast<core::u32>( glm::log2( size ) * kMaterialTextureFadeSteps ) << kMaterialTextureFadeShift );
            }
        } );

        const auto missing{ source.GetMissingTextureLevels() };
        info.mMissingLevels = missing ? *missing + 1 : 0;
    }

    auto IsLinearLight( const rhi::TextureHandle &texture ) -> bool {
        if ( !texture ) {
            return false;
        }

        const auto &format{ rhi::GetFormatInfo( texture->GetFormat() ) };
        return format.mIsSRGB || format.mKind == rhi::FormatKind::Float;
    }

    // Compressed with one or two channels, a texture can't keep glTF's layout, so its values come first.
    auto GetTextureChannelBits( const material::SurfaceMaterial &source ) -> core::u32 {
        const auto &roughness{ source.GetTexture( material::MapType::eMetalnessRoughness ) };
        const auto &specular{ source.GetTexture( material::MapType::eSpecularWeight ) };
        core::u32 bits{};

        if ( roughness && !rhi::GetFormatInfo( roughness->GetFormat() ).mHasBlue ) {
            bits |= kMaterialRoughnessInRedBit;
        }

        if ( specular && !rhi::GetFormatInfo( specular->GetFormat() ).mHasAlpha ) {
            bits |= kMaterialSpecularInRedBit;
        }

        return bits;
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
        // The frame reads the first UV set and holds encoded colors, whatever the map it replaces did.
        const auto replaceMap{ [&]( const MapType type ) {
            const auto bit{ 1u << core::as<core::u32>( type ) };
            GetMaterialTexture( info, type ) = frame ? video.mTexture : kInvalidTextureID;
            info.mUvSets &= ~bit;
            info.mLinearMaps &= ~bit;
        } };

        // Full white emits the material's luminance in nits, in shader units.
        if ( emissive ) {
            const core::float3 color{ frame ? white : ( offColor ? material.mOffColor : core::float3{ 0.0f } ) };

            replaceMap( MapType::eEmission );
            info.mEmission = { color * LuminanceToShader( glm::max( material.mLuminance, 0.0f ) ) * ( frame ? video.mFade : 1.0f ), info.mEmission.w };
            info.mFlags.y = ( info.mFlags.y | kMaterialBloomBit ) & ~kMaterialEmissionFollowsExposureBit;
            info.mFlags.w |= material::kOpenPbrFeatureEmission;
        }

        // The picture replaces the base colour, so the surface's own lighting shades it.
        if ( baseColor && ( frame || offColor ) ) {
            replaceMap( MapType::eBaseColor );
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
