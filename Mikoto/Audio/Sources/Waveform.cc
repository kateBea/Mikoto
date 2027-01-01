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

#include <filesystem>

#include <EASTL/algorithm.h>
#include <EASTL/unique_ptr.h>

#include <miniaudio.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Math/Math.hh>

#include <Audio/Waveform.hh>

namespace mikoto::audio {

    using namespace mikoto::core;

    static constexpr ma_uint64 kBlockFrames{ 4096 };

    /** A sound file, read from its start to its end. */
    class WaveformReader final {
    public:
        explicit WaveformReader( const filesystem::Path &path ) {
            const ma_decoder_config config{ ma_decoder_config_init( ma_format_f32, 0, 0 ) };
            const auto native{ path.GetPathTyped<std::filesystem::path>() };
#if defined( MIKOTO_PLATFORM_WINDOWS )
            const ma_result opened{ ma_decoder_init_file_w( native.c_str(), &config, &mDecoder ) };
#else
            const ma_result opened{ ma_decoder_init_file( native.c_str(), &config, &mDecoder ) };
#endif
            if ( opened != MA_SUCCESS ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot decode '{}': {}", path.GetC_Str(), ma_result_description( opened ) ) );
            }

            mOwner.reset( &mDecoder );

            if ( ma_decoder_get_data_format( &mDecoder, nullptr, &mChannels, &mSampleRate, nullptr, 0 ) != MA_SUCCESS || !mChannels || mChannels > MA_MAX_CHANNELS ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "'{}' has no channels that can be played.", path.GetC_Str() ) );
            }

            mSamples.resize( usize{ kBlockFrames } * mChannels );
        }

        /** The next samples; none at the end. */
        MKT_NODISCARD auto Read() -> eastl::span<const f32> {
            ma_uint64 frames{};

            if ( const ma_result result{ ma_decoder_read_pcm_frames( &mDecoder, mSamples.data(), kBlockFrames, &frames ) }; result != MA_SUCCESS && result != MA_AT_END ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot read a sound: {}", ma_result_description( result ) ) );
            }

            return { mSamples.data(), usize{ frames } * mChannels };
        }

        // Some formats don't say how long they are,
        // those are read once to count.
        MKT_NODISCARD auto CountFrames() -> u64 {
            ma_uint64 count{};
            const ma_result result{ ma_decoder_get_length_in_pcm_frames( &mDecoder, &count ) };
            Rewind();

            if ( result == MA_SUCCESS && count > 0 ) {
                return count;
            }

            count = 0;

            for ( auto samples{ Read() }; !samples.empty(); samples = Read() ) {
                count += samples.size() / mChannels;
            }

            Rewind();
            return count;
        }

        MKT_NODISCARD auto GetChannels() const -> u32 { return mChannels; }
        MKT_NODISCARD auto GetSampleRate() const -> u32 { return mSampleRate; }

    private:
        // [Internal usage]
        auto Rewind() -> void {
            if ( ma_decoder_seek_to_pcm_frame( &mDecoder, 0 ) != MA_SUCCESS ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot read a sound from its start again." );
            }
        }

    private:
        ma_decoder mDecoder{};
        ma_uint32 mChannels{};
        ma_uint32 mSampleRate{};
        
        eastl::vector<f32> mSamples{};

        eastl::unique_ptr<ma_decoder, decltype( &ma_decoder_uninit )> mOwner{ nullptr, ma_decoder_uninit };
    };

    auto ReadWaveform( const filesystem::Path &path, const u32 pieces ) -> Waveform {
        MKT_BEGIN_PROFILER();
        WaveformReader reader{ path };
        const auto frames{ reader.CountFrames() };

        if ( frames == 0 || pieces == 0 ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "'{}' has no sound.", path.GetC_Str() ) );
        }

        const auto count{ eastl::min( frames, u64{ pieces } ) };
        const auto channels{ reader.GetChannels() };
        Waveform waveform{
            .mRanges = eastl::vector<float2>( count, float2{} ),
            .mSeconds = static_cast<f32>( static_cast<f64>( frames ) / glm::max( reader.GetSampleRate(), 1u ) ),
            .mChannels = channels,
            .mSampleRate = reader.GetSampleRate(),
        };

        for ( auto &side: waveform.mSides ) {
            side.resize( channels > 1 ? count : 0, float2{} );
        }

        const auto widen{ []( float2 &range, const f32 sample ) { range = { glm::min( range.x, sample ), glm::max( range.y, sample ) }; } };

        // Dividing first keeps very long files from overflowing.
        const auto getEnd{ [&]( const u64 piece ) { return ( frames / count ) * ( piece + 1 ) + ( frames % count ) * ( piece + 1 ) / count; } };
        u64 frame{};
        u64 piece{};

        for ( auto samples{ reader.Read() }; !samples.empty(); samples = reader.Read() ) {
            for ( usize index{}; index < samples.size(); index += channels, ++frame ) {
                while ( piece + 1 < count && frame >= getEnd( piece ) ) {
                    ++piece;
                }

                auto &range{ waveform.mRanges[piece] };

                for ( u32 channel{}; channel < channels; ++channel ) {
                    const auto sample{ glm::clamp( samples[index + channel], -1.0f, 1.0f ) };
                    widen( range, sample );

                    if ( channels > 1 && channel < waveform.mSides.size() ) {
                        widen( waveform.mSides[channel][piece], sample );
                    }
                }
            }
        }

        for ( const auto &range: waveform.mRanges ) {
            waveform.mPeak = glm::max( waveform.mPeak, glm::max( -range.x, range.y ) );
        }

        return waveform;
    }

}// namespace mikoto::audio
