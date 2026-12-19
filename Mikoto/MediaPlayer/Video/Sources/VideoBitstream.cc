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

#include <limits>

#include <EASTL/array.h>
#include <EASTL/span.h>

#include <Core/Exception.hh>

#include <MediaPlayer/Video/H264Parser.hh>
#include <MediaPlayer/Video/VideoBitstream.hh>

namespace mikoto::mediaplayer {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    // The 4-byte Annex B start code; a decoder that wants 3 bytes takes its tail.
    static constexpr eastl::array<ubyte, 4> kStartCode{ 0, 0, 0, 1 };

    auto VideoBitstream::Create( const Ref<asset::VideoClip> &clip, IVideoDecoder *decoder ) -> Ref<VideoBitstream> {
        // Pack every access unit once, retaining per-picture offsets for seeks and reordering.
        // Only NAL lengths and types are read here; the playback's worker parses slice headers.
        // https://github.com/turanszkij/mini_video/blob/master/mini_video_vulkan.cpp
        auto stream{ Ref<VideoBitstream>::New() };
        stream->mClip = clip;

        const auto layout{ decoder->GetBitstreamLayout() };
        const auto startCodeSize{ eastl::min<usize>( layout.mStartCodeSize, kStartCode.size() ) };
        const auto startCode{ eastl::span<const ubyte>{ kStartCode }.last( startCodeSize ) };
        const auto samples{ clip->GetSamples( TrackKind::eVideo ) };
        const auto nalLengthBytes{ clip->GetInfo().mVideo.mNalLengthBytes };
        
        stream->mPictures.reserve( samples.size() );
        
        EncodedPacket packet{};
        eastl::vector<H264SliceNal> slices{};
        eastl::vector<ubyte> bytes{};

        for ( u64 sample{}; sample < samples.size(); ++sample ) {
            if ( !clip->ReadSample( TrackKind::eVideo, sample, packet ) ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot read the complete video bitstream." );
            }

            FindH264SliceNals( { packet.mBytes.data(), packet.mBytes.size() }, nalLengthBytes, slices );

            if ( slices.empty() ) {
                MKT_THROW_RUNTIME_ERROR( "MP4 sample contains no supported H.264 picture." );
            }

            usize pictureSize{};

            for ( const auto &slice: slices ) {
                pictureSize += startCodeSize + slice.mSize;
            }

            const usize maximumSize{ std::numeric_limits<usize>::max() };

            if ( bytes.size() > maximumSize - layout.mOffsetAlignment || pictureSize > maximumSize - layout.mSizeAlignment ) {
                MKT_THROW_RUNTIME_ERROR( "Video bitstream exceeds the addressable upload size." );
            }

            const usize offset{ core::align( bytes.size(), layout.mOffsetAlignment ) };
            const usize size{ core::align( pictureSize, layout.mSizeAlignment ) };

            if ( size > maximumSize - offset || size > std::numeric_limits<u32>::max() ) {
                MKT_THROW_RUNTIME_ERROR( "Video picture exceeds the supported decode range." );
            }

            // Zero the alignment gaps and final-slice
            // padding before publishing the buffer.
            bytes.resize( offset + size, 0 );

            auto *cursor{ bytes.data() + offset };

            for ( const auto &slice: slices ) {
                std::memcpy( cursor, startCode.data(), startCode.size() );
                std::memcpy( cursor + startCode.size(), packet.mBytes.data() + slice.mOffset, slice.mSize );
                cursor += startCode.size() + slice.mSize;
            }

            stream->mPictures.emplace_back( offset, size );
        }

        stream->mBuffer = decoder->CreateBitstream( { bytes.data(), bytes.size() } );
        return stream;
    }

    auto VideoBitstreamCache::Acquire( const Ref<asset::VideoClip> &clip, IVideoDecoder *decoder ) -> Ref<VideoBitstream> {
        if ( const auto found{ mBitstreams.find( clip.GetPtr() ) }; found != mBitstreams.end() ) {
            return found->second;
        }

        auto stream{ VideoBitstream::Create( clip, decoder ) };
        mBitstreams.emplace( clip.GetPtr(), stream );
        return stream;
    }

    auto VideoBitstreamCache::Purge() -> void {
        for ( auto entry{ mBitstreams.begin() }; entry != mBitstreams.end(); ) {
            if ( entry->second->GetRefCount() == 1 ) {
                entry = mBitstreams.erase( entry );
            }
            else {
                ++entry;
            }
        }
    }

    auto VideoBitstreamCache::Clear() -> void {
        mBitstreams.clear();
    }
}// namespace mikoto::mediaplayer
