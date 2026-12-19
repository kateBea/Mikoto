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

#include <fdk-aac/aacdecoder_lib.h>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <MediaPlayer/Video/AacDecoder.hh>

namespace mikoto::mediaplayer {

    using namespace mikoto::core;

    // fdk-aac's decoder API: open for raw MP4 access units, configure from the track's
    // AudioSpecificConfig, then fill one access unit and decode the frames it completes.
    // https://github.com/mstorsjo/fdk-aac/blob/master/libAACdec/include/aacdecoder_lib.h

    // The largest frame fdk-aac produces: 2048 samples ( HE-AAC ) on up to 8 output channels.
    static constexpr usize kMaxFrameSamples{ 2048 * 8 };

    // INT_PCM is 16-bit in fdk-aac's default build; the audio engine mixes floats.
    static constexpr f32 kPcmScale{ 1.0f / 32768.0f };

    AacDecoder::AacDecoder( const AudioTrackInfo &track )
        : mTrack{ track }, mOutput( kMaxFrameSamples ) {
        mDecoder = aacDecoder_Open( TT_MP4_RAW, 1 );

        if ( !mDecoder ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot create the AAC decoder." );
        }

        auto *configuration{ const_cast<UCHAR *>( track.mCodecConfiguration.data() ) };
        const UINT size{ static_cast<UINT>( track.mCodecConfiguration.size() ) };
        const auto result{ aacDecoder_ConfigRaw( mDecoder, &configuration, &size ) };

        if ( result != AAC_DEC_OK ) {
            aacDecoder_Close( mDecoder );
            mDecoder = nullptr;
            MKT_THROW_RUNTIME_ERROR( string::Format( "This video's AAC configuration is not supported (fdk-aac error 0x{:x}).", static_cast<u32>( result ) ) );
        }
    }

    AacDecoder::~AacDecoder() {
        if ( mDecoder ) {
            aacDecoder_Close( mDecoder );
        }
    }

    auto AacDecoder::Decode( const EncodedPacket &packet ) -> eastl::vector<PcmBlock> {
        eastl::vector<PcmBlock> blocks{};

        auto *bytes{ const_cast<UCHAR *>( packet.mBytes.data() ) };
        const UINT size{ static_cast<UINT>( packet.mBytes.size() ) };
        UINT remaining{ size };

        if ( const auto result{ aacDecoder_Fill( mDecoder, &bytes, &size, &remaining ) }; result != AAC_DEC_OK ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot queue an AAC packet (fdk-aac error 0x{:x}).", static_cast<u32>( result ) ) );
        }

        // A raw access unit normally yields one frame;
        // later frames continue from the first's end.
        i64 frameOffset{};

        for ( ;; ) {
            const auto result{ aacDecoder_DecodeFrame( mDecoder, mOutput.data(), static_cast<INT>( mOutput.size() ), 0 ) };

            if ( result == AAC_DEC_NOT_ENOUGH_BITS ) {
                break;
            }

            if ( result != AAC_DEC_OK ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot decode an AAC frame (fdk-aac error 0x{:x}).", static_cast<u32>( result ) ) );
            }

            const auto *info{ aacDecoder_GetStreamInfo( mDecoder ) };

            if ( !info || info->numChannels <= 0 || info->sampleRate <= 0 || info->frameSize <= 0 ) {
                break;
            }

            const auto channels{ static_cast<u32>( info->numChannels ) };
            const auto frames{ static_cast<usize>( info->frameSize ) };

            PcmBlock block{};
            block.mSampleRate = static_cast<u32>( info->sampleRate );
            block.mChannels = channels;
            block.mSamples.resize( frames * channels );

            for ( usize sample{}; sample < block.mSamples.size(); ++sample ) {
                block.mSamples[sample] = static_cast<f32>( mOutput[sample] ) * kPcmScale;
            }

            // Stamp in the output rate: the packet's time plus the frames already produced from it.
            const auto start{ static_cast<i64>( packet.mPresentationTime.ToSeconds() * block.mSampleRate ) };
            block.mPresentationTime = { start + frameOffset, block.mSampleRate };
            frameOffset += static_cast<i64>( frames );

            blocks.push_back( eastl::move( block ) );
        }

        return blocks;
    }

    auto AacDecoder::Drain() -> eastl::vector<PcmBlock> {
        return {};
    }
}
