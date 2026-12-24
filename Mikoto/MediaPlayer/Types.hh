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

#ifndef MIKOTO_MEDIAPLAYER_TYPES_HH
#define MIKOTO_MEDIAPLAYER_TYPES_HH

#include <EASTL/vector.h>
#include <EASTL/optional.h>

#include <Core/Types.hh>

#include <Audio/AudioSettings.hh>

namespace mikoto::mediaplayer {

    /** A time in ticks of a track's own clock. */
    struct Timestamp {
        core::i64 mTicks{};
        core::u32 mTimeScale{ 1 };

        auto ToSeconds() const -> core::f64;
    };

    /** Picture or sound. */
    enum class TrackKind : core::u32 { eVideo, eAudio };
    /** How the sound is compressed. */
    enum class AudioCodec : core::u32 { eNone, eAac, eUnsupported };
    /** What a player is doing. */
    enum class PlaybackState : core::u32 { eLoading, eStopped, ePlaying, ePaused, eEnded, eFailed };

    /** A file's video track. */
    struct VideoTrackInfo {
        core::u32 mTrackIndex{};

        /** Displayed size, and the coded one it is cropped from. */
        core::u32 mWidth{};
        core::u32 mHeight{};
        core::u32 mCodedWidth{};
        core::u32 mCodedHeight{};
        core::u32 mCropLeft{};
        core::u32 mCropTop{};

        // Colour description, as H.273 codes.
        core::u32 mTransferCharacteristics{ 1 };
        core::u32 mMatrixCoefficients{ 1 };
        bool mFullRange{};

        core::float2 mChromaOffset{};

        // Container timing and packet framing.
        core::u32 mTimeScale{};
        core::u32 mNalLengthBytes{};

        eastl::vector<eastl::vector<core::ubyte>> mSequenceParameterSets{};
        eastl::vector<eastl::vector<core::ubyte>> mPictureParameterSets{};
    };

    /** A file's audio track. */
    struct AudioTrackInfo {
        AudioCodec mCodec{ AudioCodec::eNone };
        core::u32 mTrackIndex{};
        core::u32 mSampleRate{};
        core::u32 mChannels{};
        core::u32 mTimeScale{};

        /** ISO 639-2 code from the track header ( "eng", "jpn" ); "und" when the file does not say. */
        eastl::string mLanguage{};
        eastl::vector<core::ubyte> mCodecConfiguration{};
    };

    /** What a media file holds. */
    struct ClipInfo {
        VideoTrackInfo mVideo{};
        /** Every sound track, in file order; playback picks one ( PlaybackSettings::mAudioTrack ). */
        eastl::vector<AudioTrackInfo> mAudioTracks{};
        core::f64 mDurationSeconds{};
    };

    /** Where a compressed picture or sound lies in the file, and when it plays. */
    struct SampleInfo {
        core::u64 mOffset{};
        core::u32 mSize{};
        Timestamp mDecodeTime{};
        Timestamp mPresentationTime{};
        Timestamp mDuration{};
        bool mRandomAccess{};
    };

    /** A compressed picture or a piece of sound. */
    struct EncodedPacket {
        TrackKind mTrack{ TrackKind::eVideo };
        core::u64 mSampleIndex{};

        Timestamp mDecodeTime{};
        Timestamp mPresentationTime{};
        Timestamp mDuration{};

        eastl::vector<core::ubyte> mBytes{};
        bool mRandomAccess{};
    };

    /** How a video plays. */
    struct PlaybackSettings {
        bool mPlayOnStart{ true };
        bool mLooping{};
        bool mAudioEnabled{ true };
        /** Which of the clip's sound tracks plays; past the last one, the first. */
        core::u32 mAudioTrack{};

        /** How fast the media clock runs; the sound is resampled to match ( its pitch follows ). */
        core::f32 mSpeed{ 1.0f };
        
        /**
         * The sound comes from the screen's nearest point to the listener rather than its centre,
         * so a cinema screen or LED wall sounds as wide as it is.
         */
        bool mScreenSizedSound{};
        audio::SourceSettings mAudio{};
    };

    /** How the picture fills a screen whose aspect differs from the video's. */
    enum class VideoFit : core::u32 {
        eStretch, /**< fills the screen, distorting the picture */
        eFit,    /**< the whole picture, with borders ( letterbox, pillarbox ) */
        eFill,   /**< fills the screen, cropping the picture */
        eCount,
    };

    /** Quarter turns, clockwise. */
    enum class VideoRotation : core::u32 { e0, e90, e180, e270, eCount };

    /**
     * How a decoded frame becomes the RGB picture ( VideoPresent_Comp ): the part of the video
     * shown, turned and fitted to the screen, its colour, and the CRT look that bends and lines
     * it. A video material makes one ( material::VideoMaterialDescription::GetPicture ); a
     * standalone player can fill it directly.
     */
    struct VideoPictureSettings {
        /** Part of the video shown, in video UV: xy the top-left corner, zw the size. */
        core::float4 mCrop{ 0.0f, 0.0f, 1.0f, 1.0f };
        core::float3 mTint{ 1.0f };
        /** Fills the borders the fit mode leaves. */
        core::float3 mBorderColor{ 0.0f };
        VideoRotation mRotation{ VideoRotation::e0 };
        VideoFit mFit{ VideoFit::eStretch };
        /** Width over height of the screen; the fit modes compare it with the video's. */
        core::f32 mScreenAspect{ 16.0f / 9.0f };
        /** Exposure in stops, applied to the linear picture. */
        core::f32 mExposure{};
        core::f32 mContrast{ 1.0f };
        core::f32 mSaturation{ 1.0f };
        /** CRT only: scanline strength, barrel curvature and edge darkening. */
        core::f32 mScanlines{};
        core::f32 mCurvature{};
        core::f32 mVignette{};
        bool mFlipX{};
        bool mFlipY{};
        bool mCrt{};
        /** A mip chain per frame avoids shimmer at a distance. */
        bool mMipmaps{ true };

        auto operator==( const VideoPictureSettings &other ) const -> bool = default;
    };
}

#endif
