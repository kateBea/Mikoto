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

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>

#include <MediaPlayer/Video/ScreenPicture.hh>

namespace mikoto::mediaplayer {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    // VideoPresent_Comp's and VideoMip_Comp's thread group is kImageGroupWidth x kImageGroupHeight ( Base.slang ).
    static constexpr u32 kGroupSize{ 8 };

    // The picture's largest side.
    static constexpr u32 kMaxPictureSize{ 8192 };

    // H.273 transfer characteristics of HDR video: PQ and HLG keep a float picture.
    static constexpr u32 kTransferPq{ 16 };
    static constexpr u32 kTransferHlg{ 18 };

    // PictureParameters::mFlags ( VideoPresent_Comp ): the transfer, then these.
    static constexpr u32 kCodePointMask{ 0xFF };
    static constexpr u32 kMatrixShift{ 8 };
    static constexpr u32 kFullRangeBit{ 1u << 16 };
    static constexpr u32 kRotationShift{ 17 };
    static constexpr u32 kFlipXBit{ 1u << 19 };
    static constexpr u32 kFlipYBit{ 1u << 20 };
    static constexpr u32 kCrtBit{ 1u << 21 };
    static constexpr u32 kRgbBit{ 1u << 22 };

    static constexpr u32 kSizeShift{ 16 };

    // CRT scanlines: one dark gap per this many rows of the picture, at most one per line of the frame.
    static constexpr f32 kCrtRowsPerScanline{ 3.0f };

    static auto IsStretched( const VideoPictureSettings &settings ) -> bool {
        return settings.mFit == VideoFit::eStretch || settings.mScreenAspect <= 0.0f;
    }

    // Output UV to picture UV around the centre. Fit shows the whole picture inside the screen
    // ( a scale above 1 on the long axis leaves borders ); fill covers the screen and crops.
    static auto GetFitScale( const float2 &shown, const VideoPictureSettings &settings ) -> float2 {
        if ( IsStretched( settings ) ) {
            return float2{ 1.0f };
        }

        const auto ratio{ settings.mScreenAspect * shown.y / shown.x };
        const auto fit{ ratio > 1.0f ? float2{ ratio, 1.0f } : float2{ 1.0f, 1.0f / ratio } };
        return settings.mFit == VideoFit::eFit ? fit : 1.0f / fit;
    }

    static auto GetGroupCount( const uint2 &size ) -> uint3 {
        return { ( size.x + kGroupSize - 1 ) / kGroupSize, ( size.y + kGroupSize - 1 ) / kGroupSize, 1 };
    }

    ScreenPicture::ScreenPicture( IGpuDevice &device )
        : mDevice{ &device } {
    }

    auto ScreenPicture::SetSource( const PictureSource &source ) -> void {
        if ( mSource != source ) {
            mSource = source;
            mComposedGeneration = 0;
            ++mRevision;
            CreateTextures();
        }
    }

    auto ScreenPicture::SetFrame( const PictureFrame &frame ) -> void {
        if ( mFrame.mGeneration != frame.mGeneration ) {
            ++mRevision;
        }

        mFrame = frame;
    }

    auto ScreenPicture::SetSettings( const VideoPictureSettings &settings ) -> void {
        if ( mSettings != settings ) {
            mSettings = settings;
            mComposedGeneration = 0;
            ++mRevision;
            CreateTextures();
        }
    }

    auto ScreenPicture::MarkComposed() -> void {
        mComposedGeneration = mFrame.mGeneration;
        mHasPicture = true;
    }

    auto ScreenPicture::CreateTextures() -> void {
        if ( mSource.mSize.x == 0 || mSource.mSize.y == 0 ) {
            return;
        }

        // The screen's aspect sets the height, so fit borders and fill crops are part of the picture.
        const auto shown{ GetShownSize() };
        const auto width{ glm::clamp( static_cast<u32>( shown.x + 0.5f ), 1u, kMaxPictureSize ) };
        const auto height{ glm::clamp( static_cast<u32>( ( IsStretched( mSettings ) ? shown.y : width / mSettings.mScreenAspect ) + 0.5f ), 1u, kMaxPictureSize ) };

        const bool hdr{ mSource.mTransfer == kTransferPq || mSource.mTransfer == kTransferHlg };
        const auto format{ hdr ? Format::eRGBA16_FLOAT : Format::eRGBA8_UNORM };

        const auto fullChain{ static_cast<u32>( std::floor( std::log2( static_cast<f32>( eastl::max( width, height ) ) ) ) ) + 1 };
        const auto levels{ mSettings.mMipmaps ? eastl::min( fullChain, kMaxMipCount ) : 1u };

        if ( mTexture && mTexture->GetWidth() == width && mTexture->GetHeight() == height && mTexture->GetFormat() == format &&
             mTexture->GetMipLevelCount() == levels ) {
            return;
        }

        mTexture = mDevice->CreateTexture( TextureCreateDescription{}
            .SetName( "Screen picture" )
            .SetWidth( width )
            .SetHeight( height )
            .SetMipCount( levels )
            .SetFormat( format )
            .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess | TextureUsageFlagsBits::CopyDest ) );

        mMipScratch.clear();

        for ( u32 level{ 1 }; level < levels; ++level ) {
            const auto size{ GetMipSize( level ) };
            mMipScratch.push_back( mDevice->CreateTexture( TextureCreateDescription{}
                .SetName( "Screen picture mip" )
                .SetWidth( size.x )
                .SetHeight( size.y )
                .SetFormat( format )
                .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess | TextureUsageFlagsBits::CopySource ) ) );
        }

        mComposedGeneration = 0;
        mHasPicture = false;
        ++mRevision;
    }

    auto ScreenPicture::GetShownSize() const -> float2 {
        const float2 cropped{ eastl::max( 1.0f, mSource.mSize.x * mSettings.mCrop.z ), eastl::max( 1.0f, mSource.mSize.y * mSettings.mCrop.w ) };
        const bool quarterTurn{ mSettings.mRotation == VideoRotation::e90 || mSettings.mRotation == VideoRotation::e270 };
        return quarterTurn ? float2{ cropped.y, cropped.x } : cropped;
    }

    auto ScreenPicture::GetFrame() const -> const PictureFrame & {
        return mFrame;
    }

    auto ScreenPicture::GetTexture() const -> TextureHandle {
        return mTexture;
    }

    auto ScreenPicture::GetRevision() const -> u64 {
        return mRevision;
    }

    auto ScreenPicture::HasPicture() const -> bool {
        return mTexture && mHasPicture;
    }

    auto ScreenPicture::NeedsComposing() const -> bool {
        return mTexture && mFrame.mGeneration != 0 && mFrame.mGeneration != mComposedGeneration;
    }

    auto ScreenPicture::GetGroups() const -> uint3 {
        return GetGroupCount( GetMipSize( 0 ) );
    }

    auto ScreenPicture::MakeParameters( const u32 color, const u32 chroma, const u32 output, const u32 sampler ) const -> PictureParameters {
        u32 flags{ mSource.mTransfer & kCodePointMask };
        flags |= ( mSource.mMatrix & kCodePointMask ) << kMatrixShift;
        flags |= mSource.mFullRange ? kFullRangeBit : 0u;
        flags |= static_cast<u32>( mSettings.mRotation ) << kRotationShift;
        flags |= mSettings.mFlipX ? kFlipXBit : 0u;
        flags |= mSettings.mFlipY ? kFlipYBit : 0u;
        flags |= mSettings.mCrt ? kCrtBit : 0u;
        flags |= mSource.mIsRgb ? kRgbBit : 0u;

        const auto scanlines{ eastl::min( static_cast<f32>( mSource.mSize.y ), mTexture->GetHeight() / kCrtRowsPerScanline ) };

        return PictureParameters{
            .mUvRect = mSource.mUvRect,
            .mSourceRect = mSettings.mCrop,
            .mBorder = { mSettings.mBorderColor, mSettings.mSaturation },
            .mTint = { mSettings.mTint * std::exp2( mSettings.mExposure ), mSettings.mContrast },
            .mCrt = { mSettings.mCurvature, mSettings.mScanlines, mSettings.mVignette, scanlines },
            .mChromaOffset = mSource.mChromaOffset,
            .mFitScale = GetFitScale( GetShownSize(), mSettings ),
            .mSize = mTexture->GetWidth() | ( mTexture->GetHeight() << kSizeShift ),
            .mColor = color,
            .mChroma = chroma,
            .mOutput = output,
            .mSampler = sampler,
            .mFlags = flags,
        };
    }

    auto ScreenPicture::GetMipCount() const -> u32 {
        return mTexture ? mTexture->GetMipLevelCount() : 1u;
    }

    auto ScreenPicture::GetMipSize( const u32 level ) const -> uint2 {
        return { eastl::max( 1u, mTexture->GetWidth() >> level ), eastl::max( 1u, mTexture->GetHeight() >> level ) };
    }

    auto ScreenPicture::GetMipGroups( const u32 level ) const -> uint3 {
        return GetGroupCount( GetMipSize( level ) );
    }

    auto ScreenPicture::GetMipScratch( const u32 level ) const -> TextureHandle {
        return level >= 1 && level <= mMipScratch.size() ? mMipScratch[level - 1] : TextureHandle{};
    }

    auto ScreenPicture::MakeMipParameters( const u32 level, const u32 source, const u32 target, const u32 sampler ) const -> PictureMipParameters {
        return PictureMipParameters{
            .mInverseSize = 1.0f / float2{ GetMipSize( level ) },
            .mSource = source,
            .mTarget = target,
            .mSampler = sampler,
        };
    }
}// namespace mikoto::mediaplayer
