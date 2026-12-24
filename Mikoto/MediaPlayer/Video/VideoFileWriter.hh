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

#ifndef MIKOTO_MEDIAPLAYER_VIDEO_VIDEO_FILE_WRITER_HH
#define MIKOTO_MEDIAPLAYER_VIDEO_VIDEO_FILE_WRITER_HH

#include <fstream>

#include <EASTL/span.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <MediaPlayer/Video/AacEncoder.hh>

// minimp4's muxer.
struct MP4E_mux_tag;

namespace mikoto::mediaplayer {

    /** What the MP4 file will hold. */
    struct VideoFileDescription {
        filesystem::Path mFile{};
        core::uint2 mSize{};

        /** The H.264 stream's SPS and PPS, with start codes. */
        eastl::span<const core::ubyte> mParameterSets{};

        /** Without a sample rate the file has no sound. */
        core::u32 mSampleRate{};
        core::u32 mChannels{ 2 };
    };

    /** Writes an MP4 file from encoded H.264 pictures and raw sound, which it encodes to AAC. */
    class VideoFileWriter final : public core::INonCopyable {
    public:
        /** @throws core::RuntimeException If the file cannot be created. */
        explicit VideoFileWriter( const VideoFileDescription &description );

        /** Adds a picture that shows from @p time, in seconds, until the next one's.
         * @param picture Its NAL units, with start codes. */
        auto WritePicture( eastl::span<const core::ubyte> picture, core::f64 time ) -> void;

        /** Adds interleaved samples after the ones before. */
        auto WriteSound( eastl::span<const core::f32> samples ) -> void;

        /** Completes the file. @param end When the last picture stops showing, in seconds.
         * @throws core::RuntimeException If not everything could be written. */
        auto Finish( core::f64 end ) -> void;

        /** A file that was not finished stays, but no player opens it. */
        ~VideoFileWriter();

    private:
        // [Internal usage]
        auto WriteHeldPicture( core::i64 end ) -> void;
        auto WriteSoundFrames( const eastl::vector<AacEncoder::Frame> &frames ) -> void;

        static auto WriteBytes( core::i64 offset, const void *bytes, core::usize size, void *self ) -> int;

    private:
        std::ofstream mFile{};
        ::MP4E_mux_tag *mMuxer{};

        int mVideoTrack{};
        int mSoundTrack{};
        eastl::unique_ptr<AacEncoder> mSoundEncoder{};

        // The last picture, held until the next one says how long it shows. Its NAL units have their
        // length in front, as MP4 wants them.
        eastl::vector<core::ubyte> mHeldPicture{};
        core::i64 mHeldTime{};
        bool mHeldIsKeyFrame{};
    };
}// namespace mikoto::mediaplayer

#endif// MIKOTO_MEDIAPLAYER_VIDEO_VIDEO_FILE_WRITER_HH
