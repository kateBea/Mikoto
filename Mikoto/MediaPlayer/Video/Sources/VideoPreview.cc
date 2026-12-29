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

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <filesystem>

#include <EASTL/algorithm.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Exception.hh>
#include <Core/Platform.hh>
#include <Core/String.hh>

#include <MediaPlayer/Video/AacDecoder.hh>
#include <MediaPlayer/Video/VideoPreview.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )
#include <Platform/Windows/Windows.hh>

#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#endif

namespace mikoto::mediaplayer {

#if defined( MIKOTO_PLATFORM_WINDOWS )

    using Microsoft::WRL::ComPtr;

    static auto CheckPreviewResult( HRESULT result, core::cstr operation ) -> void {
        if ( FAILED( result ) ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "{} (HRESULT 0x{:08x})", operation, static_cast<core::u32>( result ) ) );
        }
    }

    class PreviewMediaSession final {
    public:
        explicit PreviewMediaSession() {
            const auto com{ CoInitializeEx( nullptr, COINIT_MULTITHREADED ) };

            // A caller already in an STA can still use a synchronous Source Reader.
            if ( com != RPC_E_CHANGED_MODE ) {
                CheckPreviewResult( com, "Initialize video preview COM" );
            }

            mOwnsCom = SUCCEEDED( com );
            const auto startup{ MFStartup( MF_VERSION, MFSTARTUP_LITE ) };

            if ( FAILED( startup ) ) {
                if ( mOwnsCom ) {
                    CoUninitialize();
                }

                CheckPreviewResult( startup, "Initialize video preview Media Foundation" );
            }
        }

        ~PreviewMediaSession() {
            MFShutdown();

            if ( mOwnsCom ) {
                CoUninitialize();
            }
        }

    private:
        bool mOwnsCom{};
    };

#endif

#if defined( MIKOTO_PLATFORM_WINDOWS )

    /** Where a picture goes to in a larger image. */
    struct PictureRegion {
        eastl::span<core::ubyte> mPixels{};
        core::u32 mImageWidth{};
        core::u32 mLeft{};
        core::u32 mWidth{};
        core::u32 mHeight{};
    };

    /** A video's pictures as RGB, decoded on the CPU. Times are in units of 100 ns. */
    class PreviewReader final {
    public:
        explicit PreviewReader( const filesystem::Path &path ) {
            ComPtr<IMFAttributes> attributes{};
            CheckPreviewResult( MFCreateAttributes( &attributes, 2 ), "Create video preview attributes" );
            CheckPreviewResult( attributes->SetUINT32( MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE ), "Enable preview colour conversion" );
            CheckPreviewResult( attributes->SetUINT32( MF_SOURCE_READER_DISABLE_DXVA, TRUE ), "Select CPU preview decoding" );

            const auto native{ path.GetPathTyped<std::filesystem::path>().wstring() };
            CheckPreviewResult( MFCreateSourceReaderFromURL( native.c_str(), attributes.Get(), &mReader ), "Open video preview" );
            CheckPreviewResult( mReader->SetStreamSelection( MF_SOURCE_READER_ALL_STREAMS, FALSE ), "Disable preview media streams" );
            CheckPreviewResult( mReader->SetStreamSelection( MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE ), "Select preview video stream" );

            ComPtr<IMFMediaType> output{};
            CheckPreviewResult( MFCreateMediaType( &output ), "Create video preview format" );
            CheckPreviewResult( output->SetGUID( MF_MT_MAJOR_TYPE, MFMediaType_Video ), "Set preview media type" );
            CheckPreviewResult( output->SetGUID( MF_MT_SUBTYPE, MFVideoFormat_RGB32 ), "Set preview RGB format" );
            CheckPreviewResult( mReader->SetCurrentMediaType( MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, output.Get() ), "Configure video preview decoder" );
        }

        MKT_NODISCARD auto GetDuration() -> LONGLONG {
            PROPVARIANT duration{};
            LONGLONG length{};

            if ( SUCCEEDED( mReader->GetPresentationAttribute( MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &duration ) ) && duration.vt == VT_UI8 ) {
                length = static_cast<LONGLONG>( duration.uhVal.QuadPart );
            }

            PropVariantClear( &duration );
            return length;
        }

        /** Goes to the last picture before the time that can be decoded without others. */
        auto Seek( const LONGLONG time ) -> bool {
            PROPVARIANT position{};
            position.vt = VT_I8;
            position.hVal.QuadPart = time;
            return SUCCEEDED( mReader->SetCurrentPosition( GUID_NULL, position ) );
        }

        /** Decodes until the picture of that time. The last one there is, if the clip ends or that takes too many. */
        auto ReadUntil( const LONGLONG time ) -> void {
            static constexpr core::u32 kMostPictures{ 240 };

            for ( core::u32 attempt{}; attempt < kMostPictures && ( !mSample || mTime < time ); ++attempt ) {
                ComPtr<IMFSample> candidate{};
                DWORD flags{};
                LONGLONG timestamp{};
                CheckPreviewResult( mReader->ReadSample( MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &timestamp, &candidate ), "Decode video preview frame" );

                if ( candidate ) {
                    mSample = candidate;
                    mTime = timestamp;
                }

                if ( flags & MF_SOURCE_READERF_ENDOFSTREAM ) {
                    break;
                }
            }

            if ( !mSample ) {
                MKT_THROW_RUNTIME_ERROR( "The video has no decodable preview frame." );
            }

            UpdateSize();
        }

        MKT_NODISCARD auto GetWidth() const -> core::u32 { return mWidth; }
        MKT_NODISCARD auto GetHeight() const -> core::u32 { return mHeight; }

        /** The time of the picture that was read last. */
        MKT_NODISCARD auto GetTime() const -> LONGLONG { return mTime; }

        /** Copies the picture that was read last, scaled to the region. */
        auto CopyPicture( const PictureRegion &region ) const -> void {
            ComPtr<IMFMediaBuffer> buffer{};
            CheckPreviewResult( mSample->ConvertToContiguousBuffer( &buffer ), "Access video preview pixels" );
            ComPtr<IMF2DBuffer> surface{};
            BYTE *scanline{};
            LONG stride{};
            const auto rowBytes{ static_cast<core::i64>( mWidth ) * 4 };

            // Lock2D defines scanline zero as the displayed top row, even for bottom-up RGB buffers.
            // https://learn.microsoft.com/en-us/windows/win32/api/mfobjects/nf-mfobjects-imf2dbuffer-lock2d
            if ( SUCCEEDED( buffer.As( &surface ) ) ) {
                CheckPreviewResult( surface->Lock2D( &scanline, &stride ), "Map video preview surface" );
                const bool fits{ std::abs( static_cast<core::i64>( stride ) ) >= rowBytes };

                if ( fits ) {
                    CopyRows( scanline, stride, region );
                }

                surface->Unlock2D();

                if ( !fits ) {
                    MKT_THROW_RUNTIME_ERROR( "Invalid video preview surface stride." );
                }

                return;
            }

            stride = GetPackedStride();
            const auto step{ std::abs( static_cast<core::i64>( stride ) ) };
            DWORD bytes{};
            CheckPreviewResult( buffer->Lock( &scanline, nullptr, &bytes ), "Map video preview pixels" );
            const bool fits{ step >= rowBytes && ( static_cast<core::i64>( mHeight ) - 1 ) * step + rowBytes <= bytes };

            if ( fits ) {
                CopyRows( stride < 0 ? scanline + ( static_cast<core::i64>( mHeight ) - 1 ) * step : scanline, stride, region );
            }

            buffer->Unlock();

            if ( !fits ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid video preview pixel stride." );
            }
        }

    private:
        // [Internal usage]
        auto UpdateSize() -> void {
            mOutput.Reset();
            CheckPreviewResult( mReader->GetCurrentMediaType( MF_SOURCE_READER_FIRST_VIDEO_STREAM, &mOutput ), "Query video preview format" );
            CheckPreviewResult( MFGetAttributeSize( mOutput.Get(), MF_MT_FRAME_SIZE, &mWidth, &mHeight ), "Query video preview dimensions" );

            if ( !mWidth || !mHeight || mWidth > kLargestAxis || mHeight > kLargestAxis ) {
                MKT_THROW_RUNTIME_ERROR( "Unsupported video preview dimensions." );
            }
        }

        MKT_NODISCARD auto GetPackedStride() const -> LONG {
            UINT32 packed{};

            if ( SUCCEEDED( mOutput->GetUINT32( MF_MT_DEFAULT_STRIDE, &packed ) ) ) {
                return static_cast<LONG>( packed );
            }

            LONG stride{};
            CheckPreviewResult( MFGetStrideForBitmapInfoHeader( MFVideoFormat_RGB32.Data1, mWidth, &stride ), "Query video preview stride" );
            return stride;
        }

        // Every pixel is the mean of those it covers. The rows are BGRX.
        auto CopyRows( const BYTE *top, const LONG stride, const PictureRegion &region ) const -> void {
            for ( core::u32 y{}; y < region.mHeight; ++y ) {
                const auto firstRow{ static_cast<core::u32>( core::u64{ y } * mHeight / region.mHeight ) };
                const auto lastRow{ eastl::max( static_cast<core::u32>( core::u64{ y + 1 } * mHeight / region.mHeight ), firstRow + 1 ) };

                for ( core::u32 x{}; x < region.mWidth; ++x ) {
                    const auto firstColumn{ static_cast<core::u32>( core::u64{ x } * mWidth / region.mWidth ) };
                    const auto lastColumn{ eastl::max( static_cast<core::u32>( core::u64{ x + 1 } * mWidth / region.mWidth ), firstColumn + 1 ) };
                    core::u64 blue{};
                    core::u64 green{};
                    core::u64 red{};

                    for ( auto row{ firstRow }; row < lastRow; ++row ) {
                        const auto *source{ top + static_cast<core::i64>( row ) * stride + core::usize{ firstColumn } * 4 };

                        for ( auto column{ firstColumn }; column < lastColumn; ++column, source += 4 ) {
                            blue += source[0];
                            green += source[1];
                            red += source[2];
                        }
                    }

                    const auto count{ core::u64{ lastRow - firstRow } * ( lastColumn - firstColumn ) };
                    auto *destination{ region.mPixels.data() + ( core::usize{ y } * region.mImageWidth + region.mLeft + x ) * 4 };
                    destination[0] = static_cast<core::ubyte>( red / count );
                    destination[1] = static_cast<core::ubyte>( green / count );
                    destination[2] = static_cast<core::ubyte>( blue / count );
                    destination[3] = 255;
                }
            }
        }

    private:
        static constexpr UINT32 kLargestAxis{ 8192 };

        // The session goes last: all others belong to it.
        PreviewMediaSession mSession{};
        ComPtr<IMFSourceReader> mReader{};
        ComPtr<IMFMediaType> mOutput{};
        ComPtr<IMFSample> mSample{};
        LONGLONG mTime{};
        UINT32 mWidth{};
        UINT32 mHeight{};
    };

    static auto MakePreviewImage( const eastl::vector<core::ubyte> &pixels, const core::u32 width, const core::u32 height ) -> asset::ImageHandle {
        auto image{ asset::ImageHandle::New() };
        image->mWidth = width;
        image->mHeight = height;
        image->mChannels = 4;
        image->mFormat = asset::ImageFormat::eRGBA8_UINT;
        image->mBufferSpan = memory::BufferSpanHandle::New( pixels.data(), pixels.size() );
        return image;
    }

#endif

    auto DecodeVideoPreview( const filesystem::Path& path ) -> asset::ImageHandle {
#if defined( MIKOTO_PLATFORM_WINDOWS )
        // Avoid a black opening frame without scanning the clip: a tenth of it, but at most two seconds.
        static constexpr LONGLONG kLatest{ 20'000'000 };

        PreviewReader reader{ path };
        auto target{ eastl::min( reader.GetDuration() / 10, kLatest ) };

        if ( target > 0 && !reader.Seek( target ) ) {
            target = 0;
        }

        reader.ReadUntil( target );
        const auto width{ reader.GetWidth() };
        const auto height{ reader.GetHeight() };
        eastl::vector<core::ubyte> pixels( core::usize{ width } * height * 4 );
        reader.CopyPicture( {
            .mPixels = pixels,
            .mImageWidth = width,
            .mWidth = width,
            .mHeight = height,
        } );
        return MakePreviewImage( pixels, width, height );
#else
        MKT_THROW_RUNTIME_ERROR( "Video previews require a platform frame decoder." );
#endif
    }

    auto DecodeVideoStrip( const asset::VideoClip &clip, const core::u32 count, const core::u32 height ) -> asset::ImageHandle {
#if defined( MIKOTO_PLATFORM_WINDOWS )
        static constexpr core::f64 kUnitsPerSecond{ 1.0e7 };

        PreviewReader reader{ clip.GetPath() };
        const auto &track{ clip.GetInfo().mVideo };
        const auto samples{ clip.GetSamples( TrackKind::eVideo ) };
        const auto width{ eastl::max( static_cast<core::u32>( core::u64{ height } * track.mWidth / eastl::max( track.mHeight, 1u ) ), 1u ) };
        const auto imageWidth{ width * count };
        eastl::vector<core::ubyte> pixels( core::usize{ imageWidth } * height * 4 );

        for ( core::u32 picture{}; picture < count; ++picture ) {
            // The middle of the part that it stands for.
            const auto seconds{ clip.GetInfo().mDurationSeconds * ( picture + 0.5 ) / count };
            const auto time{ static_cast<LONGLONG>( seconds * kUnitsPerSecond ) };
            const auto start{ clip.FindRandomAccessSample( seconds ) };
            const auto startTime{ start < samples.size() ? static_cast<LONGLONG>( samples[start].mPresentationTime.ToSeconds() * kUnitsPerSecond ) : 0 };

            // Going on is faster than going back to the same start again.
            if ( picture == 0 || startTime > reader.GetTime() ) {
                ( void )reader.Seek( time );
            }

            reader.ReadUntil( time );
            reader.CopyPicture( {
                .mPixels = pixels,
                .mImageWidth = imageWidth,
                .mLeft = picture * width,
                .mWidth = width,
                .mHeight = height,
            } );
        }

        return MakePreviewImage( pixels, imageWidth, height );
#else
        MKT_THROW_RUNTIME_ERROR( "Video previews require a platform frame decoder." );
#endif
    }

    auto ReadVideoWaveform( const asset::VideoClip &clip, const core::u32 track, const core::u32 pieces, const eastl::function<bool()> &isWanted ) -> audio::Waveform {
        const auto &tracks{ clip.GetInfo().mAudioTracks };
        const auto duration{ clip.GetInfo().mDurationSeconds };

        if ( track >= tracks.size() || tracks[track].mCodec != AudioCodec::eAac || duration <= 0.0 || pieces == 0 ) {
            MKT_THROW_RUNTIME_ERROR( "The video has no sound that can be read." );
        }

        audio::Waveform waveform{
            .mRanges = eastl::vector<core::float2>( pieces, core::float2{} ),
            .mSeconds = static_cast<core::f32>( duration ),
            .mChannels = tracks[track].mChannels,
            .mSampleRate = tracks[track].mSampleRate,
        };

        AacDecoder decoder{ tracks[track] };
        const auto packets{ clip.GetSamples( TrackKind::eAudio, track ).size() };
        EncodedPacket packet{};

        for ( core::u64 index{}; index < packets && isWanted(); ++index ) {
            if ( !clip.ReadSample( TrackKind::eAudio, index, packet, track ) ) {
                break;
            }

            for ( const auto &block: decoder.Decode( packet ) ) {
                const auto step{ 1.0 / eastl::max( block.mSampleRate, 1u ) };
                auto time{ block.mPresentationTime.ToSeconds() };

                for ( core::usize sample{}; sample < block.mSamples.size(); sample += block.mChannels, time += step ) {
                    auto &range{ waveform.mRanges[static_cast<core::usize>( eastl::clamp( time / duration * pieces, 0.0, pieces - 1.0 ) )] };

                    for ( core::u32 channel{}; channel < block.mChannels; ++channel ) {
                        const auto value{ block.mSamples[sample + channel] };
                        range.x = eastl::min( range.x, value );
                        range.y = eastl::max( range.y, value );
                        waveform.mPeak = eastl::max( waveform.mPeak, std::abs( value ) );
                    }
                }
            }
        }

        return waveform;
    }

}// namespace mikoto::mediaplayer
