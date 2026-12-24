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

#include <Core/Exception.hh>

#include <MediaPlayer/Video/AacEncoder.hh>

// https://github.com/mstorsjo/fdk-aac/blob/master/documentation/aacEncoder.pdf

namespace mikoto::mediaplayer {

    using namespace mikoto::core;

    static constexpr UINT kAacLowComplexity{ 2 };
    static constexpr UINT kInterleavedByFile{ 1 };// WAV's channel order
    static constexpr UINT kBitratePerChannel{ 96000 };

    static constexpr f32 kSampleScale{ 32767.0f };

    static auto SetParameter( ::AACENCODER *encoder, AACENC_PARAM parameter, UINT value ) -> void {
        if ( aacEncoder_SetParam( encoder, parameter, value ) != AACENC_OK ) {
            MKT_THROW_RUNTIME_ERROR( "The AAC encoder does not take this sample rate or channel count." );
        }
    }

    AacEncoder::AacEncoder( const u32 sampleRate, const u32 channels )
        : mChannels{ channels } {
        if ( aacEncOpen( &mEncoder, 0, channels ) != AACENC_OK ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot create an AAC encoder." );
        }

        try {
            SetParameter( mEncoder, AACENC_AOT, kAacLowComplexity );
            SetParameter( mEncoder, AACENC_SAMPLERATE, sampleRate );
            SetParameter( mEncoder, AACENC_CHANNELMODE, channels == 1 ? MODE_1 : MODE_2 );
            SetParameter( mEncoder, AACENC_CHANNELORDER, kInterleavedByFile );
            SetParameter( mEncoder, AACENC_BITRATE, kBitratePerChannel * channels );
            SetParameter( mEncoder, AACENC_TRANSMUX, TT_MP4_RAW );
            SetParameter( mEncoder, AACENC_AFTERBURNER, 1 );

            if ( aacEncEncode( mEncoder, nullptr, nullptr, nullptr, nullptr ) != AACENC_OK || aacEncInfo( mEncoder, &mInfo ) != AACENC_OK ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot start the AAC encoder." );
            }
        } catch ( ... ) {
            aacEncClose( &mEncoder );
            throw;
        }

        mSkip = usize{ mInfo.nDelay } * mChannels;
    }

    AacEncoder::~AacEncoder() {
        aacEncClose( &mEncoder );
    }

    auto AacEncoder::Encode( const eastl::span<const f32> samples ) -> eastl::vector<Frame> {
        const auto skipped{ eastl::min<usize>( mSkip, samples.size() ) };
        mSkip -= skipped;

        for ( usize index{ skipped }; index < samples.size(); ++index ) {
            mPending.push_back( static_cast<INT_PCM>( std::lround( eastl::clamp( samples[index], -1.0f, 1.0f ) * kSampleScale ) ) );
        }

        eastl::vector<Frame> frames{};
        const auto frameSamples{ usize{ mInfo.frameLength } * mChannels };

        while ( mPending.size() >= frameSamples ) {
            ( void )EncodeFrame( frameSamples, frames );
        }

        return frames;
    }

    auto AacEncoder::Finish() -> eastl::vector<Frame> {
        eastl::vector<Frame> frames{};

        if ( !mPending.empty() ) {
            ( void )EncodeFrame( mPending.size(), frames );
        }

        while ( EncodeFrame( 0, frames ) ) {
        }

        return frames;
    }

    auto AacEncoder::EncodeFrame( const usize sampleCount, eastl::vector<Frame> &frames ) -> bool {
        Frame frame( mInfo.maxOutBufBytes );

        // One buffer in and one out; the API takes them as arrays.
        void *inputData{ mPending.data() };
        INT inputKind{ IN_AUDIO_DATA };
        INT inputBytes{ static_cast<INT>( sampleCount * sizeof( INT_PCM ) ) };
        INT inputElementBytes{ sizeof( INT_PCM ) };

        AACENC_BufDesc input{};
        input.numBufs = 1;
        input.bufs = &inputData;
        input.bufferIdentifiers = &inputKind;
        input.bufSizes = &inputBytes;
        input.bufElSizes = &inputElementBytes;

        void *outputData{ frame.data() };
        INT outputKind{ OUT_BITSTREAM_DATA };
        INT outputBytes{ static_cast<INT>( frame.size() ) };
        INT outputElementBytes{ 1 };

        AACENC_BufDesc output{};
        output.numBufs = 1;
        output.bufs = &outputData;
        output.bufferIdentifiers = &outputKind;
        output.bufSizes = &outputBytes;
        output.bufElSizes = &outputElementBytes;

        AACENC_InArgs arguments{};
        arguments.numInSamples = sampleCount > 0 ? static_cast<INT>( sampleCount ) : -1;// -1 ends the sound

        AACENC_OutArgs result{};
        const auto status{ aacEncEncode( mEncoder, &input, &output, &arguments, &result ) };

        if ( status == AACENC_ENCODE_EOF ) {
            return false;
        }

        if ( status != AACENC_OK ) {
            MKT_THROW_RUNTIME_ERROR( "The AAC encoder failed." );
        }

        mPending.erase( mPending.begin(), mPending.begin() + eastl::max( result.numInSamples, 0 ) );

        if ( result.numOutBytes > 0 ) {
            frame.resize( result.numOutBytes );
            frames.push_back( eastl::move( frame ) );
        }

        return result.numOutBytes > 0 || sampleCount == 0;
    }

    auto AacEncoder::GetFrameLength() const -> u32 {
        return mInfo.frameLength;
    }

    auto AacEncoder::GetConfiguration() const -> eastl::span<const ubyte> {
        return { mInfo.confBuf, mInfo.confSize };
    }
}// namespace mikoto::mediaplayer
