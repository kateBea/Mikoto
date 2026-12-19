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

#include <Core/Exception.hh>

#include <Logging/Logger.hh>

#include <MediaPlayer/Video/VideoPlayer.hh>

namespace mikoto::mediaplayer {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    // VideoPresent_Comp's and VideoMip_Comp's thread group is kImageGroupWidth x kImageGroupHeight ( Base.slang ).
    static constexpr u32 kConversionGroupSize{ 8 };
    // The composed frame's largest side, and the longest mip chain it gets.
    static constexpr u32 kMaxOutputSize{ 8192 };
    static constexpr u32 kMaxMipCount{ 10 };

    // H.273 transfer characteristics of HDR video: PQ and HLG keep a float output.
    static constexpr u32 kTransferPq{ 16 };
    static constexpr u32 kTransferHlg{ 18 };

    // VideoConversionParameters::mFlags ( VideoPresent_Comp ).
    static constexpr u32 kVideoMatrixShift{ 8 };
    static constexpr u32 kVideoFullRangeBit{ 1u << 16 };
    static constexpr u32 kVideoRotationShift{ 17 };
    static constexpr u32 kVideoFlipXBit{ 1u << 19 };
    static constexpr u32 kVideoFlipYBit{ 1u << 20 };
    static constexpr u32 kVideoCrtBit{ 1u << 21 };
    static constexpr u32 kVideoSizeShift{ 16 };

    // CRT scanlines: one dark gap per this many output rows, at most one per picture line.
    static constexpr f32 kCrtRowsPerScanline{ 3.0f };

    static auto IsQuarterTurn( VideoRotation rotation ) -> bool {
        return rotation == VideoRotation::e90 || rotation == VideoRotation::e270;
    }

    // The picture after the material's crop and rotation, in video pixels.
    static auto GetPictureSize( const VideoTrackInfo &track, const VideoMaterialDescription &material ) -> float2 {
        const float2 cropped{ eastl::max( 1.0f, track.mWidth * material.mCrop.z ), eastl::max( 1.0f, track.mHeight * material.mCrop.w ) };
        return IsQuarterTurn( material.mRotation ) ? float2{ cropped.y, cropped.x } : cropped;
    }

    // Output UV to picture UV around the centre. Fit shows the whole picture inside the screen
    // ( a scale above 1 on the long axis leaves borders ); fill covers the screen and crops.
    static auto GetFitScale( float2 picture, const VideoMaterialDescription &material ) -> float2 {
        if ( material.mFit == VideoFit::eStretch || material.mScreenAspect <= 0.0f ) {
            return float2{ 1.0f };
        }

        const auto pictureAspect{ picture.x / picture.y };
        const auto ratio{ material.mScreenAspect / pictureAspect };
        const float2 fit{ ratio > 1.0f ? float2{ ratio, 1.0f } : float2{ 1.0f, 1.0f / ratio } };
        return material.mFit == VideoFit::eFit ? fit : 1.0f / fit;
    }
    // Decodes in flight per player, and output surfaces when the DPB is not also the output.
    static constexpr usize kMaxDecodesInFlight{ 4 };
    static constexpr usize kMaxOutputSurfaces{ 8 };

    static auto PictureNumber( i32 frame, i32 current, i32 maximum ) -> i32 {
        return frame > current ? frame - maximum : frame;
    }

    auto VideoPlayer::PreparePicture( Ref<H264Picture> picture, Ref<DecodedVideoFrame> frame ) -> void {
        // Match Wicked's decode-order DPB bookkeeping; presentation still follows MP4 PTS.
        // https://github.com/turanszkij/WickedEngine/blob/master/WickedEngine/wiVideo.cpp
        const auto &sps{ picture->GetSps() };
        const auto &slice{ picture->GetSlices().front() };
        const i32 maximumFrameNumber{ 1 << ( sps.log2_max_frame_num_minus4 + 4 ) };

        if ( picture->IsIdr() ) {
            for ( auto &slot: mDpb ) {
                slot.mUsed = false;
            }

            mPreviousPocMsb = mPreviousPocLsb = mPreviousFrameNumber = mFrameNumberOffset = 0;
        }

        i32 poc{};
        i32 pocMsb{};

        if ( sps.pic_order_cnt_type == 2 ) {
            if ( !picture->IsIdr() && mPreviousFrameNumber > slice.frame_num ) {
                mFrameNumberOffset += maximumFrameNumber;
            }

            poc = picture->IsIdr() ? 0 : 2 * ( mFrameNumberOffset + slice.frame_num ) - ( picture->IsReference() ? 0 : 1 );
        }
        else if ( sps.pic_order_cnt_type == 0 && !slice.delta_pic_order_cnt_bottom ) {
            const i32 maximumPoc{ 1 << ( sps.log2_max_pic_order_cnt_lsb_minus4 + 4 ) };
            pocMsb = mPreviousPocMsb;

            if ( slice.pic_order_cnt_lsb < mPreviousPocLsb && mPreviousPocLsb - slice.pic_order_cnt_lsb >= maximumPoc / 2 ) {
                pocMsb += maximumPoc;
            }
            else if ( slice.pic_order_cnt_lsb > mPreviousPocLsb && slice.pic_order_cnt_lsb - mPreviousPocLsb > maximumPoc / 2 ) {
                pocMsb -= maximumPoc;
            }

            poc = pocMsb + slice.pic_order_cnt_lsb;
        }
        else {
            MKT_THROW_RUNTIME_ERROR( "This H.264 picture-order mode is not supported yet." );
        }

        auto free{ mDecoder->UsesCoincidentOutput() ? mDpb.begin() + frame->mSlot : eastl::find_if( mDpb.begin(), mDpb.end(), []( const auto &slot ) {
            return !slot.mUsed;
        } ) };

        if ( free == mDpb.end() ) {
            MKT_THROW_RUNTIME_ERROR( "H.264 decoded-picture buffer has no free reconstruction slot." );
        }

        const auto slotIndex{ as<u32>( free - mDpb.begin() ) };

        VideoDecodeDescription operation{};
        operation.mDecoder = mDecoder;
        operation.mPicture = picture;
        operation.mOutput = frame->mSurface;
        operation.mReconstruction = free->mPicture;
        operation.mReconstruction.mSlot = slotIndex;
        operation.mReconstruction.mFrameNumber = slice.frame_num;
        operation.mReconstruction.mPictureOrderCount = poc;
        operation.mResetSession = mResetDecoder;
        operation.mBitstream = mBitstream->mBuffer;
        operation.mBitstreamRange = mBitstream->mPictures.at( picture->GetSampleIndex() );

        for ( const auto &slot: mDpb ) {
            if ( slot.mUsed ) {
                operation.mReferences.push_back( slot.mPicture );
            }
        }

        // Apply marking after taking the reference snapshot needed by this picture.
        bool currentLongTerm{ picture->IsIdr() && slice.drpm.long_term_reference_flag };

        bool resetOrder{ false };
        i32 currentLongTermIndex{ 0 };

        if ( picture->IsReference() && !picture->IsIdr() && slice.drpm.adaptive_ref_pic_marking_mode_flag ) {
            for ( u32 index{}; index < h264::MAX_MEMORY_MANAGEMENT_CONTROL_OPS; ++index ) {
                const auto op{ slice.drpm.memory_management_control_operation[index] };

                if ( !op ) {
                    break;
                }

                const i32 shortNumber{ slice.frame_num - slice.drpm.difference_of_pic_nums_minus1[index] - 1 };
                const i32 longIndex{ slice.drpm.long_term_frame_idx[index] };

                for ( auto &slot: mDpb ) {
                    if ( !slot.mUsed ) {
                        continue;
                    }

                    auto &reference{ slot.mPicture };
                    const bool matchingShort{ !reference.mLongTerm &&
                                              PictureNumber( reference.mFrameNumber, slice.frame_num, maximumFrameNumber ) == shortNumber };
                    const bool replacedLong{ reference.mLongTerm && static_cast<i32>( reference.mFrameNumber ) == longIndex };

                    if ( ( op == 1 && matchingShort ) ||
                         ( op == 2 && reference.mLongTerm && static_cast<i32>( reference.mFrameNumber ) == slice.drpm.long_term_pic_num[index] ) ||
                         ( ( op == 3 || op == 6 ) && replacedLong ) ||
                         ( op == 4 && reference.mLongTerm && reference.mFrameNumber >= static_cast<u32>( slice.drpm.max_long_term_frame_idx_plus1[index] ) ) || op == 5 ) {
                        slot.mUsed = false;
                    }

                    if ( op == 3 && matchingShort ) {
                        reference.mLongTerm = true;
                        reference.mFrameNumber = longIndex;
                        slot.mUsed = true;
                    }
                }

                if ( op == 5 ) {
                    resetOrder = true;
                }
                else if ( op == 6 ) {
                    currentLongTerm = true;
                    currentLongTermIndex = longIndex;
                }
                else if ( op < 1 || op > 6 ) {
                    MKT_THROW_RUNTIME_ERROR( "Invalid H.264 reference marking operation." );
                }
            }
        }
        else if ( picture->IsReference() && !picture->IsIdr() ) {
            const auto used{ eastl::count_if( mDpb.begin(), mDpb.end(), []( const auto &slot ) {
                return slot.mUsed;
            } ) };

            if ( used >= eastl::max( sps.num_ref_frames, 1 ) ) {
                auto oldest{ mDpb.end() };

                for ( auto slot{ mDpb.begin() }; slot != mDpb.end(); ++slot ) {
                    if ( slot->mUsed && !slot->mPicture.mLongTerm &&
                         ( oldest == mDpb.end() || PictureNumber( slot->mPicture.mFrameNumber, slice.frame_num, maximumFrameNumber ) <
                                                       PictureNumber( oldest->mPicture.mFrameNumber, slice.frame_num, maximumFrameNumber ) ) ) {
                        oldest = slot;
                    }
                }

                if ( oldest == mDpb.end() ) {
                    MKT_THROW_RUNTIME_ERROR( "H.264 sliding window has no short-term reference to retire." );
                }

                oldest->mUsed = false;
            }
        }

        free->mPicture = operation.mReconstruction;
        free->mPicture.mLongTerm = currentLongTerm;
        free->mPicture.mFrameNumber = currentLongTerm ? currentLongTermIndex : ( resetOrder ? 0 : slice.frame_num );
        free->mPicture.mPictureOrderCount = resetOrder ? 0 : poc;
        free->mUsed = picture->IsReference();

        if ( picture->IsReference() ) {
            mPreviousPocMsb = resetOrder ? 0 : pocMsb;
            mPreviousPocLsb = resetOrder ? 0 : slice.pic_order_cnt_lsb;
            mPreviousFrameNumber = resetOrder ? 0 : slice.frame_num;
            mFrameNumberOffset = resetOrder ? 0 : mFrameNumberOffset;
        }

        frame->mPresentationTime = picture->GetPresentationTime();
        frame->mGeneration = ++mGeneration;
        frame->mRecorded = false;
        mDecodeWork.push_back( { eastl::move( operation ), frame } );
        mDisplayQueue.push_back( frame );
        mResetDecoder = false;
    }

    VideoPlayer::VideoPlayer( IGpuDevice &device, VideoPlaybackHandle playback, VideoBitstreamCache *bitstreams )
        : mDevice{ &device }, mBitstreams{ bitstreams }, mPlayback{ eastl::move( playback ) } {
    }

    auto VideoPlayer::ResetDecoder() -> void {
        mDisplayQueue.clear();
        mDecodeWork.clear();
        mCurrentFrame.Reset();
        mFramePool.clear();
        mDpb.clear();
        mDecoder.Reset();
        mPreviousPocMsb = 0;
        mPreviousPocLsb = 0;
        mPreviousFrameNumber = 0;
        mFrameNumberOffset = 0;
        mResetDecoder = true;
        mEpoch = mPlayback->GetEpoch();
        ++mRevision;
    }

    auto VideoPlayer::Prepare() -> void {
        if ( mPlayback->GetState() == PlaybackState::eFailed || !mPlayback->GetClip() ) {
            return;
        }

        if ( mEpoch != mPlayback->GetEpoch() ) {
            ResetDecoder();
        }

        if ( mPlayback->IsPosterFrameOnly() && mCurrentFrame ) {
            return;
        }

        try {
            if ( !mDecoder && mPlayback->GetPicture() ) {
                const VideoDecoderDescription description{ .mConfiguration = mPlayback->GetPicture() };
                mDecoder = mDevice->CreateVideoDecoder( description );

                if ( !mDecoder ) {
                    MKT_THROW_RUNTIME_ERROR( "Cannot create an H.264 hardware decoder for this video." );
                }

                mDpb.resize( mDecoder->GetDpbSlotCount() );

                for ( u32 slot{}; slot < mDpb.size(); ++slot ) {
                    mDpb[slot].mPicture.mSurface = mDecoder->CreateSurface( true );
                    mDpb[slot].mPicture.mSlot = slot;

                    if ( mDecoder->UsesCoincidentOutput() ) {
                        auto frame{ Ref<DecodedVideoFrame>::New() };
                        frame->mSurface = mDpb[slot].mPicture.mSurface;
                        frame->mSlot = slot;
                        mFramePool.push_back( eastl::move( frame ) );
                    }
                }

            }

            EnsureOutput();

            // Decode descriptions point into the clip's bitstream, so it exists before the first one.
            AcquireBitstream();

            while ( mDecoder && mPlayback->GetPicture() && mDecodeWork.size() < kMaxDecodesInFlight ) {
                // A late picture no other picture predicts from is dropped before it costs a decode;
                // the reference state only follows reference pictures, so skipping leaves it intact.
                if ( IsLate( *mPlayback->GetPicture() ) ) {
                    mPlayback->ConsumePicture();
                    ++mSkippedPictures;
                    continue;
                }

                auto free{ eastl::find_if( mFramePool.begin(), mFramePool.end(), [&]( const auto &frame ) {
                    // A coincident picture is reusable only after both reference and display users release it.
                    return frame->GetRefCount() == 1 &&
                           ( !mDecoder->UsesCoincidentOutput() || !mDpb[frame->mSlot].mUsed );
                } ) };

                if ( free == mFramePool.end() ) {
                    if ( mDecoder->UsesCoincidentOutput() || mFramePool.size() >= kMaxOutputSurfaces ) {
                        break;
                    }

                    auto frame{ Ref<DecodedVideoFrame>::New() };
                    frame->mSurface = mDecoder->CreateSurface( false );
                    mFramePool.push_back( eastl::move( frame ) );
                    free = mFramePool.end() - 1;
                }

                PreparePicture( mPlayback->GetPicture(), *free );
                mPlayback->ConsumePicture();
            }

            // Select by presentation timestamp after
            // preparing every required decode reference.
            Ref<DecodedVideoFrame> selected{};
            const auto samples{ mPlayback->GetClip()->GetSamples( TrackKind::eVideo ) };
            const auto firstFrameTime{ samples[mPlayback->GetPreviewSample()].mPresentationTime.ToSeconds() };
            const bool showFirstFrame{ mPlayback->IsPosterFrameOnly() || mPlayback->GetTimeSeconds() < firstFrameTime };

            for ( auto entry{ mDisplayQueue.begin() }; entry != mDisplayQueue.end(); ) {
                if ( showFirstFrame ) {
                    // A paused scrub before a positive first PTS still shows
                    // that first picture; retain later pictures for resume.
                    if ( ( *entry )->mPresentationTime.ToSeconds() == firstFrameTime ) {
                        selected = *entry;
                        entry = mDisplayQueue.erase( entry );
                    }
                    else if ( mPlayback->IsPosterFrameOnly() ) {
                        entry = mDisplayQueue.erase( entry );
                    }
                    else {
                        ++entry;
                    }
                    continue;
                }

                if ( ( *entry )->mPresentationTime.ToSeconds() <= mPlayback->GetTimeSeconds() ) {
                    if ( !selected || ( *entry )->mPresentationTime.ToSeconds() >= selected->mPresentationTime.ToSeconds() ) {
                        selected = *entry;
                    }

                    entry = mDisplayQueue.erase( entry );
                }
                else {
                    ++entry;
                }
            }

            if ( selected && ( !mCurrentFrame || selected->mPresentationTime.ToSeconds() >= mCurrentFrame->mPresentationTime.ToSeconds() ) &&
                 selected != mCurrentFrame ) {
                mCurrentFrame = eastl::move( selected );
                ++mRevision;
            }
        } catch ( const std::exception &error ) {
            mPlayback->SetFailure( error.what() );
            mDecodeWork.clear();
            MKT_CORE_LOGGER_ERROR( "Prepare video: {}", error.what() );
        }
    }

    auto VideoPlayer::SetMaterial( const VideoMaterialDescription &material ) -> void {
        if ( mMaterial == material ) {
            return;
        }

        mMaterial = material;
        mConvertedGeneration = 0;
        ++mRevision;

        if ( mDecoder ) {
            EnsureOutput();
        }
    }

    auto VideoPlayer::EnsureOutput() -> void {
        if ( !mDecoder ) {
            return;
        }

        const auto &track{ mPlayback->GetClip()->GetInfo().mVideo };
        const auto picture{ GetPictureSize( track, mMaterial ) };
        const bool stretched{ mMaterial.mFit == VideoFit::eStretch || mMaterial.mScreenAspect <= 0.0f };

        // The screen's aspect sets the height, so fit borders and fill crops are part of the frame.
        const auto width{ glm::clamp( static_cast<u32>( picture.x + 0.5f ), 1u, kMaxOutputSize ) };
        const auto height{ glm::clamp( static_cast<u32>( ( stretched ? picture.y : width / mMaterial.mScreenAspect ) + 0.5f ), 1u, kMaxOutputSize ) };
        const bool hdr{ track.mTransferCharacteristics == kTransferPq || track.mTransferCharacteristics == kTransferHlg };
        const auto format{ hdr ? Format::eRGBA16_FLOAT : Format::eRGBA8_UNORM };
        const auto levels{ mMaterial.mMipmaps ? eastl::min( static_cast<u32>( std::floor( std::log2( static_cast<f32>( eastl::max( width, height ) ) ) ) ) + 1, kMaxMipCount ) : 1u };

        if ( mOutput && mOutput->GetWidth() == width && mOutput->GetHeight() == height && mOutput->GetFormat() == format && mOutput->GetMipLevelCount() == levels ) {
            return;
        }

        mOutput = mDevice->CreateTexture( TextureCreateDescription{}
            .SetName( "Video frame" )
            .SetWidth( width )
            .SetHeight( height )
            .SetMipCount( levels )
            .SetFormat( format )
            .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess | TextureUsageFlagsBits::CopyDest ) );

        mMipScratch.clear();

        for ( u32 level{ 1 }; level < levels; ++level ) {
            const auto size{ GetMipSize( level ) };
            mMipScratch.push_back( mDevice->CreateTexture( TextureCreateDescription{}
                .SetName( "Video frame mip" )
                .SetWidth( size.x )
                .SetHeight( size.y )
                .SetFormat( format )
                .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess | TextureUsageFlagsBits::CopySource ) ) );
        }

        mConvertedGeneration = 0;
        mHasPicture = false;
        ++mRevision;
    }

    auto VideoPlayer::AcquireBitstream() -> void {
        if ( !mDecoder || mBitstream ) {
            return;
        }

        mBitstream = mBitstreams ? mBitstreams->Acquire( mPlayback->GetClip(), mDecoder.GetPtr() ) : VideoBitstream::Create( mPlayback->GetClip(), mDecoder.GetPtr() );
    }

    auto VideoPlayer::RecordDecode( ICommandList &commands ) -> void {
        for ( auto &work: mDecodeWork ) {
            if ( !work.mFrame->mRecorded ) {
                commands.DecodeVideo( work.mDescription );
                work.mFrame->mRecorded = true;
            }
        }

        ClearRecordedDecodeWork();
    }

    auto VideoPlayer::ClearRecordedDecodeWork() -> void {
        eastl::erase_if( mDecodeWork, []( const VideoDecodeWork &work ) {
            return work.mFrame->mRecorded;
        } );
    }

    auto VideoPlayer::NeedsConversion() const -> bool {
        return mCurrentFrame && mOutput && mCurrentFrame->mRecorded && !HasConverted();
    }

    auto VideoPlayer::GetConversionSource() const -> VideoSurfaceHandle {
        return mCurrentFrame ? mCurrentFrame->mSurface : VideoSurfaceHandle{};
    }

    auto VideoPlayer::MakeConversionParameters( const u32 luma, const u32 chroma, const u32 output, const u32 sampler ) const -> VideoConversionParameters {
        const auto &track{ mPlayback->GetClip()->GetInfo().mVideo };
        const auto decodedImage{ mCurrentFrame->mSurface->GetImage() };
        const float2 decodedExtent{ decodedImage->GetWidth(), decodedImage->GetHeight() };
        const bool crt{ mMaterial.mLook == VideoDisplayLook::eCrt };

        u32 flags{ track.mTransferCharacteristics & 0xFFu };
        flags |= ( track.mMatrixCoefficients & 0xFFu ) << kVideoMatrixShift;
        flags |= track.mFullRange ? kVideoFullRangeBit : 0u;
        flags |= static_cast<u32>( mMaterial.mRotation ) << kVideoRotationShift;
        flags |= mMaterial.mFlipX ? kVideoFlipXBit : 0u;
        flags |= mMaterial.mFlipY ? kVideoFlipYBit : 0u;
        flags |= crt ? kVideoCrtBit : 0u;

        const auto scanlines{ eastl::min( static_cast<f32>( track.mHeight ), mOutput->GetHeight() / kCrtRowsPerScanline ) };

        // Decoder storage can exceed the coded extent to satisfy backend alignment requirements.
        return VideoConversionParameters{
            .mUvRect = { track.mWidth / decodedExtent.x, track.mHeight / decodedExtent.y,
                         track.mCropLeft / decodedExtent.x, track.mCropTop / decodedExtent.y },
            .mSourceRect = mMaterial.mCrop,
            .mBorder = { mMaterial.mBorderColor, mMaterial.mSaturation },
            .mTint = { mMaterial.mTint * std::exp2( mMaterial.mExposure ), mMaterial.mContrast },
            .mCrt = { crt ? mMaterial.mCurvature : 0.0f, crt ? mMaterial.mLookStrength : 0.0f, crt ? mMaterial.mVignette : 0.0f, scanlines },
            .mChromaOffset = track.mChromaOffset / decodedExtent,
            .mFitScale = GetFitScale( GetPictureSize( track, mMaterial ), mMaterial ),
            .mSize = mOutput->GetWidth() | ( mOutput->GetHeight() << kVideoSizeShift ),
            .mLuma = luma,
            .mChroma = chroma,
            .mOutput = output,
            .mSampler = sampler,
            .mFlags = flags,
        };
    }

    auto VideoPlayer::GetConversionGroups() const -> uint3 {
        return { ( mOutput->GetWidth() + kConversionGroupSize - 1 ) / kConversionGroupSize,
                 ( mOutput->GetHeight() + kConversionGroupSize - 1 ) / kConversionGroupSize, 1 };
    }

    auto VideoPlayer::MarkConverted() -> void {
        if ( mCurrentFrame ) {
            mConvertedGeneration = mCurrentFrame->mGeneration;
            mHasPicture = true;
        }
    }

    auto VideoPlayer::GetMipCount() const -> u32 {
        return mOutput ? mOutput->GetMipLevelCount() : 1u;
    }

    auto VideoPlayer::GetMipScratch( const u32 level ) const -> TextureHandle {
        return level >= 1 && level <= mMipScratch.size() ? mMipScratch[level - 1] : TextureHandle{};
    }

    auto VideoPlayer::GetMipSize( const u32 level ) const -> uint2 {
        return { eastl::max( 1u, mOutput->GetWidth() >> level ), eastl::max( 1u, mOutput->GetHeight() >> level ) };
    }

    auto VideoPlayer::MakeMipParameters( const u32 level, const u32 source, const u32 target, const u32 sampler ) const -> VideoMipParameters {
        const float2 size{ GetMipSize( level ) };

        return VideoMipParameters{
            .mInverseSize = 1.0f / size,
            .mSource = source,
            .mTarget = target,
            .mSampler = sampler,
        };
    }

    auto VideoPlayer::GetMipGroups( const u32 level ) const -> uint3 {
        const auto size{ GetMipSize( level ) };
        return { ( size.x + kConversionGroupSize - 1 ) / kConversionGroupSize, ( size.y + kConversionGroupSize - 1 ) / kConversionGroupSize, 1 };
    }

    auto VideoPlayer::HasPicture() const -> bool {
        return mOutput && mHasPicture;
    }

    auto VideoPlayer::HasConverted() const -> bool {
        return mCurrentFrame && mConvertedGeneration == mCurrentFrame->mGeneration;
    }

    auto VideoPlayer::GetDecodeWork() const -> eastl::span<const VideoDecodeWork> {
        return mDecodeWork;
    }

    auto VideoPlayer::GetPlayback() const -> const VideoPlaybackHandle & {
        return mPlayback;
    }

    auto VideoPlayer::GetCurrentFrame() const -> Ref<DecodedVideoFrame> {
        return mCurrentFrame;
    }

    auto VideoPlayer::GetTexture() const -> TextureHandle {
        return mOutput;
    }

    auto VideoPlayer::GetRevision() const -> u64 {
        return mRevision;
    }

    auto VideoPlayer::IsLate( const H264Picture &picture ) const -> bool {
        // Its display time is over once the next picture's starts, so it would never be selected.
        const auto end{ picture.GetPresentationTime().ToSeconds() + picture.GetDuration().ToSeconds() };
        return !picture.IsReference() && mPlayback->GetState() == PlaybackState::ePlaying &&
               !mPlayback->IsPosterFrameOnly() && end <= mPlayback->GetTimeSeconds();
    }

    auto VideoPlayer::GetSkippedPictureCount() const -> u64 {
        return mSkippedPictures;
    }
}// namespace mikoto::mediaplayer
