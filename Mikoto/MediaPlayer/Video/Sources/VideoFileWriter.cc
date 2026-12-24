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
#include <cstring>
#include <filesystem>

#include <EASTL/algorithm.h>

#include <h264.h>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <MediaPlayer/Video/VideoFileWriter.hh>

// AssetVideo.cc compiles it, with the same switch.
#define MP4D_64BIT_SUPPORTED 1
#include <Vendor/minimp4/minimp4.h>

namespace mikoto::mediaplayer {

    using namespace mikoto::core;

    // Units of the video track a second; the usual one, which all common frame rates divide.
    static constexpr u32 kVideoTimeScale{ 90000 };

    static constexpr usize kLengthBytes{ 4 };
    static constexpr ubyte kNalTypeMask{ 0x1F };

    static constexpr unsigned char kLanguage[4]{ 'u', 'n', 'd', 0 };

    static auto GetNalType( const eastl::span<const ubyte> nal ) -> int {
        return nal.front() & kNalTypeMask;
    }

    // Splits a byte stream at its start codes: two or more zeros and a one.
    static auto SplitNals( const eastl::span<const ubyte> stream ) -> eastl::vector<eastl::span<const ubyte>> {
        eastl::vector<eastl::span<const ubyte>> nals{};
        usize begin{};
        usize zeros{};
        bool inside{};

        const auto finish{ [&]( usize end ) {
            // Zeros at the end belong to the next start code.
            while ( end > begin && stream[end - 1] == 0 ) {
                --end;
            }

            if ( inside && end > begin ) {
                nals.push_back( { stream.data() + begin, end - begin } );
            }
        } };

        for ( usize index{}; index < stream.size(); ++index ) {
            if ( stream[index] == 1 && zeros >= 2 ) {
                finish( index );
                begin = index + 1;
                inside = true;
            }

            zeros = stream[index] == 0 ? zeros + 1 : 0;
        }

        finish( stream.size() );
        return nals;
    }

    VideoFileWriter::VideoFileWriter( const VideoFileDescription &description ) {
        const std::filesystem::path path{ reinterpret_cast<const char8_t *>( description.mFile.GetC_Str() ) };

        std::error_code error{};
        std::filesystem::create_directories( path.parent_path(), error );
        mFile.open( path, std::ios::binary | std::ios::trunc );

        if ( !mFile ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot create the video '{}'.", description.mFile.GetC_Str() ) );
        }

        // The encoder may throw, and a muxer without tracks cannot be closed.
        if ( description.mSampleRate != 0 ) {
            mSoundEncoder = eastl::make_unique<AacEncoder>( description.mSampleRate, description.mChannels );
        }

        mMuxer = MP4E_open( 0, 0, this, &WriteBytes );

        if ( !mMuxer ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot start an MP4 file." );
        }

        MP4E_track_t video{};
        std::memcpy( video.language, kLanguage, sizeof( kLanguage ) );
        video.object_type_indication = MP4_OBJECT_TYPE_AVC;
        video.track_media_kind = e_video;
        video.time_scale = kVideoTimeScale;
        video.u.v.width = static_cast<int>( description.mSize.x );
        video.u.v.height = static_cast<int>( description.mSize.y );
        mVideoTrack = MP4E_add_track( mMuxer, &video );

        for ( const auto nal: SplitNals( description.mParameterSets ) ) {
            const auto type{ GetNalType( nal ) };

            if ( type == h264::NAL_UNIT_TYPE_SPS ) {
                MP4E_set_sps( mMuxer, mVideoTrack, nal.data(), static_cast<int>( nal.size() ) );
            }
            else if ( type == h264::NAL_UNIT_TYPE_PPS ) {
                MP4E_set_pps( mMuxer, mVideoTrack, nal.data(), static_cast<int>( nal.size() ) );
            }
        }

        if ( mSoundEncoder ) {
            MP4E_track_t sound{};
            std::memcpy( sound.language, kLanguage, sizeof( kLanguage ) );
            sound.object_type_indication = MP4_OBJECT_TYPE_AUDIO_ISO_IEC_14496_3;
            sound.track_media_kind = e_audio;
            sound.time_scale = description.mSampleRate;
            sound.default_duration = mSoundEncoder->GetFrameLength();
            sound.u.a.channelcount = description.mChannels;
            mSoundTrack = MP4E_add_track( mMuxer, &sound );

            const auto configuration{ mSoundEncoder->GetConfiguration() };
            MP4E_set_dsi( mMuxer, mSoundTrack, configuration.data(), static_cast<int>( configuration.size() ) );
        }
    }

    VideoFileWriter::~VideoFileWriter() {
        if ( mMuxer ) {
            MP4E_close( mMuxer );
        }
    }

    auto VideoFileWriter::WriteBytes( const i64 offset, const void *bytes, const usize size, void *self ) -> int {
        auto &file{ static_cast<VideoFileWriter *>( self )->mFile };
        file.seekp( offset );
        file.write( static_cast<const char *>( bytes ), static_cast<std::streamsize>( size ) );
        return file ? 0 : 1;
    }

    auto VideoFileWriter::WritePicture( const eastl::span<const ubyte> picture, const f64 time ) -> void {
        const auto start{ static_cast<i64>( std::llround( time * kVideoTimeScale ) ) };
        WriteHeldPicture( start );
        mHeldTime = start;
        mHeldIsKeyFrame = false;

        for ( const auto nal: SplitNals( picture ) ) {
            const auto type{ GetNalType( nal ) };

            // The parameter sets are the track's.
            if ( type == h264::NAL_UNIT_TYPE_SPS || type == h264::NAL_UNIT_TYPE_PPS ) {
                continue;
            }

            mHeldIsKeyFrame |= type == h264::NAL_UNIT_TYPE_CODED_SLICE_IDR;

            for ( usize byte{ kLengthBytes }; byte > 0; --byte ) {
                mHeldPicture.push_back( static_cast<ubyte>( nal.size() >> ( ( byte - 1 ) * 8 ) ) );
            }

            mHeldPicture.insert( mHeldPicture.end(), nal.begin(), nal.end() );
        }
    }

    auto VideoFileWriter::WriteHeldPicture( const i64 end ) -> void {
        if ( mHeldPicture.empty() ) {
            return;
        }

        const auto duration{ static_cast<int>( eastl::max<i64>( end - mHeldTime, 1 ) ) };
        const auto status{ MP4E_put_sample( mMuxer, mVideoTrack, mHeldPicture.data(), static_cast<int>( mHeldPicture.size() ), duration,
            mHeldIsKeyFrame ? MP4E_SAMPLE_RANDOM_ACCESS : MP4E_SAMPLE_DEFAULT ) };
        mHeldPicture.clear();

        if ( status != MP4E_STATUS_OK ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot write the video; the disk may be full." );
        }
    }

    auto VideoFileWriter::WriteSound( const eastl::span<const f32> samples ) -> void {
        if ( mSoundEncoder ) {
            WriteSoundFrames( mSoundEncoder->Encode( samples ) );
        }
    }

    auto VideoFileWriter::WriteSoundFrames( const eastl::vector<AacEncoder::Frame> &frames ) -> void {
        for ( const auto &frame: frames ) {
            const auto status{ MP4E_put_sample( mMuxer, mSoundTrack, frame.data(), static_cast<int>( frame.size() ),
                static_cast<int>( mSoundEncoder->GetFrameLength() ), MP4E_SAMPLE_RANDOM_ACCESS ) };

            if ( status != MP4E_STATUS_OK ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot write the video's sound; the disk may be full." );
            }
        }
    }

    auto VideoFileWriter::Finish( const f64 end ) -> void {
        WriteHeldPicture( static_cast<i64>( std::llround( end * kVideoTimeScale ) ) );

        if ( mSoundEncoder ) {
            WriteSoundFrames( mSoundEncoder->Finish() );
        }

        const auto status{ MP4E_close( mMuxer ) };
        mMuxer = nullptr;
        mFile.close();

        if ( status != MP4E_STATUS_OK || !mFile ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot complete the video; the disk may be full." );
        }
    }
}// namespace mikoto::mediaplayer
