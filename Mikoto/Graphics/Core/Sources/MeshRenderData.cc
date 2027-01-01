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

#include <cstring>

#include <meshoptimizer.h>

#include <ankerl/unordered_dense.h>

#include <glm/glm.hpp>
#include <glm/gtc/packing.hpp>

#include <EASTL/numeric_limits.h>
#include <EASTL/sort.h>
#include <EASTL/utility.h>

#include <Assets/AssetRegistryService.hh>
#include <Assets/Importer.hh>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Core/GeometryTypes.hh>
#include <Graphics/Core/Light.hh>
#include <Graphics/Core/MeshRenderData.hh>

#include <Logging/Logger.hh>

#include <Material/SurfaceMaterial.hh>

#include <Rhi/Utility.hh>

namespace mikoto::graphics {

    // =================================================
    // Graphs of materials
    // =================================================

    static constexpr core::usize kGraphPayloadAlignment{ 16 };

    static auto AlignGraphPayload( core::usize bytes ) -> core::usize {
        return ( bytes + kGraphPayloadAlignment - 1 ) & ~( kGraphPayloadAlignment - 1 );
    }

    auto MaterialGraphPayload::Begin() -> void {
        mBytes.clear();
        for ( auto& [path, binding]: mTextures ) {
            binding.mUsed = false;
        }
    }

    auto MaterialGraphPayload::HasChanges() const -> bool {
        return mBytes != mUploadedBytes;
    }

    auto MaterialGraphPayload::Append( TransferContext& context, const material::MaterialGraphProgram& program ) -> material::MaterialGraphBinding {
        auto binding{ program.GetBinding() };
        if ( program.mInstructions.empty() ) {
            return binding;
        }
        const auto offset{ AlignGraphPayload( mBytes.size() ) };
        const auto instructionsOffset{ offset + sizeof( core::uint4 ) };
        const auto instructionBytes{ program.mInstructions.size() * sizeof( material::MaterialGraphInstruction ) };
        mBytes.resize( instructionsOffset + instructionBytes );
        std::memcpy( mBytes.data() + offset, &program.mHeader.mOptions, sizeof( core::uint4 ) );
        std::memcpy( mBytes.data() + instructionsOffset, program.mInstructions.data(), instructionBytes );

        for ( core::usize index{}; index < program.mInstructions.size(); ++index ) {
            auto instruction{ program.mInstructions[index] };
            const auto operation{ instruction.GetOperation() };
            if ( operation != material::MaterialGraphOperation::eTexture2D && operation != material::MaterialGraphOperation::eTextureCube ) {
                continue;
            }
            const auto& path{ program.mTextures[instruction.mOperation.z] };
            const bool cube{ operation == material::MaterialGraphOperation::eTextureCube };
            const auto kind{ cube ? asset::TextureKind::eImage :
                             ( instruction.mOperation.w & material::kMaterialGraphColorTextureBit ) != 0 ? asset::TextureKind::eColor : asset::TextureKind::ePacked };
            const auto key{ string::Format( "{}|{}", path.GetAbsolute(), static_cast<core::u32>( kind ) ) };
            auto& texture{ mTextures[key] };
            texture.mUsed = true;
            if ( !texture.mRequested ) {
                texture.mRequested = true;
                try {
                    texture.mRequest = asset::AssetRegistryService::Get()->Load<asset::Texture>( asset::TextureLoadDescription{
                        .mPath = path,
                        .mPriority = asset::LoadPriority::eBackground,
                        .mDimension = cube ? rhi::TextureDimension::eTextureCube : rhi::TextureDimension::eTexture2D,
                        .mKind = kind,
                    } );
                }
                catch ( const std::exception& error ) {
                    MKT_CORE_LOGGER_ERROR( "Material graph texture '{}': {}", path.GetC_Str(), error.what() );
                }
            }
            const auto asset{ texture.mRequest.GetIfReady() };
            instruction.mOperation.z = ~core::u32{};
            if ( asset ) {
                const auto& format{ rhi::GetFormatInfo( asset->GetFormat() ) };
                // HDR samples are already linear; sRGB views decode in hardware.
                if ( format.mKind == rhi::FormatKind::Float || format.mIsSRGB ) {
                    instruction.mOperation.w &= ~material::kMaterialGraphColorTextureBit;
                }
                instruction.mOperation.z = context.GetExternalSRV( asset->GetResource() );
            }
            std::memcpy( mBytes.data() + instructionsOffset + index * sizeof( instruction ), &instruction, sizeof( instruction ) );
        }
        // Zero remains the no-program sentinel. The owning pass resolves these
        // tokens after sizing its buffer, so growth cannot leave stale addresses.
        binding.mProgram = offset + 1;
        return binding;
    }

    auto MaterialGraphPayload::Prepare( TransferContext& context, FGBufferHandle buffer, core::usize parameterBytes ) -> core::u64 {
        for ( auto entry{ mTextures.begin() }; entry != mTextures.end(); ) {
            if ( !entry->second.mUsed ) {
                entry = mTextures.erase( entry );
            }
            else {
                ++entry;
            }
        }
        const auto offset{ AlignGraphPayload( parameterBytes ) };
        context.EnsureBufferCapacity( buffer, offset + mBytes.size() );
        return context.GetAddress( buffer ) + offset;
    }

    auto MaterialGraphPayload::Upload( TransferContext& context, FGBufferHandle buffer, core::usize parameterBytes ) -> void {
        const auto offset{ AlignGraphPayload( parameterBytes ) };
        const auto address{ context.GetAddress( buffer ) };
        if ( mBytes.empty() ) {
            mUploadedBytes.clear();
            return;
        }
        if ( mUploadedAddress == address && mUploadedOffset == offset && mBytes == mUploadedBytes ) {
            return;
        }
        context.Upload( buffer, offset, mBytes.data(), mBytes.size() );
        mUploadedAddress = address;
        mUploadedOffset = offset;
        mUploadedBytes = mBytes;
    }

    // =================================================
    // Materials
    // =================================================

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

    // =================================================
    // Meshes
    // =================================================

    static constexpr core::u64 kMeshTopologyHashSeed{ 1469598103934665603ull };
    static constexpr core::u64 kMeshTopologyHashPrime{ 1099511628211ull };

    static constexpr core::usize kTriangleCorners{ 3 };
    static constexpr core::usize kMinimumLodTriangles{ 500 };
    static_assert( kMeshMaxLods == 1u << ( 32 - kGeometryDrawLodShift ) );

    // Where a vertex holds each stream.
    static constexpr eastl::array<core::usize, kMeshStreamCount> kMeshStreamFields{
        offsetof( asset::VertexDescription_Std430Alignment, mPosition ),
        offsetof( asset::VertexDescription_Std430Alignment, mNormals ),
        offsetof( asset::VertexDescription_Std430Alignment, mColors ),
        offsetof( asset::VertexDescription_Std430Alignment, mUv0 ),
        offsetof( asset::VertexDescription_Std430Alignment, mUv1 ),
        offsetof( asset::VertexDescription_Std430Alignment, mJoints0 ),
        offsetof( asset::VertexDescription_Std430Alignment, mWeights0 ),
        offsetof( asset::VertexDescription_Std430Alignment, mJoints1 ),
        offsetof( asset::VertexDescription_Std430Alignment, mWeights1 ),
    };

    MKT_NODISCARD static auto GetStreamCount( const bool skinned ) -> core::usize {
        return skinned ? kMeshStreamCount : static_cast<core::usize>( MeshStream::Joints0 );
    }

    MeshRenderData::MeshRenderData( const MeshRenderData& source )
        : mMeshlets{ source.mMeshlets },
          mMeshletData{ source.mMeshletData },
          mIndices{ source.mIndices },
          mAttributes{ source.mAttributes },
          mOffsets{ source.mOffsets },
          mSortCenter{ source.mSortCenter },
          mBoundsExtent{ source.mBoundsExtent },
          mTopologyHash{ source.mTopologyHash },
          mVertexCount{ source.mVertexCount },
          mStoredVertexCount{ source.mStoredVertexCount },
          mSkinned{ source.mSkinned } {
    }

    MeshRenderData::MeshRenderData( MeshRenderDataParts&& parts )
        : mMeshlets{ parts.mMeshlets },
          mMeshletData{ eastl::move( parts.mMeshletData ) },
          mIndices{ eastl::move( parts.mIndices ) },
          mLodIndices{ eastl::move( parts.mLodIndices ) },
          mLods{ eastl::move( parts.mLods ) },
          mAttributes{ eastl::move( parts.mAttributes ) },
          mOffsets{ parts.mOffsets },
          mSortCenter{ parts.mSortCenter },
          mBoundsExtent{ parts.mBoundsExtent },
          mTopologyHash{ parts.mTopologyHash },
          mVertexCount{ parts.mVertexCount },
          mStoredVertexCount{ parts.mStoredVertexCount },
          mSkinned{ parts.mSkinned } {
    }

    auto MeshRenderData::UpdatePositions( eastl::span<const core::float3> positions ) -> void {
        if ( positions.size() != mVertexCount || positions.empty() ) {
            MKT_THROW_RUNTIME_ERROR( "Deformed vertex count differs from the source mesh." );
        }

        // Accumulate triangle area normals before normalizing each render vertex.
        eastl::vector<core::float3> normals( positions.size(), core::float3{} );

        for ( core::usize i{}; i + 2 < mIndices.size(); i += 3 ) {
            const auto a{ mIndices[i] }, b{ mIndices[i + 1] }, c{ mIndices[i + 2] };
            const auto normal{ glm::cross( positions[b] - positions[a], positions[c] - positions[a] ) };
            normals[a] += normal;
            normals[b] += normal;
            normals[c] += normal;
        }

        // Publish positions, normals and bounds as one geometry revision.
        auto minimum{ positions.front() }, maximum{ minimum };

        for ( core::usize i{}; i < positions.size(); ++i ) {
            const auto normal{ glm::dot( normals[i], normals[i] ) > .00000001f ? glm::normalize( normals[i] ) : core::float3{ 0, 1, 0 } };
            std::memcpy( mAttributes.data() + mOffsets[static_cast<core::usize>( MeshStream::Position )] + i * sizeof( core::float3 ), &positions[i], sizeof( core::float3 ) );
            std::memcpy( mAttributes.data() + mOffsets[static_cast<core::usize>( MeshStream::Normal )] + i * sizeof( core::float3 ), &normal, sizeof( core::float3 ) );
            minimum = glm::min( minimum, positions[i] );
            maximum = glm::max( maximum, positions[i] );
        }

        mSortCenter = ( minimum + maximum ) * .5f;
        mBoundsExtent = ( maximum - minimum ) * .5f;
        UpdateMeshletBounds( positions );
        // The errors of the levels of detail describe the imported rest surface. Keep its
        // allocation intact, but stop selecting those levels after deformation.
        mLods.clear();
        mVirtualMesh = {};
        BumpRevision();
    }

    auto MeshRenderData::ShowMorphTargets( const MeshRenderData &source, const eastl::span<const core::f32> weights ) -> void {
        MKT_BEGIN_PROFILER();

        const auto *targets{ source.GetMorphTargets() };

        if ( targets == nullptr || source.mStoredVertexCount != mStoredVertexCount || source.mAttributes.size() != mAttributes.size() ) {
            return;
        }

        const auto read{ [&source]( const MeshStream stream ) {
            eastl::vector<core::float3> values( source.mStoredVertexCount );
            std::memcpy( values.data(), source.mAttributes.data() + source.mOffsets[static_cast<core::usize>( stream )], values.size() * sizeof( core::float3 ) );
            return values;
        } };
        const auto write{ [this]( const MeshStream stream, const eastl::vector<core::float3> &values ) {
            std::memcpy( mAttributes.data() + mOffsets[static_cast<core::usize>( stream )], values.data(), values.size() * sizeof( core::float3 ) );
        } };

        auto positions{ read( MeshStream::Position ) };
        auto normals{ read( MeshStream::Normal ) };
        targets->Apply( weights, { positions.data(), mVertexCount }, { normals.data(), mVertexCount } );
        write( MeshStream::Position, positions );
        write( MeshStream::Normal, normals );

        auto low{ positions.front() };
        auto high{ low };

        for ( const auto &position: positions ) {
            low = glm::min( low, position );
            high = glm::max( high, position );
        }

        mSortCenter = ( low + high ) * 0.5f;
        mBoundsExtent = ( high - low ) * 0.5f;
        BumpRevision();
    }

    MeshRenderData::MeshRenderData( eastl::span<const asset::VertexDescription_Std430Alignment> vertices,
        eastl::span<const core::u32> indices, bool skinned, MeshKind kind, eastl::span<const MeshLevelSource> levels, eastl::span<const MorphTarget> morphs )
        : mSkinned{ skinned } {
        MKT_BEGIN_PROFILER();

        if ( vertices.empty() || indices.empty() || vertices.size() > eastl::numeric_limits<core::u32>::max() ||
             indices.size() > eastl::numeric_limits<core::u32>::max() ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid indexed mesh upload dimensions." );
        }

        mVertexCount = static_cast<core::u32>( vertices.size() );
        mIndices.reserve( indices.size() );

        // Indices cannot change after construction. Fingerprint their ordering while
        // copying them so temporal consumers never scan large meshes every frame.
        // UpdatePositions changes geometry revisions without changing correspondence.
        mTopologyHash = kMeshTopologyHashSeed;

        for ( const core::u32 index: indices ) {
            if ( index >= vertices.size() ) {
                MKT_THROW_RUNTIME_ERROR( "Mesh index exceeds its vertex stream." );
            }

            mIndices.push_back( index );
            mTopologyHash = ( mTopologyHash ^ index ) * kMeshTopologyHashPrime;
        }

        core::float3 minimum{ vertices.front().mPosition };
        core::float3 maximum{ minimum };

        for ( const auto &vertex: vertices ) {
            minimum = glm::min( minimum, vertex.mPosition );
            maximum = glm::max( maximum, vertex.mPosition );
        }

        mSortCenter = minimum * 0.5f + maximum * 0.5f;
        mBoundsExtent = maximum * 0.5f - minimum * 0.5f;

        if ( !morphs.empty() ) {
            mMorphTargets = eastl::make_shared<const MorphTargets>( morphs, mVertexCount );
        }

        // Vertices that only a coarser level draws are appended behind the mesh's own.
        eastl::vector<asset::VertexDescription_Std430Alignment> stored( vertices.begin(), vertices.end() );

        if ( mIndices.size() % kTriangleCorners == 0 ) {
            // Levels of a file may be bound to other joints than the mesh. Those made here share its vertices, so
            // they move as it does.
            const bool isSolid{ kind != MeshKind::eCards || mMorphTargets };

            if ( !levels.empty() && !mSkinned && !mMorphTargets ) {
                AppendLevels( stored, levels );
            }
            else if ( mIndices.size() >= kMinimumLodTriangles * kTriangleCorners && ( isSolid || !BuildCardLods( stored ) ) ) {
                BuildSolidLods( vertices );
            }
        }

        PackAttributes( stored );
        BuildMeshlets( stored );
    }

    // One stream per attribute, each at a multiple of 16 bytes.
    auto MeshRenderData::PackAttributes( eastl::span<const asset::VertexDescription_Std430Alignment> vertices ) -> void {
        mStoredVertexCount = core::as<core::u32>( vertices.size() );

        const core::usize streamCount{ GetStreamCount( mSkinned ) };
        core::usize byteCount{};

        for ( core::usize stream{}; stream < streamCount; ++stream ) {
            byteCount = ( byteCount + 15 ) & ~core::usize{ 15 };
            mOffsets[stream] = byteCount;

            if ( vertices.size() > ( eastl::numeric_limits<core::usize>::max() - byteCount - 15 ) / kMeshStreamStrides[stream] ) {
                MKT_THROW_RUNTIME_ERROR( "Mesh attribute allocation is too large." );
            }

            byteCount += vertices.size() * kMeshStreamStrides[stream];
        }

        mAttributes.resize( ( byteCount + 15 ) & ~core::usize{ 15 } );

        for ( core::usize index{}; index < vertices.size(); ++index ) {
            const auto& vertex{ vertices[index] };
            const auto* source{ reinterpret_cast<const core::ubyte*>( &vertex ) };

            for ( core::usize stream{}; stream < streamCount; ++stream ) {
                std::memcpy( mAttributes.data() + mOffsets[stream] + index * kMeshStreamStrides[stream], source + kMeshStreamFields[stream], kMeshStreamStrides[stream] );
            }
        }
    }

    // Level 0 for passes that read positions only: vertices that differ in normal or texture
    // alone become one, which leaves less to transform. Morph targets may part them: closed lips touch.
    // https://github.com/zeux/meshoptimizer#shadow-indexing
    auto MeshRenderData::BuildFullLevel( eastl::span<const asset::VertexDescription_Std430Alignment> vertices ) -> void {
        mLodIndices = mIndices;

        if ( !mMorphTargets ) {
            meshopt_generateShadowIndexBuffer( mLodIndices.data(), mIndices.data(), mIndices.size(), &vertices.front().mPosition.x, vertices.size(),
                sizeof( core::float3 ), sizeof( asset::VertexDescription_Std430Alignment ) );
        }

        meshopt_optimizeVertexCache( mLodIndices.data(), mLodIndices.data(), mLodIndices.size(), vertices.size() );
        mLods.push_back( MeshLod{ .mIndexCount = core::as<core::u32>( mLodIndices.size() ) } );
    }

    auto MeshRenderData::AppendLevel( eastl::span<const core::u32> indices, core::f32 error ) -> void {
        mLods.push_back( MeshLod{
            .mFirstIndex = core::as<core::u32>( mLodIndices.size() ),
            .mIndexCount = core::as<core::u32>( indices.size() ),
            .mError = glm::max( error, mLods.back().mError ),
        } );
        mLodIndices.insert( mLodIndices.end(), indices.begin(), indices.end() );
    }

    // How far the full mesh's vertices are from a level's nearest, on average and sampled: what an artist
    // changed isn't known, only how far it went.
    static auto GetLevelError( eastl::span<const asset::VertexDescription_Std430Alignment> full, eastl::span<const asset::VertexDescription_Std430Alignment> level ) -> core::f32 {
        static constexpr core::usize kSamples{ 256 };
        const auto levelStep{ glm::max<core::usize>( level.size() / kSamples, 1 ) };
        core::f64 sum{};
        core::usize count{};

        for ( core::usize index{}; index < full.size(); index += glm::max<core::usize>( full.size() / kSamples, 1 ) ) {
            core::f32 nearest{ eastl::numeric_limits<core::f32>::max() };

            for ( core::usize other{}; other < level.size(); other += levelStep ) {
                const auto offset{ full[index].mPosition - level[other].mPosition };
                nearest = glm::min( nearest, glm::dot( offset, offset ) );
            }

            sum += nearest;
            ++count;
        }

        return count > 0 ? core::as<core::f32>( glm::sqrt( sum / core::as<core::f64>( count ) ) ) : 0.0f;
    }

    auto MeshRenderData::AppendLevels( eastl::vector<asset::VertexDescription_Std430Alignment> &vertices, eastl::span<const MeshLevelSource> levels ) -> void {
        const eastl::vector<asset::VertexDescription_Std430Alignment> full( vertices );
        BuildFullLevel( full );
        eastl::vector<core::u32> indices{};

        for ( const auto &level: levels ) {
            if ( mLods.size() == kMeshMaxLods ) {
                break;
            }

            if ( level.mVertices.empty() || level.mIndices.empty() || level.mIndices.size() % kTriangleCorners != 0 ) {
                continue;
            }

            const auto first{ core::as<core::u32>( vertices.size() ) };
            indices.clear();

            for ( const auto index: level.mIndices ) {
                if ( index >= level.mVertices.size() ) {
                    MKT_THROW_RUNTIME_ERROR( "A level of detail's index exceeds its vertices." );
                }

                indices.push_back( first + index );
            }

            vertices.insert( vertices.end(), level.mVertices.begin(), level.mVertices.end() );
            AppendLevel( indices, GetLevelError( full, level.mVertices ) );
        }
    }

    // Triangles that share corners belong to one piece.
    struct MeshPieces {
        eastl::vector<core::u32> mPieceOfTriangle{};
        core::u32 mCount{};
    };

    static auto FindPieces( eastl::span<const asset::VertexDescription_Std430Alignment> vertices, eastl::span<const core::u32> indices ) -> MeshPieces {
        eastl::vector<core::u32> parents( vertices.size() );

        // Corners at one place are one corner, whatever their normals and texture coordinates.
        eastl::vector<core::u32> welded( indices.size() );
        meshopt_generateShadowIndexBuffer( welded.data(), indices.data(), indices.size(), &vertices.front().mPosition.x, vertices.size(),
            sizeof( core::float3 ), sizeof( asset::VertexDescription_Std430Alignment ) );

        for ( core::u32 vertex{}; vertex < parents.size(); ++vertex ) {
            parents[vertex] = vertex;
        }

        const auto find{ [&]( core::u32 vertex ) {
            while ( parents[vertex] != vertex ) {
                parents[vertex] = parents[parents[vertex]];
                vertex = parents[vertex];
            }

            return vertex;
        } };

        for ( core::usize triangle{}; triangle < welded.size(); triangle += kTriangleCorners ) {
            const auto root{ find( welded[triangle] ) };
            parents[find( welded[triangle + 1] )] = root;
            parents[find( welded[triangle + 2] )] = root;
        }

        MeshPieces pieces{ .mPieceOfTriangle = eastl::vector<core::u32>( welded.size() / kTriangleCorners ) };
        ankerl::unordered_dense::map<core::u32, core::u32> numbers{};

        for ( core::usize triangle{}; triangle < pieces.mPieceOfTriangle.size(); ++triangle ) {
            const auto [entry, added]{ numbers.try_emplace( find( welded[triangle * kTriangleCorners] ), pieces.mCount ) };
            pieces.mCount += added ? 1 : 0;
            pieces.mPieceOfTriangle[triangle] = entry->second;
        }

        return pieces;
    }

    // Leaves are loose cards with nothing between them to collapse: a simplifier bends them. Instead some
    // are left out at random and the others grow, so that together they cover as much as before:
    //
    //   s = sqrt( A / A_kept )
    //
    // R. Cook, J. Halstead, M. Planck, D. Ryu, "Stochastic Simplification of Aggregate Detail", 2007.
    // https://dl.acm.org/doi/10.1145/1275808.1276476
    auto MeshRenderData::BuildCardLods( eastl::vector<asset::VertexDescription_Std430Alignment> &vertices ) -> bool {
        static constexpr core::u32 kFewestPieces{ 32 };
        static constexpr core::usize kLargestPiece{ 64 };// triangles, on average
        static constexpr core::f32 kLargestGrowth{ 4.0f };
        static constexpr core::u32 kShuffle{ 2654435769u };// 2^32 over the golden ratio

        struct Piece {
            core::float3 mCenter{};
            core::f32 mArea{};
            core::f32 mSize{};
            core::u32 mOrder{};
        };

        const eastl::vector<asset::VertexDescription_Std430Alignment> full( vertices );
        const auto pieces{ FindPieces( full, mIndices ) };
        const auto triangles{ mIndices.size() / kTriangleCorners };

        if ( pieces.mCount < kFewestPieces || triangles / pieces.mCount > kLargestPiece ) {
            return false;
        }

        eastl::vector<Piece> cards( pieces.mCount );
        core::f64 totalArea{};

        for ( core::usize triangle{}; triangle < triangles; ++triangle ) {
            const auto &a{ full[mIndices[triangle * kTriangleCorners]].mPosition };
            const auto &b{ full[mIndices[triangle * kTriangleCorners + 1]].mPosition };
            const auto &c{ full[mIndices[triangle * kTriangleCorners + 2]].mPosition };
            const auto area{ glm::length( glm::cross( b - a, c - a ) ) * 0.5f };

            auto &card{ cards[pieces.mPieceOfTriangle[triangle]] };
            card.mCenter += ( a + b + c ) * ( area / 3.0f );
            card.mArea += area;
            totalArea += area;
        }

        for ( core::u32 index{}; index < cards.size(); ++index ) {
            auto &card{ cards[index] };
            card.mCenter = card.mArea > 0.0f ? card.mCenter / card.mArea : card.mCenter;
            card.mSize = glm::sqrt( card.mArea );
            card.mOrder = index * kShuffle;
        }

        // The same card goes first at every level, so a level only ever loses cards to the next.
        eastl::vector<core::u32> order( cards.size() );

        for ( core::u32 index{}; index < order.size(); ++index ) {
            order[index] = index;
        }

        eastl::sort( order.begin(), order.end(), [&]( core::u32 left, core::u32 right ) {
            return cards[left].mOrder < cards[right].mOrder;
        } );

        BuildFullLevel( full );

        const auto meanSize{ core::as<core::f32>( glm::sqrt( totalArea / core::as<core::f64>( cards.size() ) ) ) };
        eastl::vector<core::f32> growth( cards.size() );
        eastl::vector<core::u32> indices{};
        eastl::vector<core::u32> moved( full.size() );
        auto kept{ order.size() / 2 };

        while ( mLods.size() < kMeshMaxLods && kept > 0 ) {
            core::f64 keptArea{};
            eastl::fill( growth.begin(), growth.end(), 0.0f );

            for ( core::usize index{}; index < kept; ++index ) {
                keptArea += cards[order[index]].mArea;
            }

            const auto scale{ keptArea > 0.0 ? core::as<core::f32>( glm::sqrt( totalArea / keptArea ) ) : kLargestGrowth + 1.0f };

            if ( scale > kLargestGrowth ) {
                break;
            }

            for ( core::usize index{}; index < kept; ++index ) {
                growth[order[index]] = scale;
            }

            constexpr core::u32 notMoved{ ~core::u32{} };
            eastl::fill( moved.begin(), moved.end(), notMoved );
            indices.clear();

            for ( core::usize triangle{}; triangle < triangles; ++triangle ) {
                const auto piece{ pieces.mPieceOfTriangle[triangle] };

                if ( growth[piece] == 0.0f ) {
                    continue;
                }

                for ( core::usize corner{}; corner < kTriangleCorners; ++corner ) {
                    const auto source{ mIndices[triangle * kTriangleCorners + corner] };

                    if ( moved[source] == notMoved ) {
                        moved[source] = core::as<core::u32>( vertices.size() );
                        auto vertex{ full[source] };
                        vertex.mPosition = cards[piece].mCenter + ( vertex.mPosition - cards[piece].mCenter ) * scale;
                        vertices.push_back( vertex );
                    }

                    indices.push_back( moved[source] );
                }
            }

            // A grown card's edge moves by half of what its side gains; the gaps left are as large.
            AppendLevel( indices, meanSize * ( scale - 1.0f ) );
            kept /= 2;
        }

        return mLods.size() > 1;
    }

    // Meters one unit of texture coordinates covers on the surface; zero without a texture layout.
    static auto GetMetersPerUv( eastl::span<const asset::VertexDescription_Std430Alignment> vertices, eastl::span<const core::u32> indices ) -> core::f32 {
        core::f64 surface{};
        core::f64 layout{};

        for ( core::usize i{}; i + 2 < indices.size(); i += 3 ) {
            const auto &a{ vertices[indices[i]] };
            const auto &b{ vertices[indices[i + 1]] };
            const auto &c{ vertices[indices[i + 2]] };

            surface += glm::length( glm::cross( core::float3{ b.mPosition } - core::float3{ a.mPosition }, core::float3{ c.mPosition } - core::float3{ a.mPosition } ) );

            const core::float2 u{ b.mUv0 - a.mUv0 };
            const core::float2 v{ c.mUv0 - a.mUv0 };
            layout += glm::abs( u.x * v.y - u.y * v.x );
        }

        return layout > 0.0 ? core::as<core::f32>( glm::sqrt( surface / layout ) ) : 0.0f;
    }

    // Simplifies the mesh to about half the triangles per level. The simplifier weighs positions,
    // normals and texture coordinates in one error. The texture's share is how far it slides over
    // the surface, so one number bounds everything a viewer sees move:
    //
    //   e^2 = |dp|^2 + ( L w_n |dn| )^2 + ( M |duv| )^2      L = mesh size, M = meters per UV unit
    //
    // https://github.com/zeux/meshoptimizer#attribute-aware-simplification
    auto MeshRenderData::BuildSolidLods( eastl::span<const asset::VertexDescription_Std430Alignment> vertices ) -> void {
        static constexpr core::usize kMinimumLodIndices{ 12 * 3 };
        static constexpr core::f32 kLargestError{ .1f };// of the mesh's size
        static constexpr core::f32 kLargestKeptShare{ .9f };// of the previous level's triangles
        static constexpr core::f32 kNormalWeight{ .05f };
        static constexpr core::usize kAttributeCount{ 5 };// normal, texture coordinates

        const auto *positions{ &vertices.front().mPosition.x };
        constexpr auto stride{ sizeof( asset::VertexDescription_Std430Alignment ) };

        mLodIndices.clear();
        mLods.clear();
        BuildFullLevel( vertices );

        eastl::vector<eastl::array<core::f32, kAttributeCount>> attributes( vertices.size() );

        for ( core::usize index{}; index < vertices.size(); ++index ) {
            const auto &vertex{ vertices[index] };
            attributes[index] = { vertex.mNormals.x, vertex.mNormals.y, vertex.mNormals.z, vertex.mUv0.x, vertex.mUv0.y };
        }

        const core::f32 size{ meshopt_simplifyScale( positions, vertices.size(), stride ) };
        const core::f32 uvWeight{ size > 0.0f ? GetMetersPerUv( vertices, mIndices ) / size : 0.0f };
        const eastl::array<core::f32, kAttributeCount> weights{ kNormalWeight, kNormalWeight, kNormalWeight, uvWeight, uvWeight };

        // Open edges stay: another part of the model, with another material, may continue there.
        constexpr core::u32 options{ meshopt_SimplifyLockBorder | meshopt_SimplifyErrorAbsolute | meshopt_SimplifyPermissive | meshopt_SimplifyPrune };
        eastl::vector<core::u32> simplified( mIndices.size() );

        while ( mLods.size() < kMeshMaxLods ) {
            const auto previous{ mLods.back() };
            const auto target{ glm::max( core::usize{ previous.mIndexCount / 6 } * 3, kMinimumLodIndices ) };

            if ( target >= previous.mIndexCount ) {
                break;
            }

            // Every level starts from the full mesh, so its error is the distance to that one.
            core::f32 error{};
            const auto count{ meshopt_simplifyWithAttributes( simplified.data(), mIndices.data(), mIndices.size(), positions, vertices.size(), stride,
                attributes.front().data(), sizeof( attributes.front() ), weights.data(), weights.size(), nullptr, target, size * kLargestError, options, &error ) };

            // A level that saves next to nothing isn't worth its memory, and coarser ones won't do better.
            if ( count == 0 || core::as<core::f32>( count ) > core::as<core::f32>( previous.mIndexCount ) * kLargestKeptShare ) {
                break;
            }

            meshopt_optimizeVertexCache( simplified.data(), simplified.data(), count, vertices.size() );
            AppendLevel( { simplified.data(), count }, error );
        }
    }

    auto MeshRenderData::SetLodSettings( const MeshLodSettings &settings ) -> void {
        if ( mLods.empty() ) {
            return;
        }

        if ( settings.mMode == MeshLodMode::eNone ) {
            mLods.resize( 1 );
            return;
        }

        for ( core::usize level{ 1 }; level < mLods.size(); ++level ) {
            if ( settings.mMode == MeshLodMode::eCustom ) {
                mLods[level].mScreenHeight = settings.mScreenHeights[level];
            }
            else {
                mLods[level].mError *= settings.mQuality;
            }
        }
    }

    auto MeshRenderData::SetVirtualMesh( core::Ref<VirtualMesh> mesh ) -> void {
        mVirtualMesh = eastl::move( mesh );
    }

    auto MeshRenderData::SetMorphTargets( eastl::shared_ptr<const MorphTargets> targets ) -> void {
        mMorphTargets = eastl::move( targets );
    }

    auto MeshRenderData::GetMorphTargets() const -> const MorphTargets * {
        return mMorphTargets.get();
    }

    auto MeshRenderData::EncloseBounds( const core::float3 &low, const core::float3 &high ) -> void {
        const auto least{ glm::min( mSortCenter - mBoundsExtent, low ) };
        const auto most{ glm::max( mSortCenter + mBoundsExtent, high ) };
        mSortCenter = least * 0.5f + most * 0.5f;
        mBoundsExtent = most * 0.5f - least * 0.5f;
    }

    auto MeshRenderData::GetVirtualMesh() const -> const core::Ref<VirtualMesh> & {
        return mVirtualMesh;
    }

    auto MeshRenderData::IsStandIn() const -> bool {
        // Cleaning up a full mesh drops a few triangles; a stand-in has a fraction of them.
        constexpr core::usize kLeastRatio{ 2 };
        return mVirtualMesh && !mVirtualMesh->HasParts() &&
               core::usize{ mVirtualMesh->GetDescription().mTriangleCount } >= kLeastRatio * ( mIndices.size() / kTriangleCorners );
    }

    auto MeshRenderData::CreateFromLevel( const core::usize level ) const -> core::RefConst<MeshRenderData> {
        MKT_BEGIN_PROFILER();
        MKT_ASSERT( level > 0 && level < mLods.size() && !mSkinned, "Only a coarser level of an unskinned mesh can stand alone." );

        static constexpr core::u32 kUnused{ ~core::u32{} };
        MeshRenderDataParts parts{
            .mSortCenter = mSortCenter,
            .mBoundsExtent = mBoundsExtent,
            .mTopologyHash = kMeshTopologyHashSeed,
        };

        // The level's own vertices come first, then what only coarser ones draw.
        eastl::vector<core::u32> places( mStoredVertexCount, kUnused );
        eastl::vector<core::u32> kept{};

        for ( auto index{ level }; index < mLods.size(); ++index ) {
            auto lod{ mLods[index] };
            const eastl::span<const core::u32> indices{ mLodIndices.data() + lod.mFirstIndex, lod.mIndexCount };
            lod.mFirstIndex = core::as<core::u32>( parts.mLodIndices.size() );
            lod.mFirstMeshlet = 0;
            lod.mMeshletCount = 0;
            parts.mLods.push_back( lod );

            for ( const auto vertex: indices ) {
                if ( places[vertex] == kUnused ) {
                    places[vertex] = core::as<core::u32>( kept.size() );
                    kept.push_back( vertex );
                }

                parts.mLodIndices.push_back( places[vertex] );
            }

            if ( index == level ) {
                parts.mIndices = parts.mLodIndices;
                parts.mVertexCount = core::as<core::u32>( kept.size() );
            }
        }

        for ( const auto index: parts.mIndices ) {
            parts.mTopologyHash = ( parts.mTopologyHash ^ index ) * kMeshTopologyHashPrime;
        }

        eastl::vector<asset::VertexDescription_Std430Alignment> vertices( kept.size() );

        for ( core::usize index{}; index < kept.size(); ++index ) {
            ReadVertex( kept[index], vertices[index] );
        }

        auto mesh{ core::Ref<MeshRenderData>::New( eastl::move( parts ) ) };
        mesh->PackAttributes( vertices );
        mesh->BuildMeshlets( vertices );
        mesh->mVirtualMesh = mVirtualMesh;
        return mesh;
    }

    auto MeshRenderData::GetLodIndices() const -> eastl::span<const core::u32> {
        return mLodIndices;
    }

    auto MeshRenderData::GetLods() const -> eastl::span<const MeshLod> {
        return mLods;
    }

    struct MeshletTriangleHash {
        MKT_NODISCARD auto operator()( const eastl::array<core::u32, 3> &indices ) const -> core::usize;
    };

    auto MeshletTriangleHash::operator()( const eastl::array<core::u32, 3> &indices ) const -> core::usize {
        core::u64 hash{ kMeshTopologyHashSeed };

        for ( const auto index: indices ) {
            hash = ( hash ^ index ) * kMeshTopologyHashPrime;
        }

        return static_cast<core::usize>( hash );
    }

    MKT_NODISCARD static auto GetMeshletTriangleKey( core::u32 first, core::u32 second, core::u32 third ) -> eastl::array<core::u32, 3> {
        const eastl::array<core::u32, 3> indices{ first, second, third };
        const eastl::array<core::u32, 3> rotatedOnce{ second, third, first };
        const eastl::array<core::u32, 3> rotatedTwice{ third, first, second };
        return eastl::min( indices, eastl::min( rotatedOnce, rotatedTwice ) );
    }

    template<typename Element>
    static auto AppendMeshletStream( eastl::vector<core::ubyte> &attributes, const eastl::vector<Element> &elements ) -> core::u64 {
        constexpr core::usize alignment{ 16 };
        const auto offset{ ( attributes.size() + alignment - 1 ) & ~( alignment - 1 ) };
        attributes.resize( offset + elements.size() * sizeof( Element ) );
        std::memcpy( attributes.data() + offset, elements.data(), elements.size() * sizeof( Element ) );
        return offset;
    }

    auto MeshRenderData::UpdateMeshletBounds( eastl::span<const core::float3> positions ) -> void {
        if ( mMeshlets.mCount == 0 ) {
            return;
        }

        auto *descriptions{ reinterpret_cast<MeshletDescription *>( mMeshletData.data() + mMeshlets.mDescriptions ) };
        const auto *vertices{ reinterpret_cast<const core::u32 *>( mMeshletData.data() + mMeshlets.mVertices ) };

        // CPU-deformed meshes preserve topology but not bind-pose bounds. Refresh
        // these with the position revision, then upload them with the same revision.
        for ( core::u32 index{}; index < mMeshlets.mCount; ++index ) {
            auto &meshlet{ descriptions[index] };
            core::float3 minimum{ positions[vertices[meshlet.mVertexOffset]] };
            core::float3 maximum{ minimum };

            for ( core::u32 vertex{}; vertex < meshlet.mVertexCount; ++vertex ) {
                const auto position{ positions[vertices[meshlet.mVertexOffset + vertex]] };
                minimum = glm::min( minimum, position );
                maximum = glm::max( maximum, position );
            }

            meshlet.mBoundsCenter = core::float4{ ( minimum + maximum ) * .5f, 1.0f };
            meshlet.mBoundsExtent = core::float4{ ( maximum - minimum ) * .5f, 1.0f };
        }
    }

    // Meshlets while they are built: the full mesh's, then those of each level of detail.
    struct MeshletBuild {
        eastl::vector<MeshletDescription> mDescriptions{};
        eastl::vector<core::u32> mVertices{};
        eastl::vector<MeshletTriangle> mTriangles{};
        eastl::vector<core::u32> mTriangleMeshletIds{};
    };

    // Cuts one index range into meshlets. Local vertex remaps and micro-indices are built once
    // during import. Each triangle keeps its number in the mesh, so both raster paths name the
    // same triangle after clustering.
    // https://github.com/lukasino1214/foundation/blob/master/src/shader_library/meshlet.slang
    // https://github.com/zeux/meshoptimizer#mesh-shading
    static auto AppendMeshlets( MeshletBuild &build, eastl::span<const asset::VertexDescription_Std430Alignment> vertices, eastl::span<const core::u32> indices, core::u32 firstTriangle )
        -> core::u32 {
        const auto capacity{ meshopt_buildMeshletsBound( indices.size(), kMeshletMaxVertices, kMeshletMaxTriangles ) };
        eastl::vector<meshopt_Meshlet> meshlets( capacity );
        eastl::vector<core::u32> vertexIndices( capacity * kMeshletMaxVertices );
        eastl::vector<unsigned char> localTriangles( capacity * kMeshletMaxTriangles * 3 );
        const auto count{ meshopt_buildMeshlets( meshlets.data(), vertexIndices.data(), localTriangles.data(),
            indices.data(), indices.size(), &vertices.front().mPosition.x, vertices.size(),
            sizeof( asset::VertexDescription_Std430Alignment ), kMeshletMaxVertices, kMeshletMaxTriangles, 0.0f ) };

        // Finds each clustered triangle in the index range again, duplicate faces included.
        constexpr core::u32 invalidTriangle{ ~core::u32{} };
        const auto triangleCount{ core::as<core::u32>( indices.size() / 3 ) };
        ankerl::unordered_dense::map<eastl::array<core::u32, 3>, core::u32, MeshletTriangleHash> sourceTriangles{};
        eastl::vector<core::u32> nextDuplicate( triangleCount, invalidTriangle );
        sourceTriangles.reserve( triangleCount );

        for ( core::u32 triangle{}; triangle < triangleCount; ++triangle ) {
            const auto offset{ triangle * 3 };
            const auto key{ GetMeshletTriangleKey( indices[offset], indices[offset + 1], indices[offset + 2] ) };
            const auto [entry, inserted]{ sourceTriangles.try_emplace( key, invalidTriangle ) };
            nextDuplicate[triangle] = entry->second;
            entry->second = triangle;
        }

        const auto firstMeshlet{ core::as<core::u32>( build.mDescriptions.size() ) };
        const auto firstVertex{ core::as<core::u32>( build.mVertices.size() ) };
        build.mTriangleMeshletIds.resize( eastl::max( build.mTriangleMeshletIds.size(), core::usize{ firstTriangle } + triangleCount ) );
        core::usize usedVertices{};

        for ( core::u32 index{}; index < count; ++index ) {
            const auto &meshlet{ meshlets[index] };
            core::float3 minimum{ vertices[vertexIndices[meshlet.vertex_offset]].mPosition };
            core::float3 maximum{ minimum };

            for ( core::u32 vertex{}; vertex < meshlet.vertex_count; ++vertex ) {
                const core::float3 position{ vertices[vertexIndices[meshlet.vertex_offset + vertex]].mPosition };
                minimum = glm::min( minimum, position );
                maximum = glm::max( maximum, position );
            }

            build.mDescriptions.push_back( MeshletDescription{
                .mVertexOffset = firstVertex + meshlet.vertex_offset,
                .mTriangleOffset = core::as<core::u32>( build.mTriangles.size() ),
                .mVertexCount = meshlet.vertex_count,
                .mTriangleCount = meshlet.triangle_count,
                .mBoundsCenter = core::float4{ ( minimum + maximum ) * .5f, 1.0f },
                .mBoundsExtent = core::float4{ ( maximum - minimum ) * .5f, 1.0f },
            } );
            usedVertices = eastl::max( usedVertices, core::usize{ meshlet.vertex_offset } + meshlet.vertex_count );

            for ( core::u32 triangle{}; triangle < meshlet.triangle_count; ++triangle ) {
                const auto offset{ meshlet.triangle_offset + triangle * 3 };
                const core::u32 first{ localTriangles[offset] };
                const core::u32 second{ localTriangles[offset + 1] };
                const core::u32 third{ localTriangles[offset + 2] };
                const auto base{ meshlet.vertex_offset };
                auto &source{ sourceTriangles.at( GetMeshletTriangleKey( vertexIndices[base + first], vertexIndices[base + second], vertexIndices[base + third] ) ) };

                // Three local 8-bit indices share one uint.
                build.mTriangles.push_back( MeshletTriangle{
                    .mVertexIndices = first | ( second << 8 ) | ( third << 16 ),
                    .mOriginalTriangle = firstTriangle + source,
                } );
                build.mTriangleMeshletIds[firstTriangle + source] = firstMeshlet + index;
                source = nextDuplicate[source];
            }
        }

        build.mVertices.insert( build.mVertices.end(), vertexIndices.begin(), vertexIndices.begin() + usedVertices );
        return core::as<core::u32>( count );
    }

    auto MeshRenderData::BuildMeshlets( eastl::span<const asset::VertexDescription_Std430Alignment> vertices ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mIndices.size() % 3 != 0 ) {
            // Preserve the indexed/non-meshlet fallback for index streams which
            // were imported for another primitive topology.
            return;
        }

        MeshletBuild build{};
        mMeshlets.mCount = AppendMeshlets( build, vertices, mIndices, 0 );

        // Level 0 is the full mesh, whose meshlets are there already.
        for ( core::usize level{}; level < mLods.size(); ++level ) {
            auto &lod{ mLods[level] };

            if ( level == 0 ) {
                lod.mMeshletCount = mMeshlets.mCount;
                continue;
            }

            const eastl::span<const core::u32> indices{ mLodIndices.data() + lod.mFirstIndex, lod.mIndexCount };
            const auto firstTriangle{ core::as<core::u32>( ( mIndices.size() + lod.mFirstIndex ) / 3 ) };
            lod.mFirstMeshlet = core::as<core::u32>( build.mDescriptions.size() );
            lod.mMeshletCount = AppendMeshlets( build, vertices, indices, firstTriangle );
        }

        mMeshlets.mDescriptions = AppendMeshletStream( mMeshletData, build.mDescriptions );
        mMeshlets.mVertices = AppendMeshletStream( mMeshletData, build.mVertices );
        mMeshlets.mTriangles = AppendMeshletStream( mMeshletData, build.mTriangles );
        mMeshlets.mTriangleMeshletIds = AppendMeshletStream( mMeshletData, build.mTriangleMeshletIds );
    }

    auto MeshRenderData::GetMeshletData() const -> eastl::span<const core::ubyte> {
        return { mMeshletData.data(), mMeshletData.size() };
    }

    auto MeshRenderData::GetMeshletStreams() const -> const MeshletStreams & {
        return mMeshlets;
    }

    auto MeshRenderData::GetAttributes() const -> eastl::span<const core::ubyte> {
        return { mAttributes.data(), mAttributes.size() };
    }

    auto MeshRenderData::GetPositions() const -> eastl::span<const core::float3> {
        const auto* stream{ mAttributes.data() + mOffsets[static_cast<core::usize>( MeshStream::Position )] };
        return { reinterpret_cast<const core::float3*>( stream ), mVertexCount };
    }

    auto MeshRenderData::GetVertices() const -> eastl::vector<asset::VertexDescription_Std430Alignment> {
        MKT_BEGIN_PROFILER();
        eastl::vector<asset::VertexDescription_Std430Alignment> vertices( mVertexCount );

        for ( core::usize index{}; index < vertices.size(); ++index ) {
            ReadVertex( index, vertices[index] );
        }

        return vertices;
    }

    auto MeshRenderData::ReadVertex( const core::usize index, asset::VertexDescription_Std430Alignment &vertex ) const -> void {
        auto *target{ reinterpret_cast<core::ubyte *>( &vertex ) };

        for ( core::usize stream{}; stream < GetStreamCount( mSkinned ); ++stream ) {
            std::memcpy( target + kMeshStreamFields[stream],
                mAttributes.data() + mOffsets[stream] + index * kMeshStreamStrides[stream], kMeshStreamStrides[stream] );
        }
    }

    auto MeshRenderData::GetIndices() const -> eastl::span<const core::u32> {
        return { mIndices.data(), mIndices.size() };
    }

    auto MeshRenderData::GetVertexCount() const -> core::u32 {
        return mVertexCount;
    }

    auto MeshRenderData::GetStoredVertexCount() const -> core::u32 {
        return mStoredVertexCount;
    }

    auto MeshRenderData::GetTopologyHash() const -> core::u64 {
        return mTopologyHash;
    }

    auto MeshRenderData::GetOffsets() const -> const eastl::array<core::u64, kMeshStreamCount>& {
        return mOffsets;
    }

    auto MeshRenderData::GetSortCenter() const -> core::float3 {
        return mSortCenter;
    }

    auto MeshRenderData::GetBoundsExtent() const -> core::float3 {
        return mBoundsExtent;
    }

    auto MeshRenderData::IsSkinned() const -> bool {
        return mSkinned;
    }

}// namespace mikoto::graphics
